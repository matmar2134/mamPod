#pragma once

#include "library/Track.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace mampod {

// The library's songs grouped into albums, for finding album artwork.
struct AlbumGroup {
    QString artist;            // album artist; "Various Artists" for compilations
    QString album;
    int year = 0;              // the most common year among its songs
    QList<quint64> trackIds;
    QStringList folders;       // where its files are
    int withArtwork = 0;       // songs that have embedded artwork
    quint64 artworkTrackId = 0;  // a song whose artwork shows the album's current cover

    bool hasArtwork() const { return withArtwork == trackIds.size(); }
    bool missingArtwork() const { return withArtwork == 0; }
};

// Groups songs by album artist (or artist) and album name, ignoring case.
// Compilations without an album artist are grouped by album and folder.
// Songs without an album name, and missing files, are left out. With `only`,
// albums are limited to those that contain at least one of those songs.
QList<AlbumGroup> groupAlbums(const IpodSnapshot& library, const QSet<quint64>* only = nullptr);

}  // namespace mampod
