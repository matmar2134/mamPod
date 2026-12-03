#include "library/Track.h"

#include <QDir>
#include <QHash>

#include <algorithm>
#include <cstdlib>
#include <tuple>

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

namespace {

// Different numbered tracks of the same album: versions, not copies.
bool differentVersions(const Track& a, const Track& b) {
    return a.trackNumber > 0 && b.trackNumber > 0 &&
           (a.trackNumber != b.trackNumber || a.discNumber != b.discNumber) &&
           a.album.toCaseFolded() == b.album.toCaseFolded();
}

}  // namespace

QVector<QVector<int>> findDuplicateGroups(const QVector<Track>& tracks) {
    QHash<QString, QVector<int>> buckets;
    for (int i = 0; i < tracks.size(); ++i) {
        const Track& t = tracks[i];
        if (!t.title.isEmpty())
            buckets[t.artist.toCaseFolded() + u'\x1f' + t.title.toCaseFolded()].append(i);
    }
    QVector<QVector<int>> result;
    for (auto& bucket : buckets) {
        while (!bucket.isEmpty()) {
            QVector<int> group{bucket.takeLast()};
            for (qsizetype i = 0; i < group.size(); ++i) {
                const Track& a = tracks[group[i]];
                for (qsizetype j = bucket.size(); j > 0; --j) {
                    const Track& b = tracks[bucket[j - 1]];
                    if (std::abs(a.lengthMs - b.lengthMs) > 3000) continue;
                    // Never put two versions from one album in a group, not even
                    // through a third copy that matches both, or removing extra
                    // copies would delete one of them.
                    if (std::any_of(group.begin(), group.end(),
                                    [&](int member) { return differentVersions(tracks[member], b); }))
                        continue;
                    group.append(bucket[j - 1]);
                    bucket[j - 1] = bucket.last();
                    bucket.removeLast();
                }
            }
            if (group.size() > 1) {
                std::sort(group.begin(), group.end());
                result.append(std::move(group));
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

QVector<int> findDuplicateTracks(const QVector<Track>& tracks) {
    QVector<int> result;
    for (const auto& group : findDuplicateGroups(tracks)) result += group;
    std::sort(result.begin(), result.end());
    return result;
}

int preferredDuplicate(const QVector<Track>& tracks, const QVector<int>& group) {
    const auto rank = [](const Track& track) {
        const QString type = track.fileType.toCaseFolded();
        const bool lossless = type.startsWith(u"apple lossless") || type.startsWith(u"alac") ||
                              type.startsWith(u"flac") || type.startsWith(u"wav ") || type == u"wav" ||
                              type.startsWith(u"aiff");
        return std::tuple(track.missing, !lossless, -track.bitrateKbps, -track.playCount,
                          !track.added.isValid(), track.added, track.id);
    };
    return *std::min_element(group.begin(), group.end(), [&](int a, int b) {
        return rank(tracks[a]) < rank(tracks[b]);
    });
}

}  // namespace mampod
