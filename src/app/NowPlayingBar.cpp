#include "app/NowPlayingBar.h"

#include "app/LineIcons.h"
#include "media/TagReader.h"
#include "app/ThemeRefresh.h"

#include <QAudioOutput>
#include <QEvent>
#include <QFrame>
#include <QFutureWatcher>
#include <QPlainTextEdit>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTabWidget>
#include <QtConcurrentRun>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QShortcut>
#include <QScreen>
#include <QMediaPlayer>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QUrl>

namespace mampod {

namespace {

constexpr int kCoverSize = 48;
constexpr int kPlaySize = 34;

QPixmap placeholderCover(const QPalette& palette, int size, qreal dpr) {
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor fill = palette.color(QPalette::Text);
    fill.setAlphaF(0.08);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(0, 0, size, size), 4, 4);
    QColor note = palette.color(QPalette::Text);
    note.setAlphaF(0.35);
    painter.setPen(note);
    QFont font = painter.font();
    font.setPixelSize(size / 2);
    painter.setFont(font);
    painter.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, QStringLiteral("♪"));
    return pixmap;
}

QPixmap roundedCover(const QPixmap& source, int size, qreal dpr) {
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, size, size), size > kCoverSize ? 6 : 4, size > kCoverSize ? 6 : 4);
    painter.setClipPath(clip);
    // Centre the artwork in the square, keeping its aspect ratio.
    QSizeF fitted = QSizeF(source.size()).scaled(QSizeF(size, size), Qt::KeepAspectRatio);
    painter.drawPixmap(QRectF(QPointF((size - fitted.width()) / 2, (size - fitted.height()) / 2), fitted), source,
                       QRectF(source.rect()));
    return pixmap;
}

enum QueueRole { EntryRole = Qt::UserRole, RowRole, KindRole };
enum class QueueRow { Added, Forward, Source };

class QueueDelegate : public QStyledItemDelegate {
public:
    QueueDelegate(const QPointer<CoverCache>& cache, QObject* parent)
        : QStyledItemDelegate(parent), m_cache(cache) {}

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return {0, 52};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem row(option);
        initStyleOption(&row, index);
        row.text.clear();
        row.widget->style()->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);

        const auto entry = index.data(EntryRole).value<PlaybackQueue::Entry>();
        const auto& track = entry.track;
        constexpr int coverSize = 40;
        const auto dpr = painter->device()->devicePixelRatioF();
        QPixmap art;
        if (m_cache && track.hasArtwork)
            art = m_cache->cover({entry.mountPoint.isEmpty(), track.id, track.localPath, track.sourceModifiedMs}, coverSize);
        const QRect bounds = row.rect.adjusted(8, 0, -8, 0);
        const auto visual = [&](const QRect& rect) { return QStyle::visualRect(row.direction, bounds, rect); };
        painter->save();
        painter->setClipRect(row.rect);
        painter->drawPixmap(visual(QRect(bounds.left(), bounds.center().y() - coverSize / 2, coverSize, coverSize)).topLeft(),
                            art.isNull() ? placeholderCover(row.palette, coverSize, dpr) : roundedCover(art, coverSize, dpr));
        const qint64 seconds = track.lengthMs / 1000;
        const auto duration = QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
        const int durationWidth = row.fontMetrics.horizontalAdvance(duration);
        const bool selected = row.state.testFlag(QStyle::State_Selected);
        const auto primary = row.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        const auto secondary = row.palette.color(selected ? QPalette::HighlightedText : QPalette::PlaceholderText);
        const auto leading = QStyle::visualAlignment(row.direction, Qt::AlignLeft);
        painter->setFont(row.font);
        painter->setPen(secondary);
        painter->drawText(visual(QRect(bounds.right() - durationWidth + 1, bounds.top(), durationWidth, bounds.height())),
                          Qt::AlignCenter, duration);
        const int textX = bounds.left() + coverSize + 10;
        const int textWidth = qMax(0, bounds.right() - durationWidth - 10 - textX);
        const int lineHeight = row.fontMetrics.height();
        const int top = bounds.center().y() - lineHeight;
        painter->setPen(primary);
        painter->drawText(visual(QRect(textX, top, textWidth, lineHeight)), leading | Qt::AlignVCenter,
                          row.fontMetrics.elidedText(track.title, Qt::ElideRight, textWidth));
        QStringList details;
        if (!track.artist.isEmpty()) details << track.artist;
        if (!track.album.isEmpty()) details << track.album;
        painter->setPen(secondary);
        painter->drawText(visual(QRect(textX, top + lineHeight, textWidth, lineHeight)), leading | Qt::AlignVCenter,
                          row.fontMetrics.elidedText(details.join(QStringLiteral(" — ")), Qt::ElideRight, textWidth));
        painter->restore();
    }

