#pragma once

#include "device/ChangeSet.h"
#include "library/SyncPlan.h"
#include "library/Track.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>

#include <atomic>
#include <optional>

struct _Itdb_iTunesDB;
struct _Itdb_Track;

namespace mampod {

// What rebuilding an iPod's database would do; from DeviceSession::scanForRebuild.
struct RebuildPlan {
    QString mountPoint;
    // The database can't be read (or is missing): a new one is built from the
    // music files, and playlists, play counts and ratings can't be recovered.
    bool fromScratch = false;
    QString readError;            // why the database couldn't be read
    int tracksInDatabase = 0;
    int filesOnIpod = 0;          // music and video files found on the iPod
    QStringList filesToAdd;       // files on the iPod that the database doesn't list
    // Files the database doesn't list that are copies of songs it does list
    // (or of another file being added): left over by an interrupted sync.
    QStringList copies;
    qint64 copiesBytes = 0;
    bool deleteCopies = false;    // set by the caller: delete `copies` to free space
    int missingFiles = 0;         // database entries whose file is gone
    QString blocker;              // non-empty: rebuilding is not possible

    bool hasWork() const {
        return fromScratch || !filesToAdd.isEmpty() || !copies.isEmpty() || missingFiles > 0;
    }
};

// Owns one open iPod database. Lives on its own worker thread: libgpod is not
// thread-safe, so every call into it happens here, one at a time. The UI talks
// to it only through queued signals and slots.
class DeviceSession : public QObject {
    Q_OBJECT
public:
    explicit DeviceSession(QObject* parent = nullptr);
    ~DeviceSession() override;

    // Thread-safe: asks a running applyChanges() to stop after the current file.
    void requestCancel() { m_cancel = true; }

public Q_SLOTS:
    void open(const QString& mountPoint);
    void close();
    void requestArtwork(quint64 trackId, int size);
    void requestCovers(const QList<quint64>& trackIds, int pixelSize);
    void applyChanges(const mampod::ChangeSet& changes, const QString& description);
    void createBackup(const QString& label);
    void restoreBackup(const QString& backupPath, const QString& description);
    // Closes the database and ejects the drive.
    void eject();
    // Compares the database with the music files on the iPod (read-only) and
    // emits rebuildScanned. If the database at `mountPoint` is not open (it
    // could not be read), plans a rebuild from scratch.
    void scanForRebuild(const QString& mountPoint);
    // Carries out a plan from scanForRebuild: backs up the database, removes
    // entries whose files are gone, adds the files the database doesn't list
    // (in place, nothing is copied), writes it and emits changesApplied.
    void rebuildDatabase(const mampod::RebuildPlan& plan);
    // Carries out a confirmed sync (docs/library-and-sync.md): a backup,
    // removals, tag updates, then additions, writing the database every few
    // songs. syncSaved() follows each write; changesApplied() ends it.
    void sync(const mampod::SyncJob& job);

Q_SIGNALS:
    void restoreFinished(bool ok, const QString& message);
    void ejectFinished(const QString& mountPoint, bool ok, const QString& message);
    void opened(const mampod::SnapshotPtr& snapshot);
    void openFailed(const QString& mountPoint, const QString& error);
    void artworkReady(quint64 trackId, const QImage& image);
    void coversReady(const QHash<quint64, QImage>& covers, int pixelSize);
    void progress(const QString& message, int done, int total);
    void changesApplied(const mampod::ChangeResult& result, const mampod::SnapshotPtr& snapshot);
    void backupFinished(bool ok, const QString& message);
    void rebuildScanned(const mampod::RebuildPlan& plan);
    // After each database write during a sync: iPod songs now copied from
    // library files, and iPod songs that are gone. The library stores these
    // right away, so a stopped sync carries on where it left off.
    void syncFinished(const QString& deviceKey, const QList<mampod::SyncPlaylistLink>& playlistLinks);
    void syncSaved(const QString& deviceKey, const QList<mampod::SyncLink>& linked,
                   const QList<quint64>& forgotten);

private:
    void publish();
    SnapshotPtr buildSnapshot();
    _Itdb_Track* trackById(quint64 id) const;
    bool backupBeforeWrite(const QString& label, ChangeResult* result);

    int deleteTracks(const QList<quint64>& ids, QStringList& retiredFiles);
    int editTracks(const QList<TrackEdit>& edits, ChangeResult* result, QSet<quint64>* artworkUpdated = nullptr);
    // For sync: which file became which song (0 = not added), stopping
    // after the deadline, and how far it got.
    struct AddRun {
        QVector<quint64> idsByFile;
        QVector<int> losslessAacBitrates;
        QStringList copiedFiles;
        QStringList retiredFiles;
        // Files skipped because the song is already on the iPod: that song.
        QVector<quint64> existingByFile;
        QDeadlineTimer deadline{QDeadlineTimer::Forever};
        int processed = 0;
        bool outOfSpace = false;
    };
    QList<quint64> addFiles(const QStringList& files, const AddOptions& options, ChangeResult* result,
                            AddRun& run, const QList<quint64>& replacementIds = {},
                            const QList<std::optional<double>>& volumeGains = {});
    bool writeDatabase(ChangeResult* result, const QStringList& copiedFiles = {},
                       const QStringList& retiredFiles = {});
    // After the database (and iTunesSD) is written to a 3rd/4th gen iPod
    // shuffle: applies a VoiceOver change and speaks new song and playlist
    // names. Problems become warnings; the write itself has succeeded.
    void finishShuffleWrite(ChangeResult* result);
    QList<quint64> changePlaylists(const QList<PlaylistChange>& changes, ChangeResult* result);
    int removeTracksWithoutFiles();
    int addFilesInPlace(const QStringList& files, ChangeResult* result);

    _Itdb_iTunesDB* m_db = nullptr;
    QString m_mountPoint;
    QHash<QString, QString> m_extended;
    QHash<quint64, _Itdb_Track*> m_tracks;
    SnapshotPtr m_snapshot;
    std::optional<bool> m_pendingVoiceOver;  // to set after the next write
    std::atomic<bool> m_cancel{false};
};

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::RebuildPlan)
