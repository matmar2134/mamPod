#include "library/LibrarySession.h"

#include "library/LibraryDatabase.h"
#include "media/TagReader.h"
#include "media/TagWriter.h"
#include "media/Transcoder.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <functional>

namespace mampod {
namespace {

// Files read in parallel per batch; each batch is saved in one transaction.
constexpr int kBatchSize = 64;
// How often a long scan shows the songs read so far.
constexpr qint64 kUpdateIntervalMs = 3000;

QString plural(qsizetype n, const char* one, const char* many) {
    return QStringLiteral("%1 %2").arg(n).arg(QString::fromLatin1(n == 1 ? one : many));
}

struct FileToRead {
    quint64 id = 0;  // 0 = new song
    QString path;
    qint64 size = 0;
    qint64 modifiedMs = 0;
};

struct ReadResult {
    bool ok = false;
    AudioTags tags;
    QString error;
};

ReadResult readFile(const FileToRead& file) {
    ReadResult r;
    r.ok = TagReader::read(QDir::toNativeSeparators(file.path), &r.tags, &r.error);
    r.tags.artwork.clear();  // only whether there is artwork is stored
    return r;
}

// Reads the files' tags in parallel, in batches, and saves each batch. Stops
// early (keeping what was saved) when cancel is set. Returns false on a
// database error.
bool readAndSave(LibraryDatabase* db, const QVector<FileToRead>& files, const std::atomic<bool>& cancel,
                 const std::function<void(int done)>& progress, QList<quint64>* inserted, int* updated,
                 QStringList* warnings) {
    for (qsizetype start = 0; start < files.size(); start += kBatchSize) {
        if (cancel) break;
        const QVector<FileToRead> batch = files.mid(start, kBatchSize);
        const QList<ReadResult> results = QtConcurrent::blockingMapped<QList<ReadResult>>(batch, readFile);
        if (!db->transaction()) return false;
        for (qsizetype i = 0; i < batch.size(); ++i) {
            const FileToRead& f = batch[i];
            const ReadResult& r = results[i];
            if (!r.ok) {
                *warnings << QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(f.path), r.error);
                continue;
            }
            if (f.id == 0) {
                AudioTags tags = r.tags;
                const quint64 id = db->insertTrack(f.path, f.size, f.modifiedMs, tags);
                if (id == 0) {
                    db->rollback();
                    return false;
                }
                if (inserted) inserted->append(id);
            } else {
                if (!db->updateFromFile(f.id, f.size, f.modifiedMs, r.tags)) {
                    db->rollback();
                    return false;
                }
                if (updated) ++*updated;
            }
        }
        if (!db->commit()) return false;
        progress(static_cast<int>(std::min(start + kBatchSize, files.size())));
    }
    return true;
}

// Audio files worth having in the library. Skips the "._" resource-fork files
// and __MACOSX folders that macOS leaves in zip files: they have audio
// extensions but aren't songs.
bool isLibraryFile(const QFileInfo& info) {
    if (info.fileName().startsWith(QLatin1String("._"))) return false;
    if (QDir::fromNativeSeparators(info.filePath()).contains(QLatin1String("/__MACOSX/"), Qt::CaseInsensitive))
        return false;
    return Transcoder::isSupportedInput(info.filePath());
}

FileToRead toRead(quint64 id, const QFileInfo& info) {
    return {id, LibraryDatabase::normalizePath(info.filePath()), info.size(),
            info.lastModified().toMSecsSinceEpoch()};
}

// Library songs keep the artwork flag in sync with the file, so the artwork
// panel knows whether to ask for it.
bool hasEmbeddedArtwork(const QString& path) {
    AudioTags tags;
    return TagReader::read(path, &tags) && !tags.artwork.isEmpty();
}

}  // namespace

LibrarySession::LibrarySession(QObject* parent) : QObject(parent) {}

LibrarySession::~LibrarySession() {
    close();
}

QString LibrarySession::defaultPath() {
    QString dir = qEnvironmentVariable("MAMPOD_DATA_DIR");
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/mamPod");
    return QDir(dir).filePath(QStringLiteral("library.sqlite"));
}