private:
    const QPointer<CoverCache>& m_cache;
};

}  // namespace

NowPlayingBar::NowPlayingBar(QWidget* parent)
    : QWidget(parent),
      m_player(new QMediaPlayer(this)),
      m_audio(new QAudioOutput(this)),
      m_prev(new QToolButton(this)),
      m_play(new QToolButton(this)),
      m_next(new QToolButton(this)),
      m_shuffleButton(new QToolButton(this)),
      m_repeatButton(new QToolButton(this)),
      m_queueButton(new QToolButton(this)),
      m_card(new QFrame(this)),
      m_cover(new QLabel(m_card)),
      m_largeCover(new QLabel(m_card)),
      m_title(new QLabel(m_card)),
      m_subtitle(new QLabel(m_card)),
      m_elapsed(new QLabel(this)),
      m_position(new QSlider(Qt::Horizontal, this)),
      m_remaining(new QLabel(this)),
      m_volume(new QSlider(Qt::Horizontal, this)) {
    m_player->setAudioOutput(m_audio);

    m_prev->setToolTip(tr("Previous"));
    m_next->setToolTip(tr("Next"));
    m_play->setToolTip(tr("Play/Pause (Space)"));
    for (QToolButton* b : {m_prev, m_play, m_next, m_shuffleButton, m_repeatButton, m_queueButton}) b->setAutoRaise(true);
    for (QToolButton* b : {m_prev, m_next, m_shuffleButton, m_repeatButton, m_queueButton}) {
        b->setIconSize(QSize(18, 18));
        b->setFixedSize(32, 32);
    }
    // Play is the primary control: a filled accent circle.
    m_play->setFixedSize(kPlaySize, kPlaySize);
    m_play->setIconSize(QSize(16, 16));
    m_play->setObjectName(QStringLiteral("playButton"));
    m_play->setStyleSheet(QStringLiteral(
        "QToolButton#playButton { background: palette(highlight); border: none; border-radius: %1px; }"
        "QToolButton#playButton:hover { background: palette(highlight); border: 2px solid palette(midlight); }"
        "QToolButton#playButton:disabled { background: palette(mid); }").arg(kPlaySize / 2));
    followThemeChanges(m_play);

    // The now-playing card lives at the bottom of the sidebar (see infoCard()).
    m_card->setObjectName(QStringLiteral("nowPlayingCard"));
    m_card->setStyleSheet(QStringLiteral(
        "QFrame#nowPlayingCard { border-top: 1px solid palette(mid); }"));
    followThemeChanges(m_card);
    m_card->installEventFilter(this);
    m_cover->setFixedSize(kCoverSize, kCoverSize);
    // Click the small cover to blow it up to the sidebar's width; click the large
    // one to shrink it again. The choice is remembered.
    m_expanded = QSettings().value(QStringLiteral("player/largeArtwork"), false).toBool();
    for (QLabel* cover : {m_cover, m_largeCover}) {
        cover->setCursor(Qt::PointingHandCursor);
        cover->installEventFilter(this);
    }
    m_cover->setToolTip(tr("Show larger artwork"));
    m_largeCover->setToolTip(tr("Show smaller artwork"));
    m_largeCover->setAlignment(Qt::AlignCenter);
    m_largeCover->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    QFont subtitleFont = m_subtitle->font();
    subtitleFont.setPointSizeF(subtitleFont.pointSizeF() * 0.92);
    m_subtitle->setFont(subtitleFont);
    m_subtitle->setForegroundRole(QPalette::PlaceholderText);
    for (QLabel* label : {m_title, m_subtitle}) {
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        label->setCursor(Qt::PointingHandCursor);
        label->installEventFilter(this);
    }
    m_elapsed->setMinimumWidth(m_elapsed->fontMetrics().horizontalAdvance(QStringLiteral("00:00:00")));
    m_remaining->setMinimumWidth(m_elapsed->minimumWidth());
    m_elapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    QSettings settings;
    m_queue.setShuffle(settings.value(QStringLiteral("player/shuffle"), false).toBool());
    m_queue.setRepeat(static_cast<PlaybackQueue::Repeat>(
        qBound(0, settings.value(QStringLiteral("player/repeat"), 0).toInt(), 2)));
    m_volume->setRange(0, 100);
    m_volume->setValue(settings.value(QStringLiteral("player/volume"), 80).toInt());
    m_volume->setMaximumWidth(110);
    m_volume->setToolTip(tr("Volume"));
    m_audio->setVolume(m_volume->value() / 100.0f);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 6, 12, 6);
    layout->setSpacing(4);
    m_shuffleButton->setCheckable(true);
    m_shuffleButton->setToolTip(tr("Shuffle"));
    m_repeatButton->setCheckable(true);
    m_queueButton->setObjectName(QStringLiteral("playbackQueueButton"));
    m_queueButton->setToolTip(tr("Show playback queue"));
    layout->addWidget(m_shuffleButton);
    layout->addWidget(m_prev);
    layout->addWidget(m_play);
    layout->addWidget(m_next);
    layout->addWidget(m_repeatButton);
    layout->addSpacing(16);
    layout->addWidget(m_elapsed);
    layout->addWidget(m_position, 3);
    layout->addWidget(m_remaining);
    layout->addSpacing(8);
    layout->addWidget(m_queueButton);
    m_volumeIcon = new QLabel(this);
    layout->addWidget(m_volumeIcon);
    layout->addWidget(m_volume);

    auto* cardColumn = new QVBoxLayout(m_card);
    cardColumn->setContentsMargins(10, 8, 10, 8);
    cardColumn->setSpacing(8);
    cardColumn->addWidget(m_largeCover);
    auto* cardLayout = new QHBoxLayout;
    cardLayout->setSpacing(10);
    cardColumn->addLayout(cardLayout);
    cardLayout->addWidget(m_cover);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    text->addStretch();
    text->addWidget(m_title);
    text->addWidget(m_subtitle);
    text->addStretch();
    cardLayout->addLayout(text, 1);
    applyCoverMode();
    updateIcons();

    connect(m_shuffleButton, &QToolButton::clicked, this, &NowPlayingBar::setShuffle);
    connect(m_repeatButton, &QToolButton::clicked, this, &NowPlayingBar::cycleRepeat);
    connect(m_queueButton, &QToolButton::clicked, this, &NowPlayingBar::showQueue);
    connect(this, &NowPlayingBar::playbackOptionsChanged, this, &NowPlayingBar::updateIcons);
    connect(this, &NowPlayingBar::playbackOptionsChanged, this, &NowPlayingBar::refreshQueue);
    connect(this, &NowPlayingBar::currentTrackChanged, this, &NowPlayingBar::refreshQueue);
    connect(m_prev, &QToolButton::clicked, this, &NowPlayingBar::previous);
    connect(m_play, &QToolButton::clicked, this, &NowPlayingBar::togglePlayPause);
    connect(m_next, &QToolButton::clicked, this, &NowPlayingBar::next);
    connect(m_volume, &QSlider::valueChanged, this, [this](int v) {
        m_audio->setVolume(v / 100.0f);
        QSettings().setValue(QStringLiteral("player/volume"), v);
    });

    connect(m_position, &QSlider::sliderPressed, this, [this] { m_seeking = true; });
    connect(m_position, &QSlider::sliderReleased, this, [this] {
        m_player->setPosition(m_position->value());
        m_seeking = false;
    });
    connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 d) { m_position->setRange(0, int(d)); });
    connect(m_player, &QMediaPlayer::positionChanged, this, [this](qint64 p) {
        if (!m_seeking) m_position->setValue(int(p));
        m_elapsed->setText(formatTime(p));
        const qint64 left = m_player->duration() - p;
        m_remaining->setText(left > 0 ? QStringLiteral("-") + formatTime(left) : QString());
    });
    connect(m_player, &QMediaPlayer::playbackStateChanged, this, &NowPlayingBar::updateButtons);
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status != QMediaPlayer::EndOfMedia || !m_queue.current()) return;
        if (m_queue.repeat() == PlaybackQueue::Repeat::One) {
            m_player->setPosition(0);
            m_player->play();
        } else {
            next();
        }
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString& message) {
        m_fullTitle = tr("Cannot play: %1").arg(message);
        elideCardText();
    });

    showIdle();
    updateButtons();
}

