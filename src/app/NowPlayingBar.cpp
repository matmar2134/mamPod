#include "app/NowPlayingBar.h"

#include <QAudioOutput>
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

constexpr int kCoverSize = 36;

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
      m_cover(new QLabel(this)),
      m_title(new QLabel(this)),
      m_subtitle(new QLabel(this)),
      m_elapsed(new QLabel(this)),
      m_position(new QSlider(Qt::Horizontal, this)),
      m_remaining(new QLabel(this)),
      m_volume(new QSlider(Qt::Horizontal, this)) {
    m_player->setAudioOutput(m_audio);

    m_prev->setIcon(style()->standardIcon(QStyle::SP_MediaSkipBackward));
    m_next->setIcon(style()->standardIcon(QStyle::SP_MediaSkipForward));
    m_prev->setToolTip(tr("Previous"));
    m_next->setToolTip(tr("Next"));
    m_play->setToolTip(tr("Play/Pause (Space)"));
    for (QToolButton* b : {m_prev, m_play, m_next}) b->setAutoRaise(true);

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
    layout->setContentsMargins(6, 4, 6, 4);
    layout->addWidget(m_prev);
    layout->addWidget(m_play);
    layout->addWidget(m_next);
    layout->addSpacing(8);
    layout->addWidget(m_cover);
    auto* info = new QWidget(this);
    info->setMinimumWidth(220);
    info->setMaximumWidth(420);
    auto* infoLayout = new QVBoxLayout(info);
    infoLayout->setContentsMargins(4, 0, 0, 0);
    infoLayout->setSpacing(0);
    infoLayout->addWidget(m_title);
    infoLayout->addWidget(m_subtitle);
    layout->addWidget(info, 2);
    layout->addWidget(m_elapsed);
    layout->addWidget(m_position, 3);
    layout->addWidget(m_remaining);
    layout->addSpacing(8);
    auto* volumeIcon = new QLabel(this);
    volumeIcon->setPixmap(style()->standardIcon(QStyle::SP_MediaVolume).pixmap(16, 16));
    layout->addWidget(volumeIcon);
    layout->addWidget(m_volume);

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
        if (status == QMediaPlayer::EndOfMedia) next();
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString& message) {
        m_title->setText(tr("Cannot play: %1").arg(message));
    });

    showIdle();
    updateButtons();
}

QString NowPlayingBar::formatTime(qint64 ms) {
    const qint64 s = ms / 1000;
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

void NowPlayingBar::playQueue(const QVector<Track>& queue, int start, const QString& mountPoint) {
    m_queue = queue;
    m_mountPoint = mountPoint;
    m_index = start;
    playCurrent();
}

void NowPlayingBar::playCurrent() {
    if (m_index < 0 || m_index >= m_queue.size()) {
        stop();
        return;
    }
    const Track& t = m_queue[m_index];
    if (t.missing) {
        m_player->setSource(QUrl());
        m_title->setForegroundRole(QPalette::WindowText);
        m_title->setText(tr("File missing: %1").arg(t.title));
        m_subtitle->setText(t.artist);
        m_subtitle->setVisible(!t.artist.isEmpty());
        m_coverRequest = {};
        updateCover();
        m_title->setToolTip(t.localPath);
        Q_EMIT currentTrackChanged(t.id);
        updateButtons();
        return;
    }
    m_player->setSource(QUrl::fromLocalFile(t.filePath(m_mountPoint)));
    m_player->play();
    m_title->setForegroundRole(QPalette::WindowText);
    m_title->setText(t.title);
    QStringList details;
    if (!t.artist.isEmpty()) details << t.artist;
    if (!t.album.isEmpty()) details << t.album;
    m_subtitle->setText(details.join(QStringLiteral(" — ")));
    m_title->setToolTip(t.title);
    m_subtitle->setToolTip(m_subtitle->text());
    m_subtitle->setVisible(!details.isEmpty());
    m_coverRequest = {m_mountPoint.isEmpty(), t.hasArtwork ? t.id : 0, t.localPath, t.sourceModifiedMs};
    updateCover();
    Q_EMIT currentTrackChanged(t.id);
    updateButtons();
}

void NowPlayingBar::togglePlayPause() {
    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        m_player->pause();
    } else if (m_index >= 0) {
        m_player->play();
    }
}

void NowPlayingBar::next() {
    if (m_index < 0) return;
    ++m_index;
    playCurrent();
}

void NowPlayingBar::previous() {
    if (m_index < 0) return;
    // Restart the song unless we are at its very beginning.
    if (m_player->position() > 3000 || m_index == 0) {
        m_player->setPosition(0);
        return;
    }
    --m_index;
    playCurrent();
}

void NowPlayingBar::stop() {
    m_player->stop();
    m_player->setSource(QUrl());
    m_index = -1;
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
    return m_index >= 0 && m_index < m_queue.size() ? m_queue[m_index].id : 0;
}

void NowPlayingBar::updateButtons() {
    m_play->setIcon(style()->standardIcon(isPlaying() ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    const bool active = m_index >= 0;
    m_prev->setEnabled(active);
    m_next->setEnabled(active);
    m_play->setEnabled(active && !m_queue[m_index].missing);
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
    m_title->setForegroundRole(QPalette::PlaceholderText);
    m_title->setText(tr("Not playing"));
    m_title->setToolTip({});
    m_subtitle->clear();
    m_subtitle->setToolTip({});
    m_subtitle->hide();  // centres "Not playing" next to the cover
    m_coverRequest = {};
    updateCover();
}

void NowPlayingBar::updateCover() {
    const qreal dpr = devicePixelRatioF();
    QPixmap art;
    if (m_covers && m_coverRequest.trackId) art = m_covers->cover(m_coverRequest, kCoverSize);
    m_cover->setPixmap(art.isNull() ? placeholderCover(palette(), dpr) : roundedCover(art, dpr));
}

}  // namespace mampod