void LibrarySession::open(const QString& path) {
    close();
    auto db = std::make_unique<LibraryDatabase>();
    QString error;
    if (!db->open(path.isEmpty() ? defaultPath() : path, &error)) {
        Q_EMIT openFailed(tr("The library could not be opened: %1").arg(error));
        return;
    }
    m_db = std::move(db);
    publish();
    Q_EMIT opened(m_snapshot, m_db->folders());
}

void LibrarySession::close() {
    m_db.reset();
    m_snapshot.reset();
}

void LibrarySession::publish() {
    m_snapshot = std::make_shared<const IpodSnapshot>(m_db->snapshot());
}

void LibrarySession::addFolder(const QString& folder) {
    LibraryScanResult result;
    if (!m_db) {
        result.message = tr("The library is not open.");
        Q_EMIT scanFinished(result, m_snapshot, {});
        return;
    }
    if (!QFileInfo(folder).isDir()) {
        result.message = tr("%1 is not a folder.").arg(QDir::toNativeSeparators(folder));
        Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
        return;
    }
    QString error;
    if (!m_db->addFolder(folder, &error)) {
        result.message = tr("The folder could not be added: %1").arg(error);
        Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
        return;
    }
    rescan();
}

void LibrarySession::removeFolder(const QString& folder) {
    LibraryScanResult result;
    if (!m_db) {
        result.message = tr("The library is not open.");
        Q_EMIT scanFinished(result, m_snapshot, {});
        return;
    }
    QString error;
    const int removed = m_db->removeFolder(folder, &error);
    if (removed < 0) {
        result.message = tr("The folder could not be removed: %1").arg(error);
    } else {
        result.ok = true;
        result.message = tr("%1 removed from the library").arg(plural(removed, "song", "songs"));
        publish();
    }
    Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
}