QString NowPlayingBar::formatTime(qint64 ms) {
    const qint64 s = ms / 1000;
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

void NowPlayingBar::playQueue(const QVector<Track>& queue, int start, const QString& mountPoint,
                              bool shuffleStart) {
    if (shuffleStart) setShuffle(true);
    m_queue.start(queue, start, mountPoint, shuffleStart);
    playCurrent();
}

void NowPlayingBar::setShuffle(bool enabled) {
    if (shuffled() == enabled) return;
    m_queue.setShuffle(enabled);
    QSettings().setValue(QStringLiteral("player/shuffle"), enabled);
    Q_EMIT playbackOptionsChanged();
}

void NowPlayingBar::cycleRepeat() {
    setRepeat(static_cast<PlaybackQueue::Repeat>((int(repeat()) + 1) % 3));
}

void NowPlayingBar::setRepeat(PlaybackQueue::Repeat mode) {
    if (repeat() == mode) return;
    m_queue.setRepeat(mode);
    QSettings().setValue(QStringLiteral("player/repeat"), int(repeat()));
    Q_EMIT playbackOptionsChanged();
}

const QString& NowPlayingBar::mountPoint() const {
    static const QString empty;
    return m_queue.current() ? m_queue.current()->mountPoint : empty;
}

void NowPlayingBar::enqueue(const QVector<Track>& tracks, const QString& mountPoint, bool first) {
    m_queue.enqueue(tracks, mountPoint, first);
    updateButtons();
    refreshQueue();
}

void NowPlayingBar::playCurrent() {
    if (!m_queue.current()) {
        stop();
        return;
    }
    const auto& entry = *m_queue.current();
    erase_if(m_recent, [&entry](const auto& previous) {
        return entry.track.id == previous.track.id && entry.mountPoint == previous.mountPoint;
    });
    m_recent.prepend(entry);
    if (m_recent.size() > 51) m_recent.removeLast();
    const Track& t = entry.track;
    if (t.missing) {
        m_player->setSource(QUrl());
        setCardText(tr("File missing: %1").arg(t.title), t.artist);
        m_title->setToolTip(t.localPath);
        m_coverRequest = {};
        updateCover();
        Q_EMIT currentTrackChanged(t.id);
        updateButtons();
        return;
    }
    m_player->setSource(QUrl::fromLocalFile(t.filePath(mountPoint())));
    m_player->play();
    QStringList details;
    if (!t.artist.isEmpty()) details << t.artist;
    if (!t.album.isEmpty()) details << t.album;
    setCardText(t.title, details.join(QStringLiteral(" — ")));
    m_coverRequest = {mountPoint().isEmpty(), t.hasArtwork ? t.id : 0, t.localPath, t.sourceModifiedMs};
    updateCover();
    Q_EMIT currentTrackChanged(t.id);
    updateButtons();
}

void NowPlayingBar::togglePlayPause() {
    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        m_player->pause();
    } else if (m_queue.current()) {
        m_player->play();
    } else if (!m_queue.upNext().isEmpty()) {
        next();
    }
}

