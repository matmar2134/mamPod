#pragma once

#include "library/Track.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace mampod {

// Songs grouped for browsing or lookups.
struct AlbumGroup {
    QString artist;            // album artist; "Various Artists" for compilations
    QString album;             // album name, or the song title for a single
    int year = 0;              // the most common year among its songs
    QList<quint64> trackIds;
    QStringList folders;       // where its files are
    int withArtwork = 0;       // songs that have artwork in this source
    quint64 artworkTrackId = 0;  // a song whose artwork shows the album's current cover
    bool single = false;

    bool hasArtwork() const { return withArtwork == trackIds.size(); }
    bool missingArtwork() const { return withArtwork == 0; }
};

enum class AlbumGrouping { TaggedAlbums, AlbumsAndSingles, AlbumsOnly };

// The browse group for a tagged song, or an empty key when it has no group.
QString taggedAlbumKey(const Track& track);

// Groups songs by album artist (or artist) and album name, ignoring case.
// Compilations without an album artist are grouped by album and folder.
// For lookups, songs with no album name or an album matching their title
// count as singles. Missing songs are left out. A selection keeps groups
// containing at least one selected song.
QList<AlbumGroup> groupAlbums(const IpodSnapshot& source, const QSet<quint64>* only = nullptr,
                             AlbumGrouping grouping = AlbumGrouping::TaggedAlbums);

}  // namespace mampod
