#include "library/LibrarySession.h"
#include "library/Plural.h"

#include "library/AcoustIdLookup.h"
#include "library/LibraryDatabase.h"
#include "library/LibraryImport.h"
#include "media/CpuInfo.h"
#include "media/TagReader.h"
#include "media/TagWriter.h"
#include "media/Transcoder.h"

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QQueue>
#include <QSemaphore>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cstdlib>
#include <functional>

namespace mampod {
namespace {

// Files read in parallel per batch; each batch is saved in one transaction.
constexpr int kBatchSize = 64;
// How often a long scan shows the songs read so far.
constexpr qint64 kUpdateIntervalMs = 3000;

struct FileToRead {
    quint64 id = 0;  // 0 = new song
    QString path;
    qint64 size = 0;
    qint64 modifiedMs = 0;
    bool volumeTagsOnly = false;
};

struct ReadResult {
    bool ok = false;
    AudioTags tags;
    QString error;
};

ReadResult readFile(const FileToRead& file) {
    ReadResult r;
    r.ok = TagReader::read(QDir::toNativeSeparators(file.path), &r.tags, &r.error);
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
        const auto results = QtConcurrent::blockingMapped<QList<ReadResult>>(batch, [](const FileToRead& file) {
            auto result = readFile(file);
            // Don't hold every batch's images in memory; one byte still tells
            // the database the song has artwork.
            if (!result.tags.artwork.isEmpty()) result.tags.artwork = QByteArray(1, 'x');
            return result;
        });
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
                // Fill in gain tags for pre-v8 rows without changing the file baseline.
                const bool saved = f.volumeTagsOnly ? db->setVolumeGain(f.id, r.tags.volumeGainDb)
                                                   : db->updateFromFile(f.id, f.size, f.modifiedMs, r.tags);
                if (!saved) {
                    db->rollback();
                    return false;
                }
                if (updated && !f.volumeTagsOnly) ++*updated;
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

class ImportSongs {
public:
    ImportSongs(LibraryDatabase& db, const IpodSnapshot& snapshot, bool matchFallbacks, LibraryImportResult& result)
        : m_db(db), m_matchFallbacks(matchFallbacks), m_result(result) {
        for (const Track& track : snapshot.tracks) {
            index(track.id, track.localPath, track.artist, track.title);
            if (track.missing) m_missing.insert(track.id);
            if (!track.missing && !track.title.trimmed().isEmpty())
                m_details[detailsKey(track.artist, track.title, track.album)].append({track.id, track.lengthMs});
        }
    }

    // The one library song with this artist, title and album (and about the
    // same length), for an iTunes song whose file was moved or converted.
    quint64 byDetails(const QString& artist, const QString& title, const QString& album, qint64 lengthMs) const {
        if (title.trimmed().isEmpty()) return 0;
        quint64 found = 0;
        for (const auto& [id, length] : m_details.value(detailsKey(artist, title, album))) {
            if (lengthMs > 0 && length > 0 && std::abs(length - lengthMs) > 3000) continue;
            if (found) return 0;  // ambiguous
            found = id;
        }
        return found;
    }

    quint64 byPath(const QString& path) const {
        return m_paths.value(LibraryDatabase::pathKey(path));
    }

    quint64 byFileName(const QFileInfo& file) const {
        return m_names.value(fileNameKey(file.fileName()));
    }

    quint64 byPlaylistPathVariant(const QStringList& paths) const {
        QStringList variants;
        for (const QString& path : paths) variants << playlistPathVariants(path);
        for (const QString& variant : variants) {
            if (const quint64 id = byPath(variant)) return id;
        }
        for (const QString& variant : variants) {
            if (const quint64 id = byFileName(QFileInfo(variant))) return id;
        }
        return 0;
    }

    quint64 byDisplayTitle(const QString& title) const {
        return m_titles.value(title.simplified().toCaseFolded());
    }

    bool markPresent(quint64 id) {
        return !m_missing.remove(id) || m_db.setMissing(id, false);
    }

    bool add(const QFileInfo& info, quint64& id, qint64 addedMs = 0) {
        if (!isLibraryFile(info)) {
            m_result.skipped << LibrarySession::tr("Unsupported audio file: %1")
                .arg(QDir::toNativeSeparators(info.filePath()));
            return true;
        }
        if (!m_db.unexcludePath(info.filePath())) return false;
        const auto file = toRead(0, info);
        const auto read = readFile(file);
        if (!read.ok) {
            m_result.skipped << QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(file.path), read.error);
            return true;
        }
        id = m_db.insertTrack(file.path, file.size, file.modifiedMs, read.tags, addedMs);
        if (!id) return false;
        index(id, file.path, read.tags.artist, read.tags.title);
        ++m_result.songsAdded;
        return true;
    }

private:
    static QString detailsKey(const QString& artist, const QString& title, const QString& album) {
        return QStringList{artist, title, album}.join(QChar(0x1f)).simplified().toCaseFolded();
    }

    static QString fileNameKey(const QString& name) {
#ifdef Q_OS_WIN
        return name.toCaseFolded();
#else
        return name;
#endif
    }

    static void indexUnique(QHash<QString, quint64>& index, const QString& key, quint64 id) {
        auto it = index.find(key);
        if (it == index.end()) index.insert(key, id);
        else *it = 0;  // Ambiguous, even if one of the songs is missing.
    }

    void index(quint64 id, const QString& path, const QString& artist, const QString& title) {
        m_paths.insert(LibraryDatabase::pathKey(path), id);
        if (!m_matchFallbacks) return;
        indexUnique(m_names, fileNameKey(QFileInfo(path).fileName()), id);
        if (!artist.trimmed().isEmpty() && !title.trimmed().isEmpty())
            indexUnique(m_titles, (artist.trimmed() + QStringLiteral(" - ") + title.trimmed()).simplified().toCaseFolded(),
                        id);
    }

    LibraryDatabase& m_db;
    bool m_matchFallbacks;
    LibraryImportResult& m_result;
    QHash<QString, quint64> m_paths;
    QHash<QString, quint64> m_names;
    QHash<QString, quint64> m_titles;
    QHash<QString, QList<QPair<quint64, qint64>>> m_details;
    QSet<quint64> m_missing;
};

// Library songs keep the artwork flag in sync with the file, so the artwork
// panel knows whether to ask for it.
bool hasEmbeddedArtwork(const QString& path) {
    AudioTags tags;
    return TagReader::read(path, &tags) && !tags.artwork.isEmpty();
}

}  // namespace

LibrarySession::LibrarySession(QObject* parent) : LibrarySession(Transcoder::analyzeVolume, parent) {}

LibrarySession::LibrarySession(VolumeAnalyzer analyzer, QObject* parent)
    : QObject(parent), m_analyzeVolume(std::move(analyzer)) {}

LibrarySession::~LibrarySession() {
    close();
}

QString LibrarySession::defaultPath() {
    QString dir = qEnvironmentVariable("MAMPOD_DATA_DIR");
    if (dir.isEmpty())
        dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/mamPod");
    return QDir(dir).filePath(QStringLiteral("library.sqlite"));
}

void LibrarySession::identifySongs(const QList<Track>& tracks, const QString& userKey,
                                   const std::shared_ptr<std::atomic<bool>>& cancel, int processingThreads) {
    const auto key = AcoustIdLookup::configuredClientKey();
    if (!m_db || key.isEmpty()) {
        Q_EMIT soundIdentificationFinished(false);
        return;
    }
    const AcoustIdLookup lookup(key, userKey);
    const auto outcome = lookup.lookUp(*m_db, tracks, *cancel, [this](int index, const SoundSuggestion& suggestion) {
        Q_EMIT soundSuggestionFound(index, suggestion);
    }, processingThreads);
    Q_EMIT soundIdentificationFinished(outcome == AcoustIdLookup::Outcome::UserKeyNeeded);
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

void LibrarySession::importITunesLibrary(const QString& path) {
    importFiles({path}, true);
}

void LibrarySession::importPlaylists(const QStringList& paths) {
    importFiles(paths, false);
}

void LibrarySession::importFiles(const QStringList& paths, bool itunes) {
    m_cancel = false;
    LibraryImportResult result;
    if (!m_db) {
        result.message = tr("The library is not open.");
        Q_EMIT importFinished(result, m_snapshot);
        return;
    }
    if (!m_db->transaction()) {
        result.message = tr("Could not start the import: %1").arg(m_db->lastError());
        Q_EMIT importFinished(result, m_snapshot);
        return;
    }

    Q_EMIT progress(tr("Preparing library import…"), 0, 0);
    ImportSongs songs(*m_db, *m_snapshot, !itunes, result);
    bool ok = true;
    QString error;
    auto savePlaylist = [&](const QString& key, const QString& name, const QList<quint64>& ids,
                            const std::optional<SmartRules>& rules = {}, quint64* id = nullptr) {
        bool created = false;
        if (!m_db->replaceImportedPlaylist(key, name, ids, created, &m_cancel, rules, id)) return false;
        if (rules) ++result.smartPlaylistsImported;
        if (created) ++result.playlistsCreated;
        else ++result.playlistsUpdated;
        return true;
    };
    if (itunes) {
        QHash<qint64, quint64> trackIds;
        QList<ITunesPlaylist> playlists;
        QString libraryId;
        const auto readTrack = [&](const ITunesTrack& track) {
            const QString path = localFileUrl(track.location);
            if (track.nonMusic || path.isEmpty()) {
                result.skipped << tr("Non-music or non-file track: %1")
                    .arg(track.name.isEmpty() ? track.location : track.name);
                return true;
            }
            const QFileInfo file(path);
            quint64 id = 0;
            bool existing = false;
            if (!file.isFile()) {
                // Moved or converted since (an M4A that's a FLAC now): the
                // same song in the library still gets its plays and rating.
                id = songs.byDetails(track.artist, track.name, track.album, track.lengthMs);
                if (!id) {
                    result.missing << QDir::toNativeSeparators(path);
                    return true;
                }
                ++result.matchedByDetails;
                existing = true;
            } else {
                id = songs.byPath(path);
                existing = id != 0;
                if (existing && !songs.markPresent(id)) return false;
                if (!existing && !songs.add(file, id, track.addedMs)) return false;
            }
            if (!id) return true;
            if (track.id) trackIds.insert(track.id, id);
            bool changed = false;
            const int stars = (track.rating + 10) / 20;
            if (!m_db->mergeImportedStats(id, stars, track.plays, track.skips, track.playedMs, track.addedMs, changed, track.skippedMs))
                return false;
            if (existing && changed) ++result.statsUpdated;
            return true;
        };
        Q_EMIT progress(tr("Reading iTunes library…"), 0, 0);
        ok = readITunesLibrary(paths.front(), m_cancel, readTrack,
                              [&](ITunesPlaylist&& playlist) {
                                  if (playlist.skipReason.isEmpty()) playlists.append(std::move(playlist));
                                  else result.skipped << playlist.skipReason;
                              },
                              [&](int done, int total) { Q_EMIT progress(tr("Reading iTunes library…"), done, total); },
                              libraryId, error);
        const QString source = libraryId.isEmpty()
            ? QStringLiteral("file/") + QString::fromLatin1(QUrl::toPercentEncoding(LibraryDatabase::pathKey(paths.front())))
            : QStringLiteral("id/") + QString::fromLatin1(QUrl::toPercentEncoding(libraryId));
        // Resolve persistent IDs within this export. An unsupported playlist
        // cannot supply membership to other imported smart playlists.
        QSet<quint64> availablePlaylists;
        for (const auto& playlist : std::as_const(playlists))
            if (const auto id = playlist.persistentId.toULongLong(nullptr, 16)) availablePlaylists.insert(id);
        bool pruned;
        do {
            pruned = false;
            for (auto& playlist : playlists) {
                if (!playlist.rules || !playlist.skipReason.isEmpty()) continue;
                for (qsizetype i = 0; i < playlist.rules->rules.size(); ++i) {
                    const auto& rule = playlist.rules->rules[i];
                    if (rule.field != SmartField::Playlist || availablePlaylists.contains(quint64(rule.value)))
                        continue;
                    playlist.skipReason = tr("Smart playlist %1: rule %2 not supported (referenced playlist unavailable)")
                                              .arg(playlist.name).arg(i + 1);
                    result.skipped << playlist.skipReason;
                    availablePlaylists.remove(playlist.persistentId.toULongLong(nullptr, 16));
                    pruned = true;
                    break;
                }
            }
        } while (pruned);
        QHash<quint64, quint64> importedIds;
        QList<QPair<quint64, SmartRules>> smartPlaylists;
        QHash<QString, int> sameNames;
        Q_EMIT progress(tr("Importing iTunes playlists…"), 0, static_cast<int>(playlists.size()));
        for (qsizetype i = 0; ok && !m_cancel && i < playlists.size(); ++i) {
            const auto& playlist = playlists[i];
            QString key = QStringLiteral("itunes/") + source;
            if (playlist.persistentId.isEmpty()) {
                const int index = ++sameNames[playlist.name];
                key += QStringLiteral("/name/%1/%2").arg(QString::fromLatin1(QUrl::toPercentEncoding(playlist.name)))
                                                       .arg(index);
            } else {
                key += QStringLiteral("/id/") + playlist.persistentId;
            }
            if (!playlist.skipReason.isEmpty()) continue;
            QList<quint64> ids;
            for (qint64 track : playlist.tracks) {
                if (m_cancel) break;
                if (const auto id = trackIds.value(track)) ids << id;
            }
            if (!m_cancel) {
                quint64 id = 0;
                ok = savePlaylist(key, playlist.name, ids, playlist.rules, &id);
                if (ok) {
                    if (const auto persistentId = playlist.persistentId.toULongLong(nullptr, 16))
                        importedIds.insert(persistentId, id);
                    if (playlist.rules) smartPlaylists.append({id, *playlist.rules});
                }
            }
            Q_EMIT progress(tr("Importing iTunes playlists…"), static_cast<int>(i + 1),
                            static_cast<int>(playlists.size()));
        }
        for (auto& [id, rules] : smartPlaylists) {
            if (!ok || m_cancel) break;
            bool mapped = false;
            for (auto& rule : rules.rules) {
                if (rule.field != SmartField::Playlist) continue;
                rule.value = importedIds.value(quint64(rule.value));
                mapped = true;
            }
            if (mapped) ok = m_db->setPlaylistRules(id, rules);
        }
    } else {
        const QStringList libraryFolders = m_db->folders();
        for (const QString& path : paths) {
            if (m_cancel || !ok) break;
            const QFileInfo playlist(path);
            const QString message = tr("Importing %1…").arg(playlist.fileName());
            Q_EMIT progress(message, 0, 0);
            QList<PlaylistEntry> entries;
            if (!readPlaylist(path, m_cancel, entries, error)) {
                if (!m_cancel) error = tr("%1: %2").arg(playlist.fileName(), error);
                ok = false;
                break;
            }
            const int total = static_cast<int>(entries.size());
            QList<quint64> ids;
            const QString directory = playlist.absolutePath();
            for (int i = 0; i < total && !m_cancel; ++i) {
                const auto& entry = entries[i];
                const QStringList candidates = resolvePlaylistEntry(entry.location, directory, libraryFolders);
                quint64 id = 0;
                for (const QString& candidate : candidates) {
                    id = songs.byPath(candidate);
                    if (id) break;
                    const QFileInfo file(candidate);
                    if (file.isFile() && !songs.add(file, id)) {
                        ok = false;
                        break;
                    }
                    if (id) break;
                }
                if (!ok) break;
                for (const QString& candidate : candidates) {
                    if (id) break;
                    id = songs.byFileName(QFileInfo(candidate));
                }
                if (!id) id = songs.byPlaylistPathVariant(candidates);
                if (!id) id = songs.byDisplayTitle(entry.title);
                if (id) ids << id;
                else result.unmatched << QStringLiteral("%1: %2").arg(playlist.fileName(), entry.location);
                if (i % kBatchSize == 0 || i + 1 == total) Q_EMIT progress(message, i + 1, total);
            }
            // A playlist whose songs can't be found at all (moved drive, old
            // file) would empty a playlist imported earlier: leave it alone.
            if (ok && !m_cancel && ids.isEmpty() && total > 0) continue;
            if (ok && !m_cancel)
                ok = savePlaylist(QStringLiteral("playlist/") + LibraryDatabase::pathKey(path), playlist.completeBaseName(),
                                  ids);
        }
    }

    if (ok && !m_cancel && m_db->commit()) {
        result.ok = true;
        result.message = tr("Import complete");
        publish();
    } else {
        if (error.isEmpty()) error = m_db->lastError();
        m_db->rollback();
        result.songsAdded = result.statsUpdated = result.playlistsCreated = result.playlistsUpdated = 0;
        result.smartPlaylistsImported = 0;
        result.ok = m_cancel;
        result.message = m_cancel ? tr("Import stopped. No changes were saved.") : tr("Import failed: %1").arg(error);
    }
    Q_EMIT importFinished(result, m_snapshot);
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

void LibrarySession::analyzeVolume(const QList<quint64>& trackIds, int processingThreads) {
    m_cancel = false;
    ChangeResult result;
    if (!m_snapshot || !m_db) {
        result.message = tr("The library is unavailable.");
        Q_EMIT volumeAnalyzed(result, m_snapshot);
        return;
    }

    const QSet<quint64> selected(trackIds.begin(), trackIds.end());
    QList<const Track*> tracks;
    for (const Track& track : m_snapshot->tracks) {
        if (!track.missing && !track.volumeGainDb && (selected.isEmpty() || selected.contains(track.id)))
            tracks.append(&track);
    }
    struct Measurement {
        const Track* track;
        std::optional<double> gain;
        QString error;
    };

    QMutex mutex;
    QQueue<Measurement> completed;
    QSemaphore ready;
    QThreadPool pool;
    const int threads = CpuInfo::effectiveProcessingThreads(processingThreads);
    pool.setMaxThreadCount(threads);
    const int total = static_cast<int>(tracks.size());
    int submitted = 0;
    auto submit = [&] {
        if (m_cancel || submitted == total) return;
        const Track* track = tracks.at(submitted++);
        pool.start([&, track] {
            Measurement measurement{track, {}, {}};
            if (!m_cancel) {
                AudioTags tags;
                // New library entries already had their gain tags checked.
                if (!track->volumeTagsChecked) TagReader::read(track->localPath, &tags);
                measurement.gain = tags.volumeGainDb;
                if (!measurement.gain && !m_cancel)
                    measurement.gain = m_analyzeVolume(track->localPath, m_cancel, &measurement.error);
            }
            {
                QMutexLocker lock(&mutex);
                completed.enqueue(std::move(measurement));
            }
            ready.release();
        });
    };

    int saved = 0;
    result.ok = true;
    const QString message = tr("Analyzing volume…");
    Q_EMIT progress(message, 0, total);
    // Queue one extra song so a worker can start it while the library saves a result.
    const auto lookAhead = qMin<qsizetype>(total, qsizetype(threads) + 1);
    for (qsizetype i = 0; i < lookAhead && !m_cancel; ++i) submit();
    for (int done = 0; done < submitted; ++done) {
        ready.acquire();
        const auto measurement = [&] {
            QMutexLocker lock(&mutex);
            return completed.dequeue();
        }();
        const Track& track = *measurement.track;
        if (measurement.gain) {
            if (!m_db->setVolumeGain(track.id, measurement.gain)) {
                result.ok = false;
                result.warnings << m_db->lastError();
                break;
            }
            ++saved;
        } else if (!measurement.error.isEmpty()) {
            result.warnings << tr("%1: %2").arg(track.title, measurement.error);
        }
        Q_EMIT progress(message, done + 1, total);
        submit();
    }
    pool.clear();
    pool.waitForDone();

    if (saved) publish();
    result.message = total == 0 ? tr("No songs need volume analysis.")
                                : tr("Measured the volume of %1.").arg(plural(saved, "song", "songs"));
    if (m_cancel) result.message += u' ' + tr("Analysis stopped.");
    Q_EMIT volumeAnalyzed(result, m_snapshot);
}

void LibrarySession::checkArtwork() {
    m_cancel = false;
    QVector<FileToRead> files;
    if (m_snapshot) {
        for (const Track& track : m_snapshot->tracks) {
            if (m_cancel) break;
            if (!track.artworkChecked && QFileInfo(track.localPath).isFile())
                files.append({track.id, track.localPath});
        }
    }

    const int total = static_cast<int>(files.size());
    int checked = 0;
    const QString message = tr("Checking library artwork");
    if (total > 0) Q_EMIT progress(message, 0, total);
    for (qsizetype start = 0; start < files.size() && !m_cancel; start += kBatchSize) {
        const auto batch = files.mid(start, kBatchSize);
        const auto results = QtConcurrent::blockingMapped<QList<std::optional<bool>>>(batch, [](const FileToRead& file) {
            const auto result = readFile(file);
            return result.ok ? std::optional<bool>(!result.tags.artwork.isEmpty()) : std::nullopt;
        });
        if (!m_db->transaction()) break;
        int saved = 0;
        bool ok = true;
        for (qsizetype i = 0; i < batch.size() && !m_cancel; ++i) {
            if (!results[i].has_value()) continue;
            if (!m_db->setHasArtwork(batch[i].id, *results[i])) {
                ok = false;
                break;
            }
            ++saved;
        }
        if (!ok || !m_db->commit()) {
            m_db->rollback();
            break;
        }
        checked += saved;
        if (!m_cancel) Q_EMIT progress(message, static_cast<int>(start + batch.size()), total);
    }
    if (checked > 0) publish();
    Q_EMIT artworkChecked(checked, m_snapshot);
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
    QSet<QString> excluded;
    if (!m_db->excludedPaths(excluded)) {
        result.message = tr("Could not read excluded paths: %1").arg(m_db->lastError());
        Q_EMIT scanFinished(result, m_snapshot, m_db->folders());
        return;
    }
    QHash<QString, QFileInfo> onDisk;
    for (const QString& folder : m_db->folders()) {
        QDirIterator it(folder, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext() && !m_cancel) {
            it.next();
            const QFileInfo info = it.fileInfo();
            if (!isLibraryFile(info)) continue;
            const QString key = LibraryDatabase::pathKey(info.filePath());
            if (excluded.contains(key)) continue;
            onDisk.insert(key, info);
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
        else {
            if (it->missing) ok = m_db->setMissing(it->id, false);
            if (!it->volumeTagsChecked) {
                auto file = toRead(it->id, info);
                file.volumeTagsOnly = true;
                files << file;
            }
        }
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

void LibrarySession::readSyncSettings(const QString& deviceKey, bool forSummary) {
    if (forSummary) {
        if (m_db) Q_EMIT summarySettingsRead(deviceKey, m_db->syncSettings(deviceKey));
    } else {
        Q_EMIT syncSettingsRead(deviceKey, m_db ? m_db->syncSettings(deviceKey) : SyncSettings{});
    }
}

void LibrarySession::setSummaryConversion(const QString& deviceKey, const QString& name, bool convert, int bitrate) {
    if (!m_db) return;
    auto settings = m_db->syncSettings(deviceKey);
    settings.convertLosslessToAac = convert;
    settings.losslessAacBitrateKbps = bitrate;
    setSyncSettings(deviceKey, name, settings);
    readSyncSettings(deviceKey, true);
}

AddOptions LibrarySession::deviceAddOptions(const QString& deviceKey, const AddOptions& options) const {
    return (m_db ? m_db->syncSettings(deviceKey) : SyncSettings{}).addOptions(options);
}

QHash<quint64, quint64> LibrarySession::linkedLibraryTracks(const QString& deviceKey, QString* error) const {
    if (!m_db) {
        *error = tr("The library is not open.");
        return {};
    }
    QHash<quint64, quint64> tracks;
    for (const auto& link : m_db->syncLinks(deviceKey, error)) {
        if (link.libraryTrackId) tracks.insert(link.ipodTrackId, link.libraryTrackId);
    }
    return tracks;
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
    if (!m_db || !m_snapshot || !ipod) {
        Q_EMIT syncPlanned({}, {}, {}, {});
        return;
    }
    const QString key = ipod->device.backupKey;
    const SyncSettings settings = m_db->syncSettings(key);
    if (!importDeviceStats(ipod) || (onConnect && !settings.syncOnConnect)) {
        Q_EMIT syncPlanned(settings, {}, {}, {});
        return;
    }
    const SyncPlan plan = buildSyncPlan(*m_snapshot, *ipod, settings, m_db->syncLinks(key), options,
                                        m_db->syncPlaylistLinks(key), !m_db->hasSynced(key));
    Q_EMIT syncPlanned(settings, plan, makeSyncJob(plan, *m_snapshot, key, settings.addOptions(options)), plan.adopt);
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

void LibrarySession::removeExtraCopies(const QList<DuplicateRemoval>& groups) {
    m_cancel = false;
    ChangeResult result;
    if (!m_db) {
        result.message = tr("The library is not open.");
        Q_EMIT duplicatesRemoved(result, m_snapshot);
        return;
    }

    int total = 0;
    for (const auto& group : groups) total += static_cast<int>(group.extras.size());
    int done = 0;
    int removed = 0;
    QStringList failures;
    QStringList trashed;
    const QString message = tr("Moving extra copies to the Recycle Bin");
    result.ok = m_db->removeExtraCopies(groups, [](const QString& path) { return QFile::moveToTrash(path); },
        [&] {
            if (m_cancel) return false;
            Q_EMIT progress(message, done++, total);
            return true;
        }, removed, failures, trashed);
    Q_EMIT progress(message, std::min(done, total), total);
    if (result.ok) {
        result.message = tr("%1 moved to the Recycle Bin.").arg(plural(removed, "extra file", "extra files"));
        if (m_cancel) result.message += u' ' + tr("Removal stopped.");
    } else {
        result.message = tr("The library changes could not be saved. %1").arg(m_db->lastError());
        if (!trashed.isEmpty()) {
            result.message += u' ' + tr("Restore the files listed below from the Recycle Bin to recover their paths.");
            result.warnings += trashed;
        }
    }
    if (!failures.isEmpty()) {
        result.message += u' ' + tr("%1 could not be moved and stayed in the library.")
                                    .arg(plural(failures.size(), "file", "files"));
        result.warnings += failures;
    }
    publish();
    Q_EMIT duplicatesRemoved(result, m_snapshot);
}

QList<LibraryMove> LibrarySession::organizationPlan(const IpodSnapshot& snapshot, const QSet<quint64>* ids) const {
    const QStringList folders = m_db->folders();
    if (folders.isEmpty()) return {};
    QSet<QString> occupied;
    for (const Track& track : snapshot.tracks) {
        if (!track.localPath.isEmpty()) occupied.insert(LibraryDatabase::pathKey(track.localPath));
    }
    QList<LibraryMove> moves;
    for (const Track& track : snapshot.tracks) {
        if (m_cancel) return {};
        if (ids && !ids->contains(track.id)) continue;
        const LibraryMove move = LibraryOrganizer::planMove(track, folders, occupied);
        if (move.id != 0) moves << move;
    }
    return moves;
}

void LibrarySession::previewOrganization() {
    m_cancel = false;
    Q_EMIT organizationPreviewed(m_db && m_snapshot ? organizationPlan(*m_snapshot) : QList<LibraryMove>{});
}

int LibrarySession::organizeFiles(const QList<LibraryMove>& moves, QStringList& failures) {
    const QStringList roots = m_db->folders();
    const QString message = tr("Organizing library files");
    int done = 0;
    int moved = 0;
    for (const LibraryMove& move : moves) {
        if (m_cancel) break;
        Q_EMIT progress(message, done++, moves.size());
        auto warn = [&](const QString& error) {
            failures << tr("%1 → %2: %3").arg(QDir::toNativeSeparators(move.source),
                                             QDir::toNativeSeparators(move.target), error);
        };
        const QFileInfo before(move.source);
        if (m_db->trackPath(move.id) != move.source || !before.isFile() || !roots.contains(move.root) ||
            !LibraryOrganizer::isSafePath(move.root, move.source) ||
            !LibraryOrganizer::isSafePath(move.root, move.target)) {
            warn(tr("The source or destination is no longer available in the library folder."));
            continue;
        }
        const qint64 oldSize = before.size();
        const qint64 oldModified = before.lastModified().toMSecsSinceEpoch();
        if (!m_db->transaction()) {
            warn(m_db->lastError());
            continue;
        }
        QString error;
        const QString targetFolder = QFileInfo(move.target).absolutePath();
        if (!QDir().mkpath(targetFolder) || !LibraryOrganizer::isSafePath(move.root, move.target) ||
            !LibraryOrganizer::renameFile(move.source, move.target, error)) {
            m_db->rollback();
            warn(error.isEmpty() ? tr("Could not create or use the destination folder.") : error);
            continue;
        }

        const QFileInfo after(move.target);
        const qint64 size = after.size();
        const qint64 modified = after.lastModified().toMSecsSinceEpoch();
        if (!m_db->moveTrackFile(move.id, move.target, size, modified) ||
            !m_db->advanceSyncSources(move.id, oldSize, oldModified, size, modified, false) ||
            !m_db->commit()) {
            error = m_db->lastError();
            m_db->rollback();
            QString restoreError;
            if (!LibraryOrganizer::renameFile(move.target, move.source, restoreError))
                error += u' ' + tr("The file could not be restored from its destination: %1").arg(restoreError);
            warn(error);
            continue;
        }
        ++moved;
        LibraryOrganizer::removeEmptyParents(move.root, move.source);
    }
    if (!moves.isEmpty()) Q_EMIT progress(message, done, moves.size());
    return moved;
}

void LibrarySession::organizeLibrary(const QList<LibraryMove>& moves) {
    m_cancel = false;
    ChangeResult result;
    if (m_db) {
        const int moved = organizeFiles(moves, result.warnings);
        result.ok = result.warnings.isEmpty();
        result.message = tr("%1 moved.").arg(plural(moved, "file", "files"));
        if (m_cancel) result.message += u' ' + tr("Organization stopped.");
        if (!result.warnings.isEmpty())
            result.message += u' ' + tr("%1 could not be organized.")
                                        .arg(plural(result.warnings.size(), "file", "files"));
        publish();
    } else {
        result.message = tr("The library is not open.");
    }
    Q_EMIT libraryOrganized(result, m_snapshot);
}

void LibrarySession::applyChanges(const ChangeSet& changes, const QString& description, bool organize) {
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
        if (!m_db->removeTracks(changes.deleteTracks, true)) {
            m_db->rollback();
            return fail();
        }
        if (!m_db->commit()) {
            m_db->rollback();
            return fail();
        }
    }

    // 2. Edits: into the files first, then the library.
    int edited = 0;
    QSet<quint64> organizeIds;
    int totalEdits = 0;
    for (const TrackEdit& edit : changes.edits) totalEdits += static_cast<int>(edit.trackIds.size());
    for (const TrackEdit& edit : changes.edits) {
        QHash<TrackField, QVariant> fileFields = edit.fields;
        fileFields.remove(TrackField::Rating);
        const bool artworkChanged = !edit.artworkFile.isEmpty() || edit.removeArtwork;
        const bool touchesFile = !fileFields.isEmpty() || artworkChanged;
        const bool affectsPath = organize &&
            (fileFields.contains(TrackField::Artist) || fileFields.contains(TrackField::AlbumArtist) ||
             fileFields.contains(TrackField::Album) || fileFields.contains(TrackField::Title) ||
             fileFields.contains(TrackField::TrackNumber) || fileFields.contains(TrackField::DiscNumber) ||
             fileFields.contains(TrackField::DiscCount) || fileFields.contains(TrackField::Compilation));
        for (quint64 id : edit.trackIds) {
            if (m_cancel) break;
            const QString path = QDir::toNativeSeparators(m_db->trackPath(id));
            if (path.isEmpty()) continue;
            Q_EMIT progress(tr("Saving %1").arg(QFileInfo(path).fileName()), edited, totalEdits);
            QHash<TrackField, QVariant> dbFields = edit.fields;
            if (touchesFile) {
                QString error;
                const QFileInfo before(path);
                const qint64 oldSize = before.size();
                const qint64 oldModifiedMs = before.lastModified().toMSecsSinceEpoch();
                if (!before.exists()) {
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
                    const qint64 size = info.size();
                    const qint64 modifiedMs = info.lastModified().toMSecsSinceEpoch();
                    if (!m_db->transaction()) return fail();
                    if (!m_db->updateFileState(id, size, modifiedMs) ||
                        !m_db->advanceSyncSources(id, oldSize, oldModifiedMs, size, modifiedMs, artworkChanged) ||
                        (artworkChanged && !m_db->setHasArtwork(id, hasEmbeddedArtwork(path))) ||
                        !m_db->editTrack(id, dbFields) || !m_db->commit()) {
                        m_db->rollback();
                        return fail();
                    }
                    if (affectsPath) organizeIds.insert(id);
                    ++edited;
                    continue;
                }
            }
            if (dbFields.isEmpty()) continue;
            if (!m_db->editTrack(id, dbFields)) return fail();
            ++edited;
        }
    }

    if (!organizeIds.isEmpty() && !m_cancel) {
        organizeFiles(organizationPlan(m_db->snapshot(), &organizeIds), result.warnings);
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
            if (!m_db->unexcludePath(path)) return fail();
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
            if ((change.kind == PlaylistChange::Kind::AddTracks || change.kind == PlaylistChange::Kind::RemoveTracks)
                && m_db->isSmartPlaylist(change.playlistId)) {
                result.warnings << tr("Smart playlist membership is determined by its rules");
                continue;
            }
            switch (change.kind) {
            case PlaylistChange::Kind::SetRules:
                if (!change.rules || !m_db->isSmartPlaylist(change.playlistId)) {
                    result.warnings << tr("Select a smart playlist and provide its rules");
                    break;
                }
                ok = m_db->setPlaylistRules(change.playlistId, *change.rules, change.name);
                break;
            case PlaylistChange::Kind::Create: {
                const quint64 id = m_db->createPlaylist(change.name, change.rules);
                ok = id != 0 && (change.rules || m_db->addToPlaylist(id, change.trackIds));
                break;
            }
            case PlaylistChange::Kind::Rename: ok = m_db->renamePlaylist(change.playlistId, change.name); break;
            case PlaylistChange::Kind::Delete: ok = m_db->deletePlaylist(change.playlistId); break;
            case PlaylistChange::Kind::AddTracks:
                if (m_db->playlistExists(change.playlistId))
                    ok = m_db->addToPlaylist(change.playlistId, change.trackIds);
                break;
            case PlaylistChange::Kind::RemoveTracks:
                if (change.trackPositions.isEmpty())
                    ok = m_db->removeFromPlaylist(change.playlistId, change.trackIds);
                else
                    ok = m_db->removePlaylistEntries(change.playlistId, change.trackPositions);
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