void LibrarySession::rescan() {
    m_cancel = false;
    LibraryScanResult result;
    if (!m_db) {
        result.message = tr("The library is not open.");
        Q_EMIT scanFinished(result, m_snapshot, {});
        return;
    }

    // 1. Every supported file in the library folders.
    Q_EMIT progress(tr("Looking for music…"), 0, 0);
    QHash<QString, QFileInfo> onDisk;
    for (const QString& folder : m_db->folders()) {
        QDirIterator it(folder, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext() && !m_cancel) {
            it.next();
            const QFileInfo info = it.fileInfo();
            if (!isLibraryFile(info)) continue;
            onDisk.insert(LibraryDatabase::pathKey(info.filePath()), info);
            if (onDisk.size() % 500 == 0)
                Q_EMIT progress(tr("Looking for music… %1 found").arg(onDisk.size()), 0, 0);
        }
    }
    if (m_cancel) {
        result.ok = true;
        result.message = tr("Scan stopped");
        Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
        return;
    }

    // 2. Compare with what the library knows.
    QVector<FileToRead> files;
    const auto states = m_db->fileStates();
    bool ok = m_db->transaction();
    for (auto it = states.begin(); ok && it != states.end(); ++it) {
        const QFileInfo info = onDisk.contains(it.key()) ? onDisk.take(it.key()) : QFileInfo(it->path);
        if (!info.isFile()) {
            if (!it->missing) {
                ok = m_db->setMissing(it->id, true);
                ++result.missing;
            }
            continue;
        }
        if (it->missing) ++result.found;
        if (info.size() != it->size || info.lastModified().toMSecsSinceEpoch() != it->modifiedMs)
            files << toRead(it->id, info);
        else if (it->missing)
            ok = m_db->setMissing(it->id, false);
    }
    if (ok) ok = m_db->commit();
    else m_db->rollback();
    QVector<FileToRead> newFiles;
    for (const QFileInfo& info : std::as_const(onDisk)) newFiles << toRead(0, info);
    std::sort(newFiles.begin(), newFiles.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    files += newFiles;

    // 3. Read the new and changed files.
    QList<quint64> inserted;
    const int total = static_cast<int>(files.size());
    QElapsedTimer sinceUpdate;
    sinceUpdate.start();
    if (ok && total > 0) {
        Q_EMIT progress(tr("Reading %1…").arg(plural(total, "song", "songs")), 0, total);
        ok = readAndSave(
            m_db.get(), files, m_cancel,
            [&](int done) {
                Q_EMIT progress(tr("Reading songs… %1 of %2").arg(done).arg(total), done, total);
                if (sinceUpdate.elapsed() >= kUpdateIntervalMs && done < total) {
                    publish();
                    Q_EMIT updated(m_snapshot);
                    sinceUpdate.restart();
                }
            },
            &inserted, &result.updated, &result.warnings);
    }
    result.added = static_cast<int>(inserted.size());

    publish();
    if (!ok) {
        result.message = tr("The library could not be saved: %1").arg(m_db->lastError());
        Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
        return;
    }
    result.ok = true;
    QStringList summary;
    if (result.added) summary << tr("%1 added").arg(plural(result.added, "song", "songs"));
    if (result.updated) summary << tr("%1 updated").arg(plural(result.updated, "song", "songs"));
    if (result.found) summary << tr("%1 found again").arg(plural(result.found, "missing song", "missing songs"));
    if (result.missing) summary << tr("%1 missing").arg(plural(result.missing, "song is", "songs are"));
    if (!result.warnings.isEmpty())
        summary << tr("%1 could not be read").arg(plural(result.warnings.size(), "file", "files"));
    if (m_cancel) summary << tr("stopped before finishing");
    result.message = summary.isEmpty() ? tr("The library is up to date") : summary.join(QStringLiteral(", "));
    Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
}

void LibrarySession::requestArtwork(quint64 trackId, int size) {
    QImage image;
    if (m_db) {
        const QString path = m_db->trackPath(trackId);
        AudioTags tags;
        if (!path.isEmpty() && TagReader::read(QDir::toNativeSeparators(path), &tags) && !tags.artwork.isEmpty()) {
            image.loadFromData(tags.artwork);
            if (!image.isNull() && size > 0)
                image = image.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }
    Q_EMIT artworkReady(trackId, image);
}

void LibrarySession::setSyncSettings(const QString& deviceKey, const QString& name, const SyncSettings& settings) {
    if (!m_db || !m_db->setSyncSettings(deviceKey, name, settings))
        Q_EMIT syncLinksFailed(m_db ? m_db->lastError() : tr("The library is not open."));
}

void LibrarySession::readSyncSettings(const QString& deviceKey) {
    Q_EMIT syncSettingsRead(deviceKey, m_db ? m_db->syncSettings(deviceKey) : SyncSettings{});
}

bool LibrarySession::importDeviceStats(const SnapshotPtr& ipod) {
    if (!m_db || !ipod) return false;
    LibraryDatabase::StatsImport imported;
    if (!m_db->importDeviceStats(*ipod, imported)) {
        Q_EMIT deviceStatsMessage(tr("Could not import play counts and ratings from %1. %2")
                                      .arg(ipod->device.name, m_db->lastError()));
        return false;
    }
    if (imported.libraryChanged) {
        publish();
        Q_EMIT updated(m_snapshot);
    }
    if (imported.libraryChanged || imported.baselineChanged)
        Q_EMIT deviceStatsMessage(tr("From %1: %2 plays, %3 skips, %4 ratings")
                                      .arg(ipod->device.name).arg(imported.plays).arg(imported.skips)
                                      .arg(imported.ratings));
    return true;
}

void LibrarySession::planSync(const SnapshotPtr& ipod, const AddOptions& options, bool onConnect) {
    if (!m_db || !m_snapshot || !ipod) return;
    const QString key = ipod->device.backupKey;
    const SyncSettings settings = m_db->syncSettings(key);
    if (!importDeviceStats(ipod) || (onConnect && !settings.syncOnConnect)) {
        Q_EMIT syncPlanned(settings, {}, {}, {});
        return;
    }
    const SyncPlan plan = buildSyncPlan(*m_snapshot, *ipod, settings, m_db->syncLinks(key), options,
                                        m_db->syncPlaylistLinks(key), !m_db->hasSynced(key));
    Q_EMIT syncPlanned(settings, plan, makeSyncJob(plan, *m_snapshot, key, options), plan.adopt);
}

void LibrarySession::finishSync(const QString& deviceKey, const QList<SyncPlaylistLink>& playlistLinks) {
    if (!m_db) return;
    if (m_db->transaction() && m_db->finishSync(deviceKey, playlistLinks) && m_db->commit()) return;
    m_db->rollback();
    Q_EMIT syncLinksFailed(m_db->lastError());
}

void LibrarySession::recordSyncLinks(const QString& deviceKey, const QList<SyncLink>& linked,
                                     const QList<quint64>& forgotten) {
    if (!m_db) return;
    if (m_db->transaction() && m_db->setSyncLinks(deviceKey, linked, forgotten) && m_db->commit()) return;
    m_db->rollback();
    Q_EMIT syncLinksFailed(m_db->lastError());
}

void LibrarySession::applyChanges(const ChangeSet& changes, const QString& description) {
    Q_UNUSED(description)
    m_cancel = false;
    ChangeResult result;
    if (!m_db) {
        result.message = tr("The library is not open.");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    auto fail = [&] {
        result.ok = false;
        result.message = tr("The library could not be saved: %1").arg(m_db->lastError());
        publish();
        Q_EMIT changesApplied(result, m_snapshot);
    };

    // 1. Remove songs from the library (never the files).
    if (!changes.deleteTracks.isEmpty()) {
        if (!m_db->transaction()) return fail();
        if (!m_db->removeTracks(changes.deleteTracks)) {
            m_db->rollback();
            return fail();
        }
        if (!m_db->commit()) return fail();
    }

    // 2. Edits: into the files first, then the library.
    int edited = 0;
    int totalEdits = 0;
    for (const TrackEdit& edit : changes.edits) totalEdits += static_cast<int>(edit.trackIds.size());
    for (const TrackEdit& edit : changes.edits) {
        QHash<TrackField, QVariant> fileFields = edit.fields;
        fileFields.remove(TrackField::Rating);
        const bool touchesFile = !fileFields.isEmpty() || !edit.artworkFile.isEmpty() || edit.removeArtwork;
        for (quint64 id : edit.trackIds) {
            if (m_cancel) break;
            const QString path = QDir::toNativeSeparators(m_db->trackPath(id));
            if (path.isEmpty()) continue;
            Q_EMIT progress(tr("Saving %1").arg(QFileInfo(path).fileName()), edited, totalEdits);
            QHash<TrackField, QVariant> dbFields = edit.fields;
            if (touchesFile) {
                QString error;
                if (!QFileInfo::exists(path)) {
                    result.warnings << tr("%1: the file is missing, so its tags were not changed").arg(path);
                    dbFields = {};
                    if (edit.fields.contains(TrackField::Rating))
                        dbFields.insert(TrackField::Rating, edit.fields.value(TrackField::Rating));
                } else if (!TagWriter::write(path, fileFields, edit.artworkFile, edit.removeArtwork, &error)) {
                    result.warnings << QStringLiteral("%1: %2").arg(path, error);
                    dbFields = {};
                    if (edit.fields.contains(TrackField::Rating))
                        dbFields.insert(TrackField::Rating, edit.fields.value(TrackField::Rating));
                } else {
                    // The file changed on purpose: remember its new size and
                    // date so the next scan doesn't read it again.
                    const QFileInfo info(path);
                    if (!m_db->updateFileState(id, info.size(), info.lastModified().toMSecsSinceEpoch()))
                        return fail();
                    if ((!edit.artworkFile.isEmpty() || edit.removeArtwork) &&
                        !m_db->setHasArtwork(id, hasEmbeddedArtwork(path)))
                        return fail();
                }
            }
            if (dbFields.isEmpty()) continue;
            if (!m_db->editTrack(id, dbFields)) return fail();
            ++edited;
        }
    }

    // 3. Add files to the library.
    QList<quint64> added;
    QList<quint64> addToPlaylist;  // added songs, plus ones already in the library
    if (!changes.addFiles.isEmpty()) {
        QStringList paths;
        for (const QString& path : changes.addFiles) {
            const QFileInfo info(path);
            if (info.isDir()) {
                QStringList found;
                QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    const QString f = it.next();
                    if (isLibraryFile(QFileInfo(f))) found << f;
                }
                std::sort(found.begin(), found.end());
                paths << found;
            } else if (info.isFile()) {
                paths << path;
            }
        }
        const auto states = m_db->fileStates();
        QVector<FileToRead> files;
        QSet<QString> seen;
        for (const QString& path : std::as_const(paths)) {
            const QString key = LibraryDatabase::pathKey(path);
            if (seen.contains(key)) continue;
            seen.insert(key);
            if (states.contains(key)) continue;
            if (!Transcoder::isSupportedInput(path)) {
                result.warnings << tr("%1: not a supported audio file").arg(QDir::toNativeSeparators(path));
                continue;
            }
            files << toRead(0, QFileInfo(path));
        }
        const int total = static_cast<int>(files.size());
        if (!readAndSave(
                m_db.get(), files, m_cancel,
                [&](int done) { Q_EMIT progress(tr("Adding songs… %1 of %2").arg(done).arg(total), done, total); },
                &added, nullptr, &result.warnings))
            return fail();
        // Songs already in the library go into the playlist too, in the order given.
        if (changes.addToPlaylist != 0) {
            const auto now = m_db->fileStates();
            for (const QString& path : std::as_const(paths)) {
                const auto it = now.constFind(LibraryDatabase::pathKey(path));
                if (it != now.constEnd() && !addToPlaylist.contains(it->id)) addToPlaylist << it->id;
            }
        }
    }

    // 4. Playlists.
    QList<PlaylistChange> playlistChanges = changes.playlists;
    if (changes.addToPlaylist != 0 && !addToPlaylist.isEmpty()) {
        PlaylistChange add;
        add.kind = PlaylistChange::Kind::AddTracks;
        add.playlistId = changes.addToPlaylist;
        add.trackIds = addToPlaylist;
        playlistChanges.append(add);
    }
    if (!playlistChanges.isEmpty()) {
        if (!m_db->transaction()) return fail();
        bool ok = true;
        for (const PlaylistChange& change : std::as_const(playlistChanges)) {
            switch (change.kind) {
            case PlaylistChange::Kind::Create: {
                const quint64 id = m_db->createPlaylist(change.name);
                ok = id != 0 && m_db->addToPlaylist(id, change.trackIds);
                break;
            }
            case PlaylistChange::Kind::Rename: ok = m_db->renamePlaylist(change.playlistId, change.name); break;
            case PlaylistChange::Kind::Delete: ok = m_db->deletePlaylist(change.playlistId); break;
            case PlaylistChange::Kind::AddTracks:
                if (m_db->playlistExists(change.playlistId))
                    ok = m_db->addToPlaylist(change.playlistId, change.trackIds);
                break;
            case PlaylistChange::Kind::RemoveTracks:
                ok = m_db->removeFromPlaylist(change.playlistId, change.trackIds);
                break;
            }
            if (!ok) break;
        }
        if (!ok) {
            m_db->rollback();
            return fail();
        }
        if (!m_db->commit()) return fail();
    }

    publish();
    QStringList summary;
    const qsizetype removed = changes.deleteTracks.size();
    if (removed) summary << tr("%1 removed from the library").arg(plural(removed, "song", "songs"));
    if (edited) summary << tr("%1 updated").arg(plural(edited, "song", "songs"));
    if (!changes.addFiles.isEmpty()) summary << tr("%1 added to the library").arg(plural(added.size(), "song", "songs"));
    if (!playlistChanges.isEmpty() && summary.isEmpty()) summary << tr("Playlists updated");
    if (m_cancel) summary << tr("cancelled before finishing");
    result.ok = true;
    result.message = summary.isEmpty() ? tr("No changes were needed") : summary.join(QStringLiteral(", "));
    Q_EMIT changesApplied(result, m_snapshot);
}

}  // namespace mampod
