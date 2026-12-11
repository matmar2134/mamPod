#pragma once

#include "device/ChangeSet.h"
#include "library/SyncPlan.h"
#include "library/Track.h"
#include "media/TagReader.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <atomic>
#include <functional>

namespace mampod {

// SQLite storage for the library (docs/library-and-sync.md). Not thread-safe:
// each instance has its own connection and is used on one thread only
// (LibrarySession's worker thread).
//
// Paths are stored absolute, with forward slashes. Lookups use a key that is
// case-folded on Windows, where file names are not case-sensitive.
class LibraryDatabase {
public:
    LibraryDatabase();
    ~LibraryDatabase();
    LibraryDatabase(const LibraryDatabase&) = delete;
    LibraryDatabase& operator=(const LibraryDatabase&) = delete;

    // Opens or creates the database and brings its tables up to date. Before
    // a migration, and once a day, a copy is kept in "library-backups" next to
    // it (the last 5).
    bool open(const QString& path, QString* error);
    QString path() const { return m_path; }

    static QString normalizePath(const QString& path);
    static QString pathKey(const QString& path);

    // Library folders.
    QStringList folders() const;
    bool addFolder(const QString& folder, QString* error);
    // Removes the folder and its songs (unless they are also inside another
    // library folder). Returns the number of songs removed, or -1.
    int removeFolder(const QString& folder, QString* error);

    // What the library knows about each file, for scanning.
    struct FileState {
        quint64 id = 0;
        QString path;
        qint64 size = 0;
        qint64 modifiedMs = 0;
        bool missing = false;
        bool volumeTagsChecked = false;
    };
    QHash<QString, FileState> fileStates() const;  // by pathKey

    // Song rows. Return false (or 0) on a database error, see lastError().
    quint64 insertTrack(const QString& path, qint64 size, qint64 modifiedMs, const AudioTags& tags,
                        qint64 addedMs = 0);
    bool setVolumeGain(quint64 id, std::optional<double> gainDb);
    bool updateFromFile(quint64 id, qint64 size, qint64 modifiedMs, const AudioTags& tags);
    bool updateFileState(quint64 id, qint64 size, qint64 modifiedMs);
    bool moveTrackFile(quint64 id, const QString& path, qint64 size, qint64 modifiedMs);
    bool setMissing(quint64 id, bool missing);
    bool removeTracks(const QList<quint64>& ids, bool exclude = false);
    bool excludedPaths(QSet<QString>& paths) const;
    bool unexcludePath(const QString& path);
    bool removeExtraCopies(const QList<DuplicateRemoval>& groups,
                           const std::function<bool(const QString&)>& trash,
                           const std::function<bool()>& next,
                           int& removed, QStringList& failures, QStringList& trashed);
    bool editTrack(quint64 id, const QHash<TrackField, QVariant>& fields);
    bool advanceSyncSources(quint64 id, qint64 oldSize, qint64 oldModifiedMs,
                            qint64 size, qint64 modifiedMs, bool artworkChanged);
    bool setHasArtwork(quint64 id, bool hasArtwork);
    QString trackPath(quint64 id) const;

    struct SoundLookup {
        QByteArray fingerprint;
        QByteArray response;
        QByteArray suggestion;
    };
    // A missing entry has an empty response. A cached no-match has a response and an empty JSON object.
    SoundLookup soundLookup(const QString& path, qint64 size, qint64 modifiedMs) const;
    SoundLookup soundLookup(const QByteArray& fingerprint) const;
    bool saveSoundLookup(const SoundLookup& lookup);
    bool linkSoundLookup(const QString& path, qint64 size, qint64 modifiedMs, const QByteArray& fingerprint);

    // Playlists (normal playlists only in stage 1).
    quint64 createPlaylist(const QString& name, const std::optional<SmartRules>& rules = {});
    bool setPlaylistRules(quint64 id, const SmartRules& rules, const QString& name = {});
    bool isSmartPlaylist(quint64 id) const;
    bool renamePlaylist(quint64 id, const QString& name);
    bool deletePlaylist(quint64 id);
    bool addToPlaylist(quint64 id, const QList<quint64>& trackIds, const std::atomic<bool>* cancel = nullptr);
    bool removeFromPlaylist(quint64 id, const QList<quint64>& trackIds);
    bool removePlaylistEntries(quint64 id, const QSet<int>& trackPositions);
    bool playlistExists(quint64 id) const;
    // Called in the import transaction. The key identifies the source playlist.
    bool replaceImportedPlaylist(const QString& key, const QString& name, const QList<quint64>& trackIds,
                                 bool& created, const std::atomic<bool>* cancel = nullptr,
                                 const std::optional<SmartRules>& rules = {}, quint64* playlistId = nullptr);
    bool mergeImportedStats(quint64 id, int rating, int plays, int skips, qint64 playedMs,
                            qint64 addedMs, bool& changed, qint64 skippedMs = 0);

    bool transaction();
    bool commit();
    void rollback();

    // Builds the snapshot described in LibrarySession.h.
    IpodSnapshot snapshot() const;

    // Sync (stage 2), per iPod. deviceKey is DeviceInfo::backupKey.
    bool hasSynced(const QString& deviceKey) const;
    QList<SyncPlaylistLink> syncPlaylistLinks(const QString& deviceKey) const;
    // Called in a transaction after the playlist phase has completed.
    bool finishSync(const QString& deviceKey, const QList<SyncPlaylistLink>& playlistLinks);
    SyncSettings syncSettings(const QString& deviceKey) const;  // defaults if never set
    bool setSyncSettings(const QString& deviceKey, const QString& name, const SyncSettings& settings);
    struct StatsImport {
        qint64 plays = 0;
        qint64 skips = 0;
        int ratings = 0;
        bool libraryChanged = false;
        bool baselineChanged = false;
    };
    // Imports linked songs and advances their baselines in one transaction.
    bool importDeviceStats(const IpodSnapshot& ipod, StatsImport& result);

    QList<SyncLink> syncLinks(const QString& deviceKey, QString* error = nullptr) const;
    // Adds or replaces these links, and forgets the given iPod songs.
    bool setSyncLinks(const QString& deviceKey, const QList<SyncLink>& links,
                      const QList<quint64>& removeIpodTrackIds = {});

    QString lastError() const { return m_lastError; }

    static QString fileTypeFor(const QString& path, const AudioTags& tags);

private:
    bool exec(const QString& sql);
    bool migrate(int fromVersion);
    qint64 deviceId(const QString& deviceKey, bool create);
    bool backupIfDue(bool force);

    QString m_connection;
    QString m_path;
    mutable QString m_lastError;
};

}  // namespace mampod
