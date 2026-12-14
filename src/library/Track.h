#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QVector>

#include <memory>
#include <optional>

#include "library/SmartRules.h"

namespace mampod {

// A plain, Qt-owned copy of one track from the iPod database. Copying the data
// out of libgpod means the UI never holds pointers into GLib-owned memory.
struct Track {
    quint64 id = 0;           // libgpod dbid: stable across reloads and writes
    QString title;
    QString artist;
    QString album;
    QString albumArtist;
    QString genre;
    QString composer;
    QString comment;
    QString fileType;
    QString ipodPath;         // ":iPod_Control:Music:F00:ABCD.mp3"
    QString localPath;        // library songs: the file on the computer
    bool volumeTagsChecked = false;
    std::optional<double> volumeGainDb; // library only
    quint32 soundCheck = 0;             // iPod only
    qint64 sourceModifiedMs = 0;  // library songs: the file's modification time
    int trackNumber = 0;
    int trackCount = 0;
    int discNumber = 0;
    int discCount = 0;
    int year = 0;
    int bitrateKbps = 0;
    int sampleRate = 0;
    qint64 lengthMs = 0;
    qint64 sizeBytes = 0;
    int playCount = 0;
    int recentPlayCount = 0;  // plays on the iPod since the last sync
    int skipCount = 0;
    int rating = 0;           // 0..5 stars
    bool compilation = false;
    bool hasArtwork = false;
    bool artworkChecked = false;
    bool missing = false;     // library songs: the file is gone
    quint32 mediaType = 0;    // ITDB_MEDIATYPE_* flags
    QDateTime added;
    QDateTime lastPlayed;
    QDateTime lastSkipped;

    // Path of the audio file: localPath for library songs, otherwise the file
    // on the mounted iPod.
    QString filePath(const QString& mountPoint) const;
};

struct Playlist {
    enum class Kind { Master, Normal, Smart, Podcasts, Duplicates };

    quint64 id = 0;           // libgpod playlist id (0 for virtual lists)
    QString name;
    Kind kind = Kind::Normal;
    QVector<int> trackIndexes;  // indexes into IpodSnapshot::tracks
    // Smart playlists: their rules, when mamPod can read them (library smart
    // playlists, and iPod ones it understands). trackIndexes holds the songs
    // that match now.
    std::optional<SmartRules> rules;

    bool isEditable() const { return kind == Kind::Normal; }
    bool isSmartEditable() const { return kind == Kind::Smart && rules.has_value(); }
    bool isVirtual() const { return kind == Kind::Duplicates; }
};

struct DeviceInfo {
    QString mountPoint;
    QString name;             // the iPod's own name (master playlist name)
    QString model;            // e.g. "Classic (Black)"
    QString generation;       // e.g. "iPod classic (6th gen)"
    QString modelNumber;      // e.g. "MB147"
    QString firmware;
    QString serial;
    QString backupKey;        // local backup identity, stable across renames
    QString firewireGuid;
    double nominalCapacityGb = 0;
    qint64 totalBytes = 0;
    qint64 freeBytes = 0;
    QString fileSystem;
    bool isDrive = false;     // false for a copied iPod_Control folder
    bool isLibrary = false;   // the library on the computer, not an iPod
    bool supportsArtwork = false;
    bool supportsVideo = false;
    bool supportsPodcasts = false;
    // 1-4 for an iPod shuffle, which has no screen and plays from iTunesSD;
    // 0 for every other iPod.
    int shuffleGeneration = 0;
    // 3rd/4th gen shuffle: VoiceOver speaks song and playlist names.
    bool voiceOver = false;
    bool supportsAlac = true;
    bool supportsAiff = true;
    bool canWrite = false;    // database checksum requirements are met
    QString writeBlocker;     // why canWrite is false
};

// Everything read from one iPod in a single pass. Immutable once built.
struct IpodSnapshot {
    DeviceInfo device;
    QVector<Track> tracks;
    QVector<Playlist> playlists;

    int indexOf(quint64 trackId) const;
};

using SnapshotPtr = std::shared_ptr<const IpodSnapshot>;

// The key identifies candidate copies. Numbering and duration are checked
// separately because missing numbers match known numbers.
struct DuplicateTrackIdentity {
    explicit DuplicateTrackIdentity(const Track& track);
    DuplicateTrackIdentity(const QString& title, const QString& artist, const QString& album,
                           const QString& albumArtist, bool compilation, int disc, int number, qint64 lengthMs);

    bool matches(const DuplicateTrackIdentity& other) const;

    QString key;
    int disc;
    int number;
    qint64 lengthMs;
};

// Each pair in a group has matching metadata and lengths within two seconds.
QVector<QVector<int>> findDuplicateGroups(const QVector<Track>& tracks);
int preferredDuplicate(const QVector<Track>& tracks, const QVector<int>& group);

struct DuplicateRemoval {
    quint64 keeper = 0;
    QList<quint64> extras;
};

QVector<int> findDuplicateTracks(const QVector<Track>& tracks);

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::SnapshotPtr)
