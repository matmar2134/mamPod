#pragma once

#include "library/Track.h"

#include <QRandomGenerator>
#include <QSet>
#include <QVector>
#include <algorithm>
#include <utility>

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
        if (!m_shuffle) {
            for (int i = 0; i < index; ++i) m_passed.insert(i);
        }
        playSource(index);
        rebuild();
    }

    void clear() {
        m_source.clear();
        m_remaining.clear();
        m_upNext.clear();
        m_history.clear();
        m_forward.clear();
        m_removed.clear();
        m_passed.clear();
        m_sourceIndex = -1;
        m_mountPoint.clear();
    }

    const Entry* current() const { return m_history.isEmpty() ? nullptr : &m_history.last(); }
    const QVector<Entry>& upNext() const { return m_upNext; }
    const QVector<int>& remaining() const { return m_remaining; }
    const Track& sourceTrack(int index) const { return m_source.at(index); }
    Entry remainingEntry(int row) const {
        const int index = m_remaining.at(row);
        return {m_source.at(index), m_mountPoint, index};
    }
    const QVector<Entry>& forward() const { return m_forward; }
    void removeForward(int row) { m_forward.removeAt(row); }
    void jumpForward(int row) {
        const auto entry = m_forward.at(row);
        m_forward.resize(row);
        if (entry.sourceIndex >= 0) playSource(entry.sourceIndex);
        else m_history.append(entry);
    }
    bool usesMountPoint(const QString& mountPoint) const {
        const auto matches = [&mountPoint](const Entry& entry) { return entry.mountPoint == mountPoint; };
        return (!m_source.isEmpty() && m_mountPoint == mountPoint) ||
               std::any_of(m_upNext.cbegin(), m_upNext.cend(), matches) ||
               std::any_of(m_history.cbegin(), m_history.cend(), matches) ||
               std::any_of(m_forward.cbegin(), m_forward.cend(), matches);
    }
    bool shuffled() const { return m_shuffle; }
    Repeat repeat() const { return m_repeat; }

    void setShuffle(bool enabled) {
        if (m_shuffle == enabled) return;
        m_shuffle = enabled;
        m_forward.clear();
        m_sourceIndex = -1;
        for (auto it = m_history.crbegin(); it != m_history.crend(); ++it) {
            if (it->sourceIndex < 0) continue;
            m_sourceIndex = it->sourceIndex;
            break;
        }
        rebuild();
    }
    void setRepeat(Repeat repeat) { m_repeat = repeat; }

    void enqueue(const QVector<Track>& tracks, const QString& mountPoint, bool first) {
        int index = first ? 0 : int(m_upNext.size());
        for (const auto& track : tracks) m_upNext.insert(index++, {track, mountPoint});
    }
    void removeQueued(int row) { m_upNext.removeAt(row); }
    void removeSource(int row) { m_removed.insert(m_remaining.takeAt(row)); }
    void clearUpNext() { m_upNext.clear(); }

    void replay(Entry entry) {
        entry.sourceIndex = -1;
        m_history.append(std::move(entry));
    }

    void jumpQueued(int row) {
        m_forward.clear();
        m_history.append(m_upNext.takeAt(row));
    }
    void jumpSource(int row) {
        m_forward.clear();
        const int index = m_remaining.at(row);
        for (int i = 0; i <= row; ++i) m_passed.insert(m_remaining.at(i));
        m_remaining.remove(0, row + 1);
        playSource(index);
    }

    bool advance(bool automatic = false) {
        if (automatic && m_repeat == Repeat::One && current()) return true;
        if (!m_upNext.isEmpty()) {
            m_history.append(m_upNext.takeFirst());
        } else if (!m_forward.isEmpty()) {
            const auto entry = m_forward.takeLast();
            if (entry.sourceIndex >= 0) playSource(entry.sourceIndex);
            else m_history.append(entry);
        } else {
            if (m_remaining.isEmpty() && m_repeat == Repeat::All && !m_source.isEmpty()) {
                m_passed.clear();
                rebuildFrom(0, false);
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
        m_passed.insert(index);
        m_history.append({m_source.at(index), m_mountPoint, index});
    }

    void rebuildFrom(int start, bool skipPassed) {
        m_remaining.clear();
        m_remaining.reserve(m_source.size() - start);
        for (int index = start; index < m_source.size(); ++index) {
            if (!m_removed.contains(index) && (!skipPassed || !m_passed.contains(index)))
                m_remaining.append(index);
        }
        if (m_shuffle) {
            auto& random = *QRandomGenerator::global();
            std::shuffle(m_remaining.begin(), m_remaining.end(), random);
        }
    }

    void rebuild() {
        rebuildFrom(m_shuffle ? 0 : m_sourceIndex + 1, m_shuffle);
    }

    QVector<Track> m_source;
    QString m_mountPoint;
    QVector<int> m_remaining;
    QVector<Entry> m_upNext;
    QVector<Entry> m_history;
    QVector<Entry> m_forward;
    QSet<int> m_removed;
    QSet<int> m_passed;
    int m_sourceIndex = -1;
    bool m_shuffle = false;
    Repeat m_repeat = Repeat::Off;
};

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::PlaybackQueue::Entry)
