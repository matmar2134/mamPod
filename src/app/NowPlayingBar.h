#pragma once

#include "library/Track.h"

#include <QWidget>

class QAudioOutput;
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

private:
    void playCurrent();
    void updateButtons();
    static QString formatTime(qint64 ms);

    QMediaPlayer* m_player;
    QAudioOutput* m_audio;
    QToolButton* m_prev;
    QToolButton* m_play;
    QToolButton* m_next;
    QLabel* m_title;
    QLabel* m_elapsed;
    QSlider* m_position;
    QLabel* m_remaining;
    QSlider* m_volume;

    QVector<Track> m_queue;
    int m_index = -1;
    QString m_mountPoint;
    bool m_seeking = false;
};

}  // namespace mampod
