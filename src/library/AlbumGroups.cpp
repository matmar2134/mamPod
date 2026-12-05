#include "library/AlbumGroups.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace mampod {

namespace {

// Taggers sometimes store several artists as "A;B", or the same one twice
// ("A;A"). Show each artist once.
QString uniqueArtists(const QString& value) {
    if (!value.contains(u';')) return value.trimmed();
    QStringList parts;
    QSet<QString> seen;
    for (const QString& part : value.split(u';', Qt::SkipEmptyParts)) {
        const QString name = part.trimmed();
        if (!name.isEmpty() && !seen.contains(name.toCaseFolded())) {
            seen.insert(name.toCaseFolded());
            parts << name;
        }
    }
    return parts.join(QStringLiteral("; "));
}

}  // namespace

QList<AlbumGroup> groupAlbums(const IpodSnapshot& library, const QSet<quint64>* only) {
    QList<AlbumGroup> albums;
    QHash<QString, int> byKey;
    QList<QHash<int, int>> years;
    for (const Track& t : library.tracks) {
        if (t.missing || t.album.trimmed().isEmpty()) continue;
        const QString folder = QFileInfo(t.localPath).absolutePath();
        QString artist = uniqueArtists(t.albumArtist);
        QString key;
        const QString variousArtists = QStringLiteral("Various Artists");
        if ((artist.isEmpty() && t.compilation) || artist.compare(variousArtists, Qt::CaseInsensitive) == 0) {
            artist = variousArtists;
            key = folder.toCaseFolded();  // two compilations can share a name
        } else if (artist.isEmpty()) {
            artist = uniqueArtists(t.artist);
        }
        key += QChar(0x1f) + artist.toCaseFolded() + QChar(0x1f) + t.album.simplified().toCaseFolded();

        auto it = byKey.find(key);
        if (it == byKey.end()) {
            it = byKey.insert(key, static_cast<int>(albums.size()));
            AlbumGroup group;
            group.artist = artist;
            group.album = t.album.simplified();
            albums.append(group);
            years.append(QHash<int, int>());
        }
        AlbumGroup& group = albums[*it];
        group.trackIds.append(t.id);
        if (!group.folders.contains(folder)) group.folders.append(folder);
        if (t.hasArtwork) {
            ++group.withArtwork;
            if (!group.artworkTrackId) group.artworkTrackId = t.id;
        }
        if (t.year > 0) ++years[*it][t.year];
    }

    for (int i = 0; i < albums.size(); ++i) {
        int best = 0;
        for (auto it = years[i].cbegin(); it != years[i].cend(); ++it) {
            if (it.value() > best || (it.value() == best && it.key() < albums[i].year)) {
                best = it.value();
                albums[i].year = it.key();
            }
        }
    }
    if (only) {
        albums.erase(std::remove_if(albums.begin(), albums.end(),
                                    [only](const AlbumGroup& a) {
                                        return std::none_of(a.trackIds.begin(), a.trackIds.end(),
                                                            [only](quint64 id) { return only->contains(id); });
                                    }),
                     albums.end());
    }
    std::sort(albums.begin(), albums.end(), [](const AlbumGroup& a, const AlbumGroup& b) {
        const int byArtist = QString::localeAwareCompare(a.artist, b.artist);
        return byArtist != 0 ? byArtist < 0 : QString::localeAwareCompare(a.album, b.album) < 0;
    });
    return albums;
}

}  // namespace mampod
