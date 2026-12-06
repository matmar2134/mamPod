#pragma once

#include "app/CoverCache.h"
#include "library/Track.h"

#include <QPointer>

#include <QWidget>

class QAudioOutput;
class QFrame;
class QLabel;
class QMediaPlayer;
class QSlider;
class QToolButton;

namespace mampod {

// Playback controls. Plays files straight from the iPod's storage.
class NowPlayingBar : public QWidget {
    Q_OBJECT
public:
    explicit NowPlayingBar(QWidget* parent = nullptr);

    // Plays `queue` starting at `start`. Files are read from `mountPoint`.
    // Shows the playing song's cover from `cache`.
    void setCoverCache(CoverCache* cache);
    // The cover, title and artist of the playing song. Hidden when idle; the
    // main window places it at the bottom of the sidebar.
    QWidget* infoCard() const;
    void playQueue(const QVector<Track>& queue, int start, const QString& mountPoint);
    void togglePlayPause();
    void next();
    void previous();
    // Stops and releases the current file (before deleting or ejecting).
    void stop();

    const QString& mountPoint() const { return m_mountPoint; }
    bool isPlaying() const;
    quint64 currentTrackId() const;

Q_SIGNALS:
    void currentTrackChanged(quint64 trackId);  // 0 when stopped

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void playCurrent();
    void updateButtons();
    void showIdle();
    void setCardText(const QString& title, const QString& subtitle);
    void elideCardText();
    void updateIcons();
    void updateCover();
    void applyCoverMode();
    int largeCoverSize() const;
    static QString formatTime(qint64 ms);

    QMediaPlayer* m_player;
    QAudioOutput* m_audio;
    QToolButton* m_prev;
    QToolButton* m_play;
    QToolButton* m_next;
    QFrame* m_card;
    QLabel* m_cover;
    QLabel* m_largeCover;
    QLabel* m_title;
    QLabel* m_subtitle;
    QLabel* m_elapsed;
    QSlider* m_position;
    QLabel* m_remaining;
    QSlider* m_volume;
    QLabel* m_volumeIcon = nullptr;
    QString m_fullTitle;
    QString m_fullSubtitle;

    QVector<Track> m_queue;
    int m_index = -1;
    QString m_mountPoint;
    bool m_seeking = false;
    bool m_expanded = false;  // large artwork instead of the small cover
    QPointer<CoverCache> m_covers;
    CoverRequest m_coverRequest;
};

}  // namespace mampod
