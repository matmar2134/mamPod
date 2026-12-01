#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

#include <cstdint>

namespace mampod {

// A plain, Qt-owned copy of one track from the iPod database. Copying the data
// out of libgpod means the UI never holds pointers into GLib-owned memory.
struct Track {
    quint64 id = 0;           // libgpod dbid, unique within one database
    QString title;
    QString artist;
    QString album;
    QString albumArtist;
    QString genre;
    QString composer;
    QString fileType;
    QString ipodPath;         // ":iPod_Control:Music:F00:ABCD.mp3"
    int trackNumber = 0;
    int year = 0;
    int bitrateKbps = 0;
    int sampleRate = 0;
    qint64 lengthMs = 0;
    qint64 sizeBytes = 0;
    int playCount = 0;
    int rating = 0;           // 0..5 stars
    QDateTime added;
};

struct Playlist {
    QString name;
    bool isMaster = false;
    bool isPodcasts = false;
    bool isSmart = false;
    QVector<int> trackIndexes;  // indexes into IpodSnapshot::tracks
};

struct DeviceInfo {
    QString mountPoint;
    QString name;             // the iPod's own name (master playlist name)
    QString model;            // e.g. "Classic"
    QString generation;       // e.g. "Classic (6th Gen.)"
    QString modelNumber;      // e.g. "B147"
    QString firmware;
    QString serial;
    QString firewireGuid;
    double nominalCapacityGb = 0;
    qint64 totalBytes = 0;
    qint64 freeBytes = 0;
    QString fileSystem;
    bool supportsArtwork = false;
    bool supportsVideo = false;
    bool supportsPodcasts = false;
};

// Everything read from one iPod in a single pass.
struct IpodSnapshot {
    DeviceInfo device;
    QVector<Track> tracks;
    QVector<Playlist> playlists;
};

}  // namespace mampod
