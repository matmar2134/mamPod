#pragma once

#include "library/Track.h"

#include <QRandomGenerator>
#include <QVector>
#include <algorithm>
#include <numeric>

namespace mampod {

class PlaybackQueue {
public:
    enum class Repeat { Off, All, One };
    struct Entry {
        Track track;
        QString mountPoint;
        int sourceIndex = -1;
    };

    void start(const QVector<Track>& tracks, int index, const QString& mountPoint, bool shuffleStart = false) {
        clear();
        m_source = tracks;
        m_mountPoint = mountPoint;
        if (index < 0 || index >= tracks.size()) return;
        if (shuffleStart) index = QRandomGenerator::global()->bounded(int(tracks.size()));
        playSource(index);
        rebuild();
    }

    void clear() {
        m_source.clear();
        m_remaining.clear();
        m_upNext.clear();
        m_history.clear();
        m_forward.clear();
        m_sourceIndex = -1;
        m_mountPoint.clear();
    }

    const Entry* current() const { return m_history.isEmpty() ? nullptr : &m_history.last(); }
    const QVector<Entry>& upNext() const { return m_upNext; }
    const QVector<int>& remaining() const { return m_remaining; }
    const Track& sourceTrack(int index) const { return m_source.at(index); }
    bool shuffled() const { return m_shuffle; }
    Repeat repeat() const { return m_repeat; }

    void setShuffle(bool enabled) {
        if (m_shuffle == enabled) return;
        m_shuffle = enabled;
        m_forward.clear();
        rebuild();
    }
    void setRepeat(Repeat repeat) { m_repeat = repeat; }

    void enqueue(const QVector<Track>& tracks, const QString& mountPoint, bool first) {
        int index = first ? 0 : int(m_upNext.size());
        for (const auto& track : tracks) m_upNext.insert(index++, {track, mountPoint});
    }
    void removeQueued(int row) { m_upNext.removeAt(row); }
    void removeSource(int row) { m_remaining.removeAt(row); }
    void clearUpNext() { m_upNext.clear(); }

    void jumpQueued(int row) {
        m_forward.clear();
        m_history.append(m_upNext.takeAt(row));
    }
    void jumpSource(int row) {
        m_forward.clear();
        const int index = m_remaining.at(row);
        m_remaining.remove(0, row + 1);
        playSource(index);
    }

    bool advance(bool automatic = false) {
        if (automatic && m_repeat == Repeat::One && current()) return true;
        if (!m_upNext.isEmpty()) {
            m_history.append(m_upNext.takeFirst());
        } else if (!m_forward.isEmpty()) {
            m_history.append(m_forward.takeLast());
        } else {
            if (m_remaining.isEmpty() && m_repeat == Repeat::All && !m_source.isEmpty()) {
                fillRemaining(0);
                if (m_shuffle && m_remaining.size() > 1 && m_remaining.first() == m_sourceIndex)
                    m_remaining.swapItemsAt(0, 1);
            }
            if (m_remaining.isEmpty()) return false;
            playSource(m_remaining.takeFirst());
        }
        return true;
    }

    bool back() {
        if (m_history.size() < 2) return false;
        m_forward.append(m_history.takeLast());
        return true;
    }

private:
    void playSource(int index) {
        m_sourceIndex = index;
        m_history.append({m_source.at(index), m_mountPoint, index});
    }

    void fillRemaining(int start) {
        m_remaining.resize(m_source.size() - start);
        std::iota(m_remaining.begin(), m_remaining.end(), start);
        if (m_shuffle) {
            auto& random = *QRandomGenerator::global();
            std::shuffle(m_remaining.begin(), m_remaining.end(), random);
        }
    }

    void rebuild() {
        fillRemaining(m_shuffle ? 0 : m_sourceIndex + 1);
        if (m_shuffle) {
            for (const auto& entry : m_history) {
                if (entry.sourceIndex >= 0) m_remaining.removeOne(entry.sourceIndex);
            }
        }
    }

    QVector<Track> m_source;
    QString m_mountPoint;
    QVector<int> m_remaining;
    QVector<Entry> m_upNext;
    QVector<Entry> m_history;
    QVector<Entry> m_forward;
    int m_sourceIndex = -1;
    bool m_shuffle = false;
    Repeat m_repeat = Repeat::Off;
};

}  // namespace mampod