void NowPlayingBar::next() {
    if (m_queue.advance()) playCurrent();
    else stop();
}

void NowPlayingBar::previous() {
    if (!m_queue.current()) return;
    if (m_player->position() > 3000 || !m_queue.back()) {
        m_player->setPosition(0);
        return;
    }
    playCurrent();
}

void NowPlayingBar::stop() {
    m_player->stop();
    m_player->setSource(QUrl());
    m_queue.clear();
    showIdle();
    m_elapsed->clear();
    m_remaining->clear();
    m_position->setValue(0);
    Q_EMIT currentTrackChanged(0);
    updateButtons();
}

bool NowPlayingBar::isPlaying() const {
    return m_player->playbackState() == QMediaPlayer::PlayingState;
}

quint64 NowPlayingBar::currentTrackId() const {
    const auto* track = currentTrack();
    return track ? track->id : 0;
}

const Track* NowPlayingBar::currentTrack() const {
    return m_queue.current() ? &m_queue.current()->track : nullptr;
}

void NowPlayingBar::adjustVolume(int amount) {
    m_volume->setValue(m_volume->value() + amount);
}

bool NowPlayingBar::canPlay() const {
    return m_queue.current() ? !m_queue.current()->track.missing : !m_queue.upNext().isEmpty();
}

