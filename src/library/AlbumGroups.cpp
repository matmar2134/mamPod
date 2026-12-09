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

QString albumFolder(const Track& track) {
    return track.localPath.isEmpty() ? QString() : QFileInfo(track.localPath).absolutePath();
}

QString albumKey(const Track& track, const QString& album, const QString& folder, QString& artist) {
    if (album.isEmpty() || track.missing) return {};
    artist = uniqueArtists(track.albumArtist);
    QString key;
    const QString variousArtists = QStringLiteral("Various Artists");
    if ((artist.isEmpty() && track.compilation) || artist.compare(variousArtists, Qt::CaseInsensitive) == 0) {
        artist = variousArtists;
        key = folder.toCaseFolded();  // two compilations can share a name
    } else if (artist.isEmpty()) {
        artist = uniqueArtists(track.artist);
    }
    return key + u'\x1f' + artist.toCaseFolded() + u'\x1f' + album.toCaseFolded();
}

}  // namespace

QString taggedAlbumKey(const Track& track) {
    QString artist;
    return albumKey(track, track.album.simplified(), albumFolder(track), artist);
}

QList<AlbumGroup> groupAlbums(const IpodSnapshot& source, const QSet<quint64>* only, AlbumGrouping grouping) {
    QList<AlbumGroup> albums;
    QHash<QString, int> byKey;
    QList<QHash<int, int>> years;
    for (const Track& t : source.tracks) {
        if (t.missing) continue;
        const QString album = t.album.simplified();
        const QString title = t.title.simplified();
        const QString folder = albumFolder(t);
        const bool single = album.isEmpty() || album.compare(title, Qt::CaseInsensitive) == 0;
        if (single && grouping != AlbumGrouping::TaggedAlbums) {
            if (grouping == AlbumGrouping::AlbumsAndSingles && !title.isEmpty()) {
                AlbumGroup group;
                group.artist = uniqueArtists(t.artist);
                group.album = title;
                group.year = t.year;
                group.trackIds = {t.id};
                if (!folder.isEmpty()) group.folders = {folder};
                group.withArtwork = t.hasArtwork ? 1 : 0;
                group.artworkTrackId = t.hasArtwork ? t.id : 0;
                group.single = true;
                albums.append(group);
                years.append(QHash<int, int>());
            }
            continue;
        }
        QString artist;
        const QString key = albumKey(t, album, folder, artist);
        if (key.isEmpty()) continue;

        auto it = byKey.find(key);
        if (it == byKey.end()) {
            it = byKey.insert(key, static_cast<int>(albums.size()));
            AlbumGroup group;
            group.artist = artist;
            group.album = album;
            albums.append(group);
            years.append(QHash<int, int>());
        }
        AlbumGroup& group = albums[*it];
        group.trackIds.append(t.id);
        if (!folder.isEmpty() && !group.folders.contains(folder)) group.folders.append(folder);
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
