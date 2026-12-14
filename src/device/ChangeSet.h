#pragma once

#include <QHash>
#include <QList>
#include <QMetaType>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>

#include "library/SmartRules.h"

#include <optional>

namespace mampod {

// Track fields that can be edited.
enum class TrackField {
    Title,
    Artist,
    AlbumArtist,
    Album,
    Genre,
    Composer,
    Comment,
    Year,
    TrackNumber,
    TrackCount,
    DiscNumber,
    DiscCount,
    Rating,       // 0..5
    Compilation,  // bool
    PlayCount,
    SkipCount,
    SoundCheck,
};

inline size_t qHash(TrackField field, size_t seed = 0) noexcept {
    return ::qHash(static_cast<int>(field), seed);
}

struct TrackEdit {
    QList<quint64> trackIds;
    QHash<TrackField, QVariant> fields;
    QString artworkFile;          // non-empty: replace artwork with this image
    bool removeArtwork = false;
    QString artworkFromSong;      // non-empty: refresh artwork from this audio file
};

struct PlaylistChange {
    // SetRules replaces a smart playlist's rules (and renames it if `name`
    // differs). Create with `rules` makes a smart playlist; trackIds are
    // ignored then, since the rules choose the songs.
    enum class Kind { Create, Rename, Delete, AddTracks, RemoveTracks, SetRules };
    Kind kind = Kind::Create;
    quint64 playlistId = 0;       // ignored for Create
    QString name;                 // Create / Rename / SetRules
    QList<quint64> trackIds;      // Create / AddTracks / RemoveTracks by song ID
    std::optional<SmartRules> rules;  // Create (smart) / SetRules
    // RemoveTracks uses these zero-based playlist entries when provided, in place of trackIds.
    QSet<int> trackPositions;
};

enum class LosslessTarget { Alac, Aac };

struct AddOptions {
    LosslessTarget losslessTarget = LosslessTarget::Alac;
    int aacBitrateKbps = 256;
    bool skipDuplicates = true;   // same artist + title + album already on the iPod
    // Converted files are kept up to this size so they aren't converted again
    // (0 = don't keep them). See ConversionCache.
    qint64 conversionCacheBytes = 0;
    // Songs processed at the same time (0 = automatic).
    int processingThreads = 0;
    // Per-iPod AAC bitrate for lossless sources. Zero uses the usual add policy.
    int losslessAacBitrateKbps = 0;
    bool setSoundCheck = true;
    // What the iPod plays as-is; other lossless files are converted.
    bool alacSupported = true;
    bool aiffSupported = true;
};

// One batch of modifications, applied in a single database write:
// deletions, then edits, then additions, then playlist changes.
struct ChangeSet {
    QList<quint64> deleteTracks;
    QList<TrackEdit> edits;
    QStringList addFiles;
    // Library songs being copied, in the same order as addFiles. Their copies
    // are linked to them for sync (DeviceSession::syncSaved).
    QList<quint64> addLibraryIds;
    QList<std::optional<double>> addVolumeGains; // parallel to addFiles when copying library songs
    AddOptions addOptions;
    QList<PlaylistChange> playlists;
    QString deviceName;           // non-empty: rename the master playlist
    // 3rd/4th gen iPod shuffle: turn VoiceOver on or off.
    std::optional<bool> voiceOver;
    // Tracks added by this change set are appended to this playlist (0 = none).
    quint64 addToPlaylist = 0;

    bool isEmpty() const {
        return deleteTracks.isEmpty() && edits.isEmpty() && addFiles.isEmpty() && playlists.isEmpty() &&
               deviceName.isEmpty() && !voiceOver;
    }
};

struct ChangeResult {
    bool ok = false;
    QString message;              // summary or error
    QStringList warnings;         // per-file problems that did not stop the write
    QString backupPath;
    QString timing;               // per-stage durations, for diagnostics
};

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::ChangeSet)
Q_DECLARE_METATYPE(mampod::ChangeResult)