void NowPlayingBar::updateButtons() {
    const QColor glyph = palette().color(QPalette::HighlightedText);
    const LineIcon state = isPlaying() ? LineIcon::Pause : LineIcon::Play;
    QIcon play;
    for (qreal dpr : {1.0, 2.0}) play.addPixmap(lineIconPixmap(state, glyph, 16, dpr));
    m_play->setIcon(play);
    const bool active = m_queue.current();
    m_prev->setEnabled(active);
    m_next->setEnabled(active);
    m_play->setEnabled(canPlay());
    m_position->setEnabled(active);
    Q_EMIT playbackStateChanged();
}

void NowPlayingBar::setCoverCache(CoverCache* cache) {
    if (m_covers) disconnect(m_covers, nullptr, this, nullptr);
    m_covers = cache;
    if (cache) {
        connect(cache, &CoverCache::coverReady, this, [this](bool library, quint64 trackId) {
            if (trackId && trackId == m_coverRequest.trackId && library == m_coverRequest.library) updateCover();
            if (m_queuePopup && m_queuePopup->isVisible()) {
                m_queueList->viewport()->update();
                m_historyList->viewport()->update();
            }
        });
    }
    updateCover();
}

void NowPlayingBar::showIdle() {
    setCardText({}, {});
    m_card->hide();  // nothing playing: give the sidebar its space back
    m_coverRequest = {};
    updateCover();
}

void NowPlayingBar::setCardText(const QString& title, const QString& subtitle) {
    m_fullTitle = title;
    m_fullSubtitle = subtitle;
    m_title->setToolTip(title);
    m_subtitle->setToolTip(subtitle);
    m_subtitle->setVisible(!subtitle.isEmpty());
    m_card->setVisible(!title.isEmpty());
    elideCardText();
}

void NowPlayingBar::elideCardText() {
    const int width = qMax(0, m_title->width());
    m_title->setText(m_title->fontMetrics().elidedText(m_fullTitle, Qt::ElideRight, width));
    m_subtitle->setText(m_subtitle->fontMetrics().elidedText(m_fullSubtitle, Qt::ElideRight, width));
}

