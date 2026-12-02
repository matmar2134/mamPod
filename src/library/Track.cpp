#include "library/Track.h"

#include <QDir>
#include <QHash>

#include <algorithm>
#include <cstdlib>

namespace mampod {

QString Track::filePath(const QString& mountPoint) const {
    if (!localPath.isEmpty()) return localPath;
    if (ipodPath.isEmpty()) return {};
    QString relative = ipodPath;
    relative.replace(u':', u'/');
    while (relative.startsWith(u'/')) relative.remove(0, 1);
    return QDir(mountPoint).filePath(relative);
}

int IpodSnapshot::indexOf(quint64 trackId) const {
    for (int i = 0; i < tracks.size(); ++i) {
        if (tracks[i].id == trackId) return i;
    }
    return -1;
}

// Songs whose artist and title match and whose lengths are within 3 seconds.
QVector<int> findDuplicateTracks(const QVector<Track>& tracks) {
    QHash<QString, QVector<int>> groups;
    for (int i = 0; i < tracks.size(); ++i) {
        const Track& t = tracks[i];
        if (t.title.isEmpty()) continue;
        groups[t.artist.toCaseFolded() + u'\x1f' + t.title.toCaseFolded()].append(i);
    }
    QVector<int> result;
    for (const QVector<int>& group : std::as_const(groups)) {
        if (group.size() < 2) continue;
        for (int a : group) {
            const bool dup = std::any_of(group.begin(), group.end(), [&](int b) {
                return a != b && std::abs(tracks[a].lengthMs - tracks[b].lengthMs) <= 3000;
            });
            if (dup) result.append(a);
        }
    }
    return result;
}

}  // namespace mampod
