#include "app/NowPlayingBar.h"

#include "app/LineIcons.h"

#include <QAudioOutput>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaPlayer>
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

QPixmap placeholderCover(const QPalette& palette, qreal dpr) {
    QPixmap pixmap(QSize(kCoverSize, kCoverSize) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor fill = palette.color(QPalette::Text);
    fill.setAlphaF(0.08);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(0, 0, kCoverSize, kCoverSize), 4, 4);
    QColor note = palette.color(QPalette::Text);
    note.setAlphaF(0.35);
    painter.setPen(note);
    QFont font = painter.font();
    font.setPixelSize(kCoverSize / 2);
    painter.setFont(font);
    painter.drawText(QRectF(0, 0, kCoverSize, kCoverSize), Qt::AlignCenter, QStringLiteral("♪"));
    return pixmap;
}

QPixmap roundedCover(const QPixmap& source, qreal dpr) {
    QPixmap pixmap(QSize(kCoverSize, kCoverSize) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, kCoverSize, kCoverSize), 4, 4);
    painter.setClipPath(clip);
    painter.drawPixmap(QRectF(0, 0, kCoverSize, kCoverSize), source, source.rect());
    return pixmap;
}

}  // namespace

NowPlayingBar::NowPlayingBar(QWidget* parent)
    : QWidget(parent),
      m_player(new QMediaPlayer(this)),
      m_audio(new QAudioOutput(this)),
      m_prev(new QToolButton(this)),
      m_play(new QToolButton(this)),
      m_next(new QToolButton(this)),
      m_card(new QFrame(this)),
      m_cover(new QLabel(m_card)),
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
    for (QToolButton* b : {m_prev, m_play, m_next}) b->setAutoRaise(true);
    for (QToolButton* b : {m_prev, m_next}) {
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

    // The now-playing card lives at the bottom of the sidebar (see infoCard()).
    m_card->setObjectName(QStringLiteral("nowPlayingCard"));
    m_card->setStyleSheet(QStringLiteral(
        "QFrame#nowPlayingCard { border-top: 1px solid palette(mid); }"));
    m_card->installEventFilter(this);
    m_cover->setFixedSize(kCoverSize, kCoverSize);
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    QFont subtitleFont = m_subtitle->font();
    subtitleFont.setPointSizeF(subtitleFont.pointSizeF() * 0.92);
    m_subtitle->setFont(subtitleFont);
    m_subtitle->setForegroundRole(QPalette::PlaceholderText);
    for (QLabel* label : {m_title, m_subtitle}) label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_elapsed->setMinimumWidth(m_elapsed->fontMetrics().horizontalAdvance(QStringLiteral("00:00:00")));
    m_remaining->setMinimumWidth(m_elapsed->minimumWidth());
    m_elapsed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    QSettings settings;
    m_volume->setRange(0, 100);
    m_volume->setValue(settings.value(QStringLiteral("player/volume"), 80).toInt());
    m_volume->setMaximumWidth(110);
    m_volume->setToolTip(tr("Volume"));
    m_audio->setVolume(m_volume->value() / 100.0f);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 6, 12, 6);
    layout->setSpacing(4);
    layout->addWidget(m_prev);
    layout->addWidget(m_play);
    layout->addWidget(m_next);
    layout->addSpacing(16);
    layout->addWidget(m_elapsed);
    layout->addWidget(m_position, 3);
    layout->addWidget(m_remaining);
    layout->addSpacing(8);
    m_volumeIcon = new QLabel(this);
    layout->addWidget(m_volumeIcon);
    layout->addWidget(m_volume);

    auto* cardLayout = new QHBoxLayout(m_card);
    cardLayout->setContentsMargins(10, 8, 10, 8);
    cardLayout->setSpacing(10);
    cardLayout->addWidget(m_cover);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    text->addStretch();
    text->addWidget(m_title);
    text->addWidget(m_subtitle);
    text->addStretch();
    cardLayout->addLayout(text, 1);
    updateIcons();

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
    Q_EMIT playbackOptionsChanged();
}

void NowPlayingBar::cycleRepeat() {
    m_queue.setRepeat(static_cast<PlaybackQueue::Repeat>((int(repeat()) + 1) % 3));
    Q_EMIT playbackOptionsChanged();
}

const QString& NowPlayingBar::mountPoint() const {
    static const QString empty;
    return m_queue.current() ? m_queue.current()->mountPoint : empty;
}

void NowPlayingBar::enqueue(const QVector<Track>& tracks, const QString& mountPoint, bool first) {
    m_queue.enqueue(tracks, mountPoint, first);
}

void NowPlayingBar::playCurrent() {
    if (!m_queue.current()) {
        stop();
        return;
    }
    const Track& t = m_queue.current()->track;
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
    return m_queue.current() ? m_queue.current()->track.id : 0;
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
    m_play->setEnabled(active && !m_queue.current()->track.missing);
    m_position->setEnabled(active);
}

void NowPlayingBar::setCoverCache(CoverCache* cache) {
    if (m_covers) disconnect(m_covers, nullptr, this, nullptr);
    m_covers = cache;
    if (cache) {
        connect(cache, &CoverCache::coverReady, this, [this](bool library, quint64 trackId) {
            if (trackId && trackId == m_coverRequest.trackId && library == m_coverRequest.library) updateCover();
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
    if (watched == m_card && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        QMetaObject::invokeMethod(this, &NowPlayingBar::elideCardText, Qt::QueuedConnection);
    return QWidget::eventFilter(watched, event);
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
    m_volumeIcon->setPixmap(lineIcon(LineIcon::Volume, palette(), 16).pixmap(16, 16));
    updateButtons();
    updateCover();
}

void NowPlayingBar::updateCover() {
    const qreal dpr = devicePixelRatioF();
    QPixmap art;
    if (m_covers && m_coverRequest.trackId) art = m_covers->cover(m_coverRequest, kCoverSize);
    m_cover->setPixmap(art.isNull() ? placeholderCover(palette(), dpr) : roundedCover(art, dpr));
}

}  // namespace mampod