bool NowPlayingBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_card && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        QMetaObject::invokeMethod(this, &NowPlayingBar::elideCardText, Qt::QueuedConnection);
        QMetaObject::invokeMethod(this, &NowPlayingBar::updateCover, Qt::QueuedConnection);
    }
    if ((watched == m_cover || watched == m_largeCover) && event->type() == QEvent::MouseButtonRelease &&
        static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        m_expanded = watched == m_cover;
        QSettings().setValue(QStringLiteral("player/largeArtwork"), m_expanded);
        applyCoverMode();
        return true;
    }
    const bool songText = watched == m_title || watched == m_subtitle;
    const bool songCard = watched == m_card || watched == m_cover || watched == m_largeCover || songText;
    if (songCard && event->type() == QEvent::ContextMenu && currentTrack()) {
        Q_EMIT currentTrackMenuRequested(static_cast<QContextMenuEvent*>(event)->globalPos());
        return true;
    }
    if (songText && event->type() == QEvent::MouseButtonRelease && currentTrack()) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            Q_EMIT currentTrackMenuRequested(mouse->globalPosition().toPoint());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void NowPlayingBar::applyCoverMode() {
    m_cover->setVisible(!m_expanded);
    m_largeCover->setVisible(m_expanded);
    updateCover();
}

int NowPlayingBar::largeCoverSize() const {
    const QMargins margins = m_card->layout()->contentsMargins();
    return qMax(kCoverSize, m_card->width() - margins.left() - margins.right());
}

void NowPlayingBar::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) updateIcons();
}

QWidget* NowPlayingBar::infoCard() const {
    return m_card;
}

void NowPlayingBar::updateIcons() {
    if (!m_volumeIcon) return;  // still constructing
    m_prev->setIcon(lineIcon(LineIcon::Previous, palette(), 18));
    m_next->setIcon(lineIcon(LineIcon::Next, palette(), 18));
    const auto color = [this](bool active) {
        return palette().color(active ? QPalette::Highlight : QPalette::WindowText);
    };
    m_shuffleButton->setChecked(shuffled());
    m_shuffleButton->setIcon(QIcon(lineIconPixmap(LineIcon::Shuffle, color(shuffled()), 18, devicePixelRatioF())));
    const auto mode = repeat();
    const bool repeating = mode != PlaybackQueue::Repeat::Off;
    const bool one = mode == PlaybackQueue::Repeat::One;
    m_repeatButton->setChecked(repeating);
    m_repeatButton->setToolTip(one ? tr("Repeat One") : repeating ? tr("Repeat All") : tr("Repeat Off"));
    m_repeatButton->setIcon(QIcon(lineIconPixmap(one ? LineIcon::RepeatOne : LineIcon::Repeat,
                                               color(repeating), 18, devicePixelRatioF())));
    m_queueButton->setIcon(lineIcon(LineIcon::Queue, palette(), 18));
    m_volumeIcon->setPixmap(lineIcon(LineIcon::Volume, palette(), 16).pixmap(16, 16));
    updateButtons();
    updateCover();
}

QVector<PlaybackQueue::Entry> NowPlayingBar::playbackHistory(bool includeCurrent) const {
    return m_recent.mid(!includeCurrent && m_queue.current() ? 1 : 0, 50);
}

void NowPlayingBar::playHistoryEntry(const PlaybackQueue::Entry& entry) {
    m_queue.replay(entry);
    playCurrent();
}

