#pragma once

#include "app/CoverCache.h"
#include "app/PlaybackQueue.h"

#include <QPointer>

#include <QWidget>

class QAudioOutput;
class QFrame;
class QLabel;
class QListWidget;
class QMediaPlayer;
class QSlider;
class QPlainTextEdit;
class QTabWidget;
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
    void playQueue(const QVector<Track>& queue, int start, const QString& mountPoint, bool shuffleStart = false);
    void togglePlayPause();
    void next();
    void previous();
    // Stops and releases the current file (before deleting or ejecting).
    void stop();

    const QString& mountPoint() const;
    bool usesMountPoint(const QString& mountPoint) const { return m_queue.usesMountPoint(mountPoint); }
    void enqueue(const QVector<Track>& tracks, const QString& mountPoint, bool first);
    bool shuffled() const { return m_queue.shuffled(); }
    PlaybackQueue::Repeat repeat() const { return m_queue.repeat(); }
    void setShuffle(bool enabled);
    void cycleRepeat();
    void setRepeat(PlaybackQueue::Repeat mode);
    void adjustVolume(int amount);
    bool canPlay() const;
    bool isPlaying() const;
    quint64 currentTrackId() const;
    const Track* currentTrack() const;
    QVector<PlaybackQueue::Entry> playbackHistory(bool includeCurrent = false) const;
    void playHistoryEntry(const PlaybackQueue::Entry& entry);

Q_SIGNALS:
    void playbackOptionsChanged();
    void playbackStateChanged();
    void currentTrackChanged(quint64 trackId);  // 0 when stopped
    void currentTrackMenuRequested(QPoint globalPos);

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
    void refreshQueue();
    void showQueue();
    void refreshLyrics();
    void updateCover();
    void applyCoverMode();
    int largeCoverSize() const;
    static QString formatTime(qint64 ms);

    QMediaPlayer* m_player;
    QAudioOutput* m_audio;
    QToolButton* m_prev;
    QToolButton* m_play;
    QToolButton* m_next;
    QToolButton* m_shuffleButton;
    QToolButton* m_repeatButton;
    QToolButton* m_queueButton;
    QFrame* m_queuePopup = nullptr;
    QListWidget* m_queueList = nullptr;
    QLabel* m_clearQueue = nullptr;
    QTabWidget* m_queueTabs = nullptr;
    QListWidget* m_historyList = nullptr;
    QPlainTextEdit* m_lyrics = nullptr;
    QString m_lyricsPath;
    quint64 m_lyricsRequest = 0;
    QVector<PlaybackQueue::Entry> m_recent;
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

    PlaybackQueue m_queue;
    bool m_seeking = false;
    bool m_expanded = false;  // large artwork instead of the small cover
    QPointer<CoverCache> m_covers;
    CoverRequest m_coverRequest;
};

}  // namespace mampod
