#pragma once

#include <algorithm>

#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>

namespace mampod {

// What sync puts on an iPod (docs/library-and-sync.md, "What goes on the iPod").
enum class SyncMode {
    Manual,      // nothing automatic: only songs dragged over, kept up to date
    Everything,  // the whole library
    Selected,    // chosen playlists, artists, albums and genres
};

struct SyncSettings {
    SyncMode mode = SyncMode::Manual;
    // Selected mode. Playlists are library playlist ids; artists match the
    // artist or album artist; albums use albumKey(); all case-insensitive.
    QList<quint64> playlists;
    QStringList artists;
    QStringList albums;
    QStringList genres;
    // Remove iPod songs that didn't come from the library. Off by default.
    bool removeUnknown = false;
    bool syncOnConnect = false;
    bool convertLosslessToAac = false;
    int losslessAacBitrateKbps = 256;

    AddOptions addOptions(AddOptions defaults) const;

    static QString albumKey(const QString& artist, const QString& album);
    bool operator==(const SyncSettings&) const = default;
};

// Which library song an iPod song was copied from (a device_tracks row).
struct SyncLink {
    quint64 ipodTrackId = 0;
    quint64 libraryTrackId = 0;    // 0: came from the library, but that song was removed
    qint64 sourceSize = 0;         // the library file represented by this link
    qint64 sourceModifiedMs = 0;
    // Last recorded values on this iPod.
    int playCount = 0;
    int skipCount = 0;
    int rating = 0;
    bool artworkChanged = false;
    int losslessAacBitrateKbps = 0;  // Per-iPod policy used to make this copy, if any.
    bool operator==(const SyncLink&) const = default;
};

struct SyncPlaylistLink {
    quint64 ipodPlaylistId = 0;
    quint64 libraryPlaylistId = 0;  // 0: removed from the library
};

struct SyncPlaylistChange {
    enum class Kind { Create, Update, Remove, Adopt };
    Kind kind;
    SyncPlaylistLink link;
    QString name;
    QList<quint64> libraryTrackIds;
    std::optional<SmartRules> rules = {};  // Playlist operands still use library IDs.
    QString smartFallbackReason = {};
};

inline constexpr int kSyncBatchSize = 50;
inline constexpr qint64 kTransferFreeSpaceMargin = 64LL * 1024 * 1024;

struct SyncPlan {
    QList<SyncPlaylistChange> playlists;
    QList<SyncPlaylistLink> retainedPlaylists;
    QHash<quint64, quint64> ipodTracksByLibrary;
    // Wanted library songs that aren't on the iPod yet.
    QList<quint64> add;
    // iPod songs that match a wanted library song (copied by iTunes or before
    // the library existed): linked instead of copied again.
    QList<SyncLink> adopt;
    // The iPod copies to replace because the file or conversion setting changed.
    QList<SyncLink> updateFiles;
    // Format changes by library ID. True means AAC, false means lossless.
    QHash<quint64, bool> conversionUpdates;
    QList<quint64> addAsAac;
    qint64 conversionBytesSaved = 0;
    // Tag changes to bring iPod songs in line with the library (iPod track ids).
    QList<TrackEdit> updateInfo;
    // Stats edits and the links to refresh after saving stats or artwork.
    QList<TrackEdit> updateStats;
    QList<SyncLink> statsLinks;
    // iPod songs copied from the library that are no longer wanted.
    QList<quint64> remove;
    // iPod songs that didn't come from the library: removed only when the
    // settings say so, otherwise kept.
    QList<quint64> removeUnknown;
    int keepUnknown = 0;
    // Song ids for expanding the kept count in the preview.
    QList<quint64> keptUnknownIds;
    // Wanted songs whose file is missing; skipped.
    QList<quint64> missing;

    qint64 bytesToAdd = 0;       // estimated, after conversion
    qint64 bytesToRemove = 0;
    qint64 freeBytes = 0;        // free space on the iPod now

    qint64 peakBytesNeeded = 0;  // includes the space held until replacement batches are saved
    qint64 bytesNeeded() const { return std::max(peakBytesNeeded, bytesToAdd - bytesToRemove); }
    bool fits() const { return bytesNeeded() <= freeBytes; }
    bool isEmpty() const {
        return add.isEmpty() && adopt.isEmpty() && updateFiles.isEmpty() && updateInfo.isEmpty() &&
               updateStats.isEmpty() && remove.isEmpty() && removeUnknown.isEmpty() && playlists.isEmpty();
    }
};

// Builds the plan without changing anything. `library` is the library
// snapshot (track ids are library ids), `ipod` the iPod's, `links` the
// device_tracks rows for this iPod. Links to songs no longer on the iPod are
// ignored.
SyncPlan buildSyncPlan(const IpodSnapshot& library, const IpodSnapshot& ipod, const SyncSettings& settings,
                       const QList<SyncLink>& links, const AddOptions& options,
                       const QList<SyncPlaylistLink>& playlistLinks = {}, bool firstSync = true);

// Estimated size of a library song once on the iPod (after conversion).
qint64 estimatedSizeOnIpod(const Track& libraryTrack, const AddOptions& options);

// What the device thread does for a confirmed plan (DeviceSession::sync).
struct SyncAddition {
    quint64 libraryTrackId = 0;
    QString path;
    qint64 sourceSize = 0;
    qint64 sourceModifiedMs = 0;
    int playCount = 0;
    int skipCount = 0;
    int rating = 0;
    QDateTime added;
    QDateTime lastPlayed;
    QDateTime lastSkipped;
    std::optional<double> volumeGainDb = {};
};

struct SyncReplacement {
    QString path;
    SyncLink link;
    std::optional<double> volumeGainDb = {};
};

struct SyncJob {
    QString deviceKey;             // DeviceInfo::backupKey of the iPod
    QList<quint64> removeTracks;   // iPod track ids
    QList<TrackEdit> edits;
    QList<SyncLink> statsLinks;
    QList<SyncAddition> additions;
    QList<SyncReplacement> replacements;
    QList<SyncPlaylistChange> playlists;
    QList<SyncPlaylistLink> retainedPlaylists;
    QHash<quint64, quint64> ipodTracksByLibrary;
    AddOptions options;
    // The iPod database is written after this many added songs, or this long,
    // whichever comes first, so a stopped sync keeps what it did.
    int batchSize = kSyncBatchSize;
    qint64 batchMs = 2 * 60 * 1000;

    bool isEmpty() const {
        return removeTracks.isEmpty() && edits.isEmpty() && additions.isEmpty() && replacements.isEmpty() &&
               playlists.isEmpty();
    }
};

SyncJob makeSyncJob(const SyncPlan& plan, const IpodSnapshot& library, const QString& deviceKey,
                    const AddOptions& options);

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::SyncSettings)
Q_DECLARE_METATYPE(mampod::SyncPlan)
Q_DECLARE_METATYPE(mampod::SyncJob)
Q_DECLARE_METATYPE(QList<mampod::SyncLink>)
Q_DECLARE_METATYPE(QList<mampod::SyncPlaylistLink>)