void NowPlayingBar::showQueue() {
    if (!m_queuePopup) {
        m_queuePopup = new QFrame(this, Qt::Popup);
        m_queuePopup->setFrameShape(QFrame::StyledPanel);
        auto* layout = new QVBoxLayout(m_queuePopup);
        layout->setContentsMargins(8, 8, 8, 8);
        m_queueTabs = new QTabWidget(m_queuePopup);
        m_queueTabs->setObjectName(QStringLiteral("playbackQueueTabs"));
        m_queueTabs->setDocumentMode(true);
        m_queueTabs->tabBar()->setExpanding(true);
        m_queueTabs->tabBar()->setDrawBase(false);
        m_queueTabs->tabBar()->setStyleSheet(QStringLiteral(
            "QTabBar::tab { background: transparent; color: palette(text);"
            " padding: 6px 12px; border-radius: 4px; }"
            "QTabBar::tab:selected { background: palette(highlight); color: palette(highlighted-text); }"));
        followThemeChanges(m_queueTabs->tabBar());
        layout->addWidget(m_queueTabs);

        auto* upcoming = new QWidget(m_queueTabs);
        auto* upcomingLayout = new QVBoxLayout(upcoming);
        upcomingLayout->setContentsMargins(0, 0, 0, 0);
        const auto setupList = [this](const QString& name) {
            auto* list = new QListWidget(m_queueTabs);
            list->setObjectName(name);
            list->setFrameShape(QFrame::NoFrame);
            list->setUniformItemSizes(true);
            list->setMouseTracking(true);
            list->setItemDelegate(new QueueDelegate(m_covers, list));
            return list;
        };
        m_queueList = setupList(QStringLiteral("upNextList"));
        m_queueList->setAccessibleName(tr("Up Next"));
        upcomingLayout->addWidget(m_queueList);
        m_clearQueue = new QLabel(upcoming);
        m_clearQueue->setText(QStringLiteral("<a href='clear'>%1</a>").arg(tr("Clear Up Next").toHtmlEscaped()));
        m_clearQueue->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        m_clearQueue->setFocusPolicy(Qt::StrongFocus);
        upcomingLayout->addWidget(m_clearQueue);

        m_historyList = setupList(QStringLiteral("playbackHistoryList"));
        m_historyList->setAccessibleName(tr("History"));
        m_lyrics = new QPlainTextEdit(m_queueTabs);
        m_lyrics->setAccessibleName(tr("Embedded lyrics"));
        m_lyrics->setReadOnly(true);
        m_lyrics->setFrameShape(QFrame::NoFrame);
        m_queueTabs->addTab(upcoming, tr("Up Next"));
        m_queueTabs->addTab(m_historyList, tr("History"));
        m_queueTabs->addTab(m_lyrics, tr("Lyrics"));
        connect(m_queueTabs, &QTabWidget::currentChanged, this, &NowPlayingBar::refreshLyrics);
        connect(m_clearQueue, &QLabel::linkActivated, this, [this] {
            m_queue.clearUpNext();
            updateButtons();
            refreshQueue();
        });
        const auto playUpcoming = [this](const QListWidgetItem* item) {
            if (!item) return;
            const int row = item->data(RowRole).toInt();
            switch (static_cast<QueueRow>(item->data(KindRole).toInt())) {
            case QueueRow::Added: m_queue.jumpQueued(row); break;
            case QueueRow::Forward: m_queue.jumpForward(row); break;
            case QueueRow::Source: m_queue.jumpSource(row); break;
            }
            playCurrent();
        };
        connect(m_queueList, &QListWidget::itemDoubleClicked, this, playUpcoming);
        connect(m_historyList, &QListWidget::itemDoubleClicked, this, [this](const QListWidgetItem* item) {
            playHistoryEntry(item->data(EntryRole).value<PlaybackQueue::Entry>());
        });
        for (const auto key : {Qt::Key_Return, Qt::Key_Enter}) {
            auto* shortcut = new QShortcut(QKeySequence(key), m_queueList);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut, &QShortcut::activated, this, [this, playUpcoming] {
                playUpcoming(m_queueList->currentItem());
            });
        }
        auto* remove = new QShortcut(QKeySequence(Qt::Key_Delete), m_queueList);
        remove->setContext(Qt::WidgetShortcut);
        connect(remove, &QShortcut::activated, this, [this] {
            const auto* item = m_queueList->currentItem();
            if (!item) return;
            const int selection = m_queueList->currentRow();
            const int row = item->data(RowRole).toInt();
            switch (static_cast<QueueRow>(item->data(KindRole).toInt())) {
            case QueueRow::Added: m_queue.removeQueued(row); break;
            case QueueRow::Forward: m_queue.removeForward(row); break;
            case QueueRow::Source: m_queue.removeSource(row); break;
            }
            updateButtons();
            refreshQueue();
            m_queueList->setCurrentRow(qMin(selection, m_queueList->count() - 1));
        });
    }
    const QPoint anchor = m_queueButton->mapToGlobal(QPoint(m_queueButton->width(), 0));
    const QRect available = m_queueButton->screen()->availableGeometry();
    m_queuePopup->resize(qMin(340, available.width()), qMin(qRound(window()->height() * .7), available.height()));
    const int x = qBound(available.left(), anchor.x() - m_queuePopup->width(), available.right() + 1 - m_queuePopup->width());
    m_queuePopup->move(x, qMax(available.top(), anchor.y() - m_queuePopup->height()));
    m_queuePopup->show();
    refreshQueue();
    if (m_queueTabs->currentWidget() == m_historyList) m_historyList->setFocus();
    else if (m_queueTabs->currentWidget() == m_lyrics) m_lyrics->setFocus();
    else m_queueList->setFocus();
}

