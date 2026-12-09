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

QString normalizedAlbumTag(const QString& tag) {
    QString normalized;
    normalized.reserve(tag.size());
    for (const QChar character : tag.normalized(QString::NormalizationForm_C)) {
        if (!character.isPunct()) normalized.append(character);
    }
    return normalized.simplified().toCaseFolded();
}

}  // namespace

DuplicateTrackIdentity::DuplicateTrackIdentity(const Track& track)
    : DuplicateTrackIdentity(track.title, track.artist, track.album, track.albumArtist, track.compilation,
                             track.discNumber, track.trackNumber, track.lengthMs) {}

DuplicateTrackIdentity::DuplicateTrackIdentity(const QString& title, const QString& artist, const QString& album,
                                               const QString& albumArtist, bool compilation, int disc, int number,
                                               qint64 lengthMs)
    : disc(disc), number(number), lengthMs(lengthMs) {
    if (title.trimmed().isEmpty()) return;
    const QString effectiveAlbumArtist = albumArtist.trimmed().isEmpty()
        ? (compilation ? QStringLiteral("Various Artists") : artist) : albumArtist;
    key = title.simplified().toCaseFolded() + u'\x1f' + artist.simplified().toCaseFolded() + u'\x1f' +
          normalizedAlbumTag(album) + u'\x1f' + normalizedAlbumTag(effectiveAlbumArtist);
}

bool DuplicateTrackIdentity::matches(const DuplicateTrackIdentity& other) const {
    return !key.isEmpty() && key == other.key &&
           (disc <= 0 || other.disc <= 0 || disc == other.disc) &&
           (number <= 0 || other.number <= 0 || number == other.number) &&
           std::abs(lengthMs - other.lengthMs) <= 2000;
}

QVector<QVector<int>> findDuplicateGroups(const QVector<Track>& tracks) {
    QHash<QString, QVector<int>> buckets;
    QList<DuplicateTrackIdentity> identities;
    identities.reserve(tracks.size());
    for (int i = 0; i < tracks.size(); ++i) {
        const auto& identity = identities.emplaceBack(tracks[i]);
        if (!identity.key.isEmpty()) buckets[identity.key].append(i);
    }
    QVector<QVector<int>> result;
    for (auto& bucket : buckets) {
        while (!bucket.isEmpty()) {
            QVector<int> group{bucket.takeLast()};
            for (qsizetype j = bucket.size(); j > 0; --j) {
                const int candidate = bucket[j - 1];
                if (!std::all_of(group.cbegin(), group.cend(), [&](int member) {
                        return identities[member].matches(identities[candidate]);
                    })) continue;
                group.append(candidate);
                // Retain source order so ambiguous copies are grouped predictably.
                bucket.removeAt(j - 1);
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
