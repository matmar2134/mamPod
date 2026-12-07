#pragma once

#include "device/ChangeSet.h"
#include "library/LibraryOrganizer.h"
#include "library/SyncPlan.h"
#include "library/Track.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

Q_MOC_INCLUDE("library/AcoustIdLookup.h")

namespace mampod {

class LibraryDatabase;
struct SoundSuggestion;

// Summary of one scan of the library folders.
struct LibraryScanResult {
    bool ok = false;
    QString message;          // summary or error
    int added = 0;            // new files read
    int updated = 0;          // changed files read again
    int missing = 0;          // songs whose files are gone (kept, shown as missing)
    int found = 0;            // songs that were missing and are back
    QStringList warnings;     // files that could not be read
};

struct LibraryImportResult {
    bool ok = false;
    QString message;
    int songsAdded = 0;
    int statsUpdated = 0;
    int playlistsCreated = 0;
    int playlistsUpdated = 0;
    int smartPlaylistsImported = 0;
    int matchedByDetails = 0;  // iTunes songs whose file moved, found by artist, title and album
    QStringList missing;
    QStringList unmatched;
    QStringList skipped;
};

// The music library on the computer (docs/library-and-sync.md, stage 1).
//
// Like DeviceSession, it lives on its own worker thread and the UI talks to it
// only through queued signals and slots. It publishes the library as an
// IpodSnapshot so the song table, search, playback and editing work unchanged:
//   - device.isLibrary is true, device.name is "Library", device.mountPoint is
//     empty, canWrite is true
//   - Track::id is the library's own song id; Track::localPath is the file,
//     Track::missing is set when the file is gone
//   - playlists[0] is the Master playlist (every song); the rest are the
//     library's normal playlists, with their own ids
//
// applyChanges() takes the same ChangeSet as an iPod:
//   - edits write the tags into the files themselves (TagLib), then the
//     library; ratings are kept in the library only
//   - deleteTracks removes songs from the library, never the files
//   - addFiles adds files to the library (folders are expanded); they do not
//     need to be inside a library folder
//   - playlist changes work as on an iPod
class LibrarySession : public QObject {
    Q_OBJECT
public:
    using VolumeAnalyzer = std::function<std::optional<double>(const QString&, const std::atomic<bool>&, QString*)>;

    explicit LibrarySession(QObject* parent = nullptr);
    explicit LibrarySession(VolumeAnalyzer analyzer, QObject* parent = nullptr);
    ~LibrarySession() override;

    // Where the library is kept: MAMPOD_DATA_DIR, or %LOCALAPPDATA%\mamPod,
    // plus "/library.sqlite".
    static QString defaultPath();

    // Thread-safe: asks a running scan or applyChanges() to stop after the
    // current file. Everything done so far is kept.
    void requestCancel() { m_cancel = true; }
    void identifySongs(const QList<Track>& tracks, const QString& userKey,
                       const std::shared_ptr<std::atomic<bool>>& cancel, int processingThreads = 0);

public Q_SLOTS:
    // Opens (creating if needed) the library. Emits opened() or openFailed().
    // An empty path means defaultPath().
    void open(const QString& path = QString());
    void close();

    // Folders the library watches. Adding a folder scans it; removing one
    // removes its songs from the library (never the files).
    void addFolder(const QString& folder);
    void removeFolder(const QString& folder);
    // Re-reads changed files, adds new ones and marks missing ones in every
    // library folder. Cheap when nothing changed (size + modification time).
    void rescan();
    void checkArtwork();
    void analyzeVolume(const QList<quint64>& trackIds, int processingThreads = 0);
    // Imports only the supplied files. Cancellation rolls back the import.
    void importITunesLibrary(const QString& path);
    void importPlaylists(const QStringList& paths);

    void removeExtraCopies(const QList<mampod::DuplicateRemoval>& groups);
    void requestArtwork(quint64 trackId, int size);
    void applyChanges(const mampod::ChangeSet& changes, const QString& description, bool organize = false);
    void previewOrganization();
    void organizeLibrary(const QList<mampod::LibraryMove>& moves);

    AddOptions deviceAddOptions(const QString& deviceKey, const AddOptions& options) const;
    QHash<quint64, quint64> linkedLibraryTracks(const QString& deviceKey, QString* error) const;
    bool importDeviceStats(const mampod::SnapshotPtr& ipod);
    // Imports device stats before emitting syncPlanned().
    void setSyncSettings(const QString& deviceKey, const QString& name, const mampod::SyncSettings& settings);
    void readSyncSettings(const QString& deviceKey, bool forSummary = false);
    void setSummaryConversion(const QString& deviceKey, const QString& name, bool convert, int bitrate);
    void planSync(const mampod::SnapshotPtr& ipod, const mampod::AddOptions& options, bool onConnect = false);
    // Stores links: adopted songs when a sync starts, then DeviceSession::syncSaved().
    void finishSync(const QString& deviceKey, const QList<mampod::SyncPlaylistLink>& playlistLinks);
    void recordSyncLinks(const QString& deviceKey, const QList<mampod::SyncLink>& linked,
                         const QList<quint64>& forgotten);

Q_SIGNALS:
    void opened(const mampod::SnapshotPtr& snapshot, const QStringList& folders);
    void openFailed(const QString& error);
    void progress(const QString& message, int done, int total);
    void scanFinished(const mampod::LibraryScanResult& result, const mampod::SnapshotPtr& snapshot,
                      const QStringList& folders);
    void importFinished(const mampod::LibraryImportResult& result, const mampod::SnapshotPtr& snapshot);
    void organizationPreviewed(const QList<mampod::LibraryMove>& moves);
    void libraryOrganized(const mampod::ChangeResult& result, const mampod::SnapshotPtr& snapshot);
    void duplicatesRemoved(const mampod::ChangeResult& result, const mampod::SnapshotPtr& snapshot);
    void changesApplied(const mampod::ChangeResult& result, const mampod::SnapshotPtr& snapshot);
    void volumeAnalyzed(const mampod::ChangeResult& result, const mampod::SnapshotPtr& snapshot);
    void soundSuggestionFound(int index, const mampod::SoundSuggestion& suggestion);
    void soundIdentificationFinished(bool needsUserKey);
    void artworkChecked(int checked, const mampod::SnapshotPtr& snapshot);
    void artworkReady(quint64 trackId, const QImage& image);
    // During a long scan, every few seconds: the library so far, so songs
    // appear while the rest are still being read. scanFinished() follows.
    void updated(const mampod::SnapshotPtr& snapshot);
    void deviceStatsMessage(const QString& message);
    void syncPlanned(const mampod::SyncSettings& settings, const mampod::SyncPlan& plan, const mampod::SyncJob& job,
                     const QList<mampod::SyncLink>& adopted);
    void syncLinksFailed(const QString& error);
    void summarySettingsRead(const QString& deviceKey, const mampod::SyncSettings& settings);
    void syncSettingsRead(const QString& deviceKey, const mampod::SyncSettings& settings);

private:
    void publish();
    QList<LibraryMove> organizationPlan(const IpodSnapshot& snapshot, const QSet<quint64>* ids = nullptr) const;
    int organizeFiles(const QList<LibraryMove>& moves, QStringList& failures);
    void importFiles(const QStringList& paths, bool itunes);

    std::unique_ptr<LibraryDatabase> m_db;
    SnapshotPtr m_snapshot;
    VolumeAnalyzer m_analyzeVolume;
    std::atomic<bool> m_cancel{false};
};

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::LibraryScanResult)
Q_DECLARE_METATYPE(mampod::LibraryImportResult)