void NowPlayingBar::refreshQueue() {
    if (!m_queuePopup || !m_queuePopup->isVisible()) return;
    m_queueList->clear();
    m_historyList->clear();
    const auto add = [](QListWidget* list, const PlaybackQueue::Entry& entry, int row, QueueRow kind) {
        auto* item = new QListWidgetItem(entry.track.title, list);
        item->setToolTip(entry.track.title);
        item->setData(EntryRole, QVariant::fromValue(entry));
        item->setData(RowRole, row);
        item->setData(KindRole, int(kind));
    };
    for (int i = 0; i < m_queue.upNext().size(); ++i)
        add(m_queueList, m_queue.upNext().at(i), i, QueueRow::Added);
    for (int i = int(m_queue.forward().size()) - 1; i >= 0; --i)
        add(m_queueList, m_queue.forward().at(i), i, QueueRow::Forward);
    // The rest of the list can be thousands of songs; the next ones are what matter.
    constexpr int kUpcomingLimit = 200;
    for (int i = 0; i < qMin(kUpcomingLimit, int(m_queue.remaining().size())); ++i)
        add(m_queueList, m_queue.remainingEntry(i), i, QueueRow::Source);
    for (const auto& entry : playbackHistory())
        add(m_historyList, entry, -1, QueueRow::Added);
    m_clearQueue->setEnabled(!m_queue.upNext().isEmpty());
    refreshLyrics();
}

void NowPlayingBar::refreshLyrics() {
    if (!m_queuePopup->isVisible() || m_queueTabs->currentWidget() != m_lyrics) return;
    const auto* entry = m_queue.current();
    const QString path = entry && !entry->track.missing ? entry->track.filePath(entry->mountPoint) : QString();
    if (m_lyricsRequest && path == m_lyricsPath) return;
    m_lyricsPath = path;
    const auto request = ++m_lyricsRequest;
    if (path.isEmpty()) {
        m_lyrics->setPlainText(tr("No lyrics for this song"));
        return;
    }
    m_lyrics->setPlainText(tr("Loading lyrics…"));
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, request] {
        const QString lyrics = watcher->result();
        watcher->deleteLater();
        if (request == m_lyricsRequest)
            m_lyrics->setPlainText(lyrics.isEmpty() ? tr("No lyrics for this song") : lyrics);
    });
    watcher->setFuture(QtConcurrent::run(&TagReader::readLyrics, path));
}

void NowPlayingBar::updateCover() {
    const qreal dpr = devicePixelRatioF();
    const int size = m_expanded ? largeCoverSize() : kCoverSize;
    QPixmap art;
    if (m_covers && m_coverRequest.trackId) art = m_covers->cover(m_coverRequest, size);
    const QPixmap shown = art.isNull() ? placeholderCover(palette(), size, dpr) : roundedCover(art, size, dpr);
    if (m_expanded) {
        if (m_largeCover->height() != size) m_largeCover->setFixedHeight(size);
        m_largeCover->setPixmap(shown);
    } else {
        m_cover->setPixmap(shown);
    }
}

}  // namespace mampod
