#include "device/DeviceSession.h"
#include "device/SmartGpod.h"

#include "device/BackupManager.h"
#include "device/Ejector.h"
#include "device/IpodDatabase.h"
#include "device/ShuffleDatabase.h"
#include "device/SpeechSynthesizer.h"
#include "library/Plural.h"
#include "media/ConversionCache.h"
#include "media/CpuInfo.h"
#include "media/TagReader.h"
#include "media/Transcoder.h"

#include <QDateTime>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QSet>
#include <QStorageInfo>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <QTemporaryDir>

#include <itdb.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>

#include <ctime>

namespace mampod {
namespace {


QString fromUtf8(const gchar* s) {
    return s ? QString::fromUtf8(s) : QString();
}

void setString(gchar** field, const QString& value) {
    g_free(*field);
    const QString trimmed = value.trimmed();
    *field = trimmed.isEmpty() ? nullptr : g_strdup(trimmed.toUtf8().constData());
}

void clearString(gchar** field) {
    g_free(*field);
    *field = nullptr;
}

QString errorText(GError* error, const char* fallback) {
    QString text = error ? fromUtf8(error->message) : QString::fromUtf8(fallback);
    if (error) g_error_free(error);
    return text;
}

QString suffixOf(const QString& path) {
    return QFileInfo(path).suffix().toLower();
}

bool isVideoFile(const QString& path) {
    static const QStringList video{QStringLiteral("m4v"), QStringLiteral("mp4"), QStringLiteral("mov")};
    return video.contains(suffixOf(path));
}

// Files the iPod can play, as they are stored in its Music folders.
bool isIpodMediaFile(const QString& path) {
    static const QStringList audio{QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("m4b"),
                                   QStringLiteral("m4p"), QStringLiteral("aac"), QStringLiteral("wav"),
                                   QStringLiteral("aif"), QStringLiteral("aiff")};
    return audio.contains(suffixOf(path)) || isVideoFile(path);
}

QString fileTypeFor(const QString& path, const AudioTags& tags) {
    const QString suffix = suffixOf(path);
    if (suffix == u"mp3") return QStringLiteral("MPEG audio file");
    if (suffix == u"wav") return QStringLiteral("WAV audio file");
    if (suffix == u"aif" || suffix == u"aiff") return QStringLiteral("AIFF audio file");
    if (suffix == u"m4p") return QStringLiteral("Protected AAC audio file");
    if (isVideoFile(path)) return QStringLiteral("MPEG-4 video file");
    if (!tags.mp4AudioType.isEmpty()) return tags.mp4AudioType;
    // Fall back to bitrate when the codec could not be read.
    if (tags.bitrateKbps > 400) return QStringLiteral("Apple Lossless audio file");
    return QStringLiteral("AAC audio file");
}

void setMediaFields(Itdb_Track* t, const AudioTags& tags, const QString& file, qint64 size) {
    setString(&t->title, tags.title);
    setString(&t->artist, tags.artist);
    setString(&t->albumartist, tags.albumArtist);
    setString(&t->album, tags.album);
    setString(&t->genre, tags.genre);
    setString(&t->composer, tags.composer);
    setString(&t->comment, tags.comment);
    setString(&t->filetype, fileTypeFor(file, tags));
    t->year = tags.year;
    t->track_nr = tags.trackNumber;
    t->tracks = tags.trackCount;
    t->cd_nr = tags.discNumber;
    t->cds = tags.discCount;
    t->compilation = tags.compilation ? 1 : 0;
    t->tracklen = static_cast<gint32>(tags.lengthMs);
    t->bitrate = tags.bitrateKbps;
    t->samplerate = static_cast<guint16>(tags.sampleRate);
    t->size = static_cast<guint32>(size);
    t->mediatype = isVideoFile(file)              ? ITDB_MEDIATYPE_MOVIE
                   : suffixOf(file) == u"m4b"     ? ITDB_MEDIATYPE_AUDIOBOOK
                                                  : ITDB_MEDIATYPE_AUDIO;
    t->movie_flag = t->mediatype == ITDB_MEDIATYPE_MOVIE;
    t->time_modified = std::time(nullptr);
}

Itdb_Track* newTrack(const AudioTags& tags, const QString& file, qint64 size) {
    Itdb_Track* t = itdb_track_new();
    setMediaFields(t, tags, file, size);
    t->time_added = t->time_modified;
    return t;
}

QString trackFilename(Itdb_Track* track) {
    gchar* filename = itdb_filename_on_ipod(track);
    const QString path = fromUtf8(filename);
    g_free(filename);
    return path;
}

void removeMediaFile(const QString& path, ChangeResult* result) {
    // Already gone (a song whose file went missing on the iPod) is fine.
    if (!QFile::remove(path) && QFileInfo::exists(path))
        result->warnings << DeviceSession::tr("Could not delete the file %1").arg(path);
}

// Compares file names the way the iPod's FAT32 file system does.
QString fileKey(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).toCaseFolded();
}

// The music and video files in the iPod's Music folders.
QStringList mediaFilesOnIpod(const QString& mountPoint) {
    QString musicDir;
    if (gchar* dir = itdb_get_music_dir(QDir::toNativeSeparators(mountPoint).toUtf8().constData())) {
        musicDir = fromUtf8(dir);
        g_free(dir);
    } else {
        musicDir = QDir(mountPoint).filePath(QStringLiteral("iPod_Control/Music"));
    }
    QStringList files;
    QDirIterator it(musicDir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info = it.nextFileInfo();
        // Skip macOS "._" metadata files and empty files.
        if (info.fileName().startsWith(QLatin1String("._")) || info.size() == 0) continue;
        if (isIpodMediaFile(info.filePath())) files << info.filePath();
    }
    files.sort();
    return files;
}

// libgpod's form of a path on the iPod: ":iPod_Control:Music:F00:ABCD.mp3".
QString ipodPathFor(const QString& mountPoint, const QString& file) {
    return u':' + QDir(mountPoint).relativeFilePath(file).replace(u'/', u':');
}

DuplicateTrackIdentity songIdentity(const AudioTags& tags) {
    return DuplicateTrackIdentity(tags.title, tags.artist, tags.album, tags.albumArtist, tags.compilation,
                                  tags.discNumber, tags.trackNumber, tags.lengthMs);
}

class SongIndex {
public:
    struct Entry {
        DuplicateTrackIdentity identity;
        quint64 id;
    };

    void add(const DuplicateTrackIdentity& identity, quint64 id = 0) {
        if (!identity.key.isEmpty()) m_entries[identity.key].append({identity, id});
    }

    const Entry* find(const DuplicateTrackIdentity& identity) const {
        const auto entries = m_entries.constFind(identity.key);
        if (entries == m_entries.cend()) return nullptr;
        const auto match = std::find_if(entries->cbegin(), entries->cend(), [&](const Entry& entry) {
            return entry.identity.matches(identity);
        });
        return match == entries->cend() ? nullptr : &*match;
    }

private:
    QHash<QString, QList<Entry>> m_entries;
};

// One file read (and converted if needed) by a worker thread, ready to copy.
struct PreparedFile {
    QString error;               // non-empty: skip the file with this warning
    AudioTags tags;
    std::optional<DuplicateTrackIdentity> identity;
    QString fileToCopy;
    QString copyName;            // filename with the extension the iPod needs
    bool temporaryCopy = false;  // fileToCopy must be deleted afterwards
    AudioConversion conversion;
    int sourceSampleRate = 0;
};

PreparedFile prepareFile(const QString& source, const AddOptions& options, const QString& workDir,
                         const SongIndex* onIpod, const std::atomic<bool>* cancel) {
    PreparedFile p;
    if (*cancel) return p;
    if (!Transcoder::isSupportedInput(source)) {
        p.error = DeviceSession::tr("not an audio format mamPod can add");
        return p;
    }
    if (!TagReader::read(source, &p.tags, &p.error)) {
        if (p.error.isEmpty()) p.error = DeviceSession::tr("could not be read");
        return p;
    }
    if (onIpod) {
        p.identity = songIdentity(p.tags);
        if (onIpod->find(*p.identity)) return p;
    }
    p.fileToCopy = source;
    p.copyName = source;
    if (!p.tags.detectedSuffix.isEmpty() && p.tags.detectedSuffix != suffixOf(source))
        p.copyName = QFileInfo(source).completeBaseName() + u'.' + p.tags.detectedSuffix;
    p.sourceSampleRate = p.tags.sampleRate;
    p.conversion = Transcoder::conversionFor(p.copyName, p.tags.mp4AudioType, p.sourceSampleRate, options);
    if (p.conversion.target != AudioTarget::Copy) {
        if (workDir.isEmpty()) {
            p.error = DeviceSession::tr("no temporary folder for conversion");
            return p;
        }
        bool fromCache = false;
        p.fileToCopy = ConversionCache::convert(source, p.conversion, p.sourceSampleRate,
                                               options.conversionCacheBytes, workDir,
                                               &p.temporaryCopy, &fromCache, &p.error, cancel);
        if (p.fileToCopy.isEmpty()) {
            if (p.error.isEmpty()) p.error = DeviceSession::tr("conversion failed");
            return p;
        }
        p.tags.mp4AudioType = p.conversion.target == AudioTarget::Alac
                                  ? QStringLiteral("Apple Lossless audio file") : QStringLiteral("AAC audio file");
        AudioTags converted;
        if (TagReader::read(p.fileToCopy, &converted)) {
            p.tags.bitrateKbps = converted.bitrateKbps;
            p.tags.sampleRate = converted.sampleRate;
            p.tags.lengthMs = converted.lengthMs;
        }
    }
    return p;
}

bool copyToIpod(Itdb_Track* track, const QString& source, const QString& name, GError** error) {
    const QByteArray sourcePath = source.toUtf8();
    if (source == name) return itdb_cp_track_to_ipod(track, sourcePath.constData(), error);
    gchar* dest = itdb_cp_get_dest_filename(track, nullptr, name.toUtf8().constData(), error);
    if (!dest) return false;
    const bool ok = itdb_cp(sourcePath.constData(), dest, error) && itdb_cp_finalize(track, nullptr, dest, error);
    if (!ok) QFile::remove(QString::fromUtf8(dest));
    g_free(dest);
    return ok;
}

}  // namespace

DeviceSession::DeviceSession(QObject* parent) : QObject(parent) {}

DeviceSession::~DeviceSession() {
    close();
}

void DeviceSession::open(const QString& mountPoint) {
    close();
    QString error;
    m_db = IpodDatabase::open(mountPoint, &m_extended, &error);
    if (!m_db) {
        Q_EMIT openFailed(mountPoint, error);
        return;
    }
    m_mountPoint = mountPoint;
    publish();
    Q_EMIT opened(m_snapshot);
}

void DeviceSession::close() {
    IpodDatabase::close(m_db);
    m_db = nullptr;
    m_tracks.clear();
    m_snapshot.reset();
    m_mountPoint.clear();
    m_extended.clear();
}

void DeviceSession::publish() {
    m_tracks.clear();
    for (GList* it = m_db->tracks; it; it = it->next) {
        auto* t = static_cast<Itdb_Track*>(it->data);
        m_tracks.insert(t->dbid, t);
    }
    IpodSnapshot snapshot = IpodDatabase::buildSnapshot(m_db, m_mountPoint, m_extended);
    DeviceInfo& info = snapshot.device;
    info.backupKey = info.serial.isEmpty() ? BackupManager::deviceKey(m_db->id, info.name) : info.serial;
    m_snapshot = std::make_shared<const IpodSnapshot>(std::move(snapshot));
}

Itdb_Track* DeviceSession::trackById(quint64 id) const {
    return m_tracks.value(id, nullptr);
}

namespace {

QImage trackArtwork(Itdb_Track* track, int size) {
    QImage image;
    if (track && track->has_artwork == 0x01) {
        if (auto* pixbuf = static_cast<GdkPixbuf*>(itdb_track_get_thumbnail(track, -1, -1))) {
            const QImage view(gdk_pixbuf_get_pixels(pixbuf), gdk_pixbuf_get_width(pixbuf),
                              gdk_pixbuf_get_height(pixbuf), gdk_pixbuf_get_rowstride(pixbuf),
                              gdk_pixbuf_get_has_alpha(pixbuf) ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
            image = view.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (image.cacheKey() == view.cacheKey()) image = view.copy();  // detach from GdkPixbuf memory
            g_object_unref(pixbuf);
        }
    }
    return image;
}

}  // namespace

void DeviceSession::requestArtwork(quint64 trackId, int size) {
    Q_EMIT artworkReady(trackId, trackArtwork(m_db ? trackById(trackId) : nullptr, size));
}

void DeviceSession::requestCovers(const QList<quint64>& trackIds, int pixelSize) {
    QHash<quint64, QImage> covers;
    covers.reserve(trackIds.size());
    for (const auto id : trackIds)
        covers.insert(id, trackArtwork(m_db ? trackById(id) : nullptr, pixelSize));
    Q_EMIT coversReady(covers, pixelSize);
}

bool DeviceSession::backupBeforeWrite(const QString& label, ChangeResult* result) {
    const DeviceInfo& info = m_snapshot->device;
    QString error;
    const BackupInfo backup = BackupManager::create(m_mountPoint, info.backupKey, info.name,
                                                    static_cast<int>(m_snapshot->tracks.size()), label, &error);
    if (backup.path.isEmpty()) {
        result->message = QStringLiteral("Nothing was changed: the database backup failed (%1).").arg(error);
        return false;
    }
    result->backupPath = backup.path;
    return true;
}

void DeviceSession::createBackup(const QString& label) {
    if (!m_db) return;
    Q_EMIT progress(tr("Backing up the iPod database…"), 0, 0);
    ChangeResult result;
    const bool ok = backupBeforeWrite(label, &result);
    Q_EMIT backupFinished(ok, ok ? result.backupPath : result.message);
}

void DeviceSession::restoreBackup(const QString& backupPath, const QString& description) {
    if (!m_db) return;
    const QString mountPoint = m_mountPoint;
    Q_EMIT progress(tr("Backing up the current database…"), 0, 0);
    ChangeResult safety;
    if (!backupBeforeWrite(tr("Before restoring the backup from %1").arg(description), &safety)) {
        Q_EMIT restoreFinished(false, safety.message);
        return;
    }
    Q_EMIT progress(tr("Restoring…"), 0, 0);
    close();
    BackupInfo backup;
    backup.path = backupPath;
    QString error;
    const bool ok = BackupManager::restore(backup, mountPoint, &error);
    open(mountPoint);
    Q_EMIT restoreFinished(ok, ok ? tr("Restored the backup from %1.").arg(description)
                                  : tr("Restore failed: %1\nThe database from before the restore is in %2.")
                                        .arg(error, QDir::toNativeSeparators(safety.backupPath)));
}

void DeviceSession::eject() {
    const QString mountPoint = m_mountPoint;
    close();
    QString error;
    const bool ok = Ejector::eject(mountPoint, &error);
    Q_EMIT ejectFinished(mountPoint, ok, error);
}

void DeviceSession::applyChanges(const ChangeSet& changes, const QString& description) {
    ChangeResult result;
    m_cancel = false;
    if (!m_db || !m_snapshot) {
        result.message = tr("No iPod is open.");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    if (!m_snapshot->device.canWrite) {
        result.message = m_snapshot->device.writeBlocker;
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }

    Itdb_Playlist* master = itdb_playlist_mpl(m_db);
    const QString name = changes.deviceName.trimmed();
    const bool renamed = !name.isEmpty() && name != m_snapshot->device.name;
    if (renamed && (!master || name.contains(QChar::Null))) {
        result.message = tr("Could not rename the iPod using that name.");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }

    QElapsedTimer clock;
    clock.start();
    QStringList timing;
    auto lap = [&](const char* stage) {
        timing << QStringLiteral("%1 %2 ms").arg(QLatin1String(stage)).arg(clock.restart());
    };

    Q_EMIT progress(tr("Backing up the iPod database…"), 0, 0);
    if (!backupBeforeWrite(description, &result)) {
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    if (renamed && m_snapshot->device.serial.isEmpty() &&
        !BackupManager::rememberDeviceKey(m_db->id, m_snapshot->device.backupKey)) {
        result.message = tr("Could not keep the backup history for the renamed iPod.");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    lap("backup");

    QStringList retiredFiles;
    const int deleted = deleteTracks(changes.deleteTracks, retiredFiles);
    const int edited = editTracks(changes.edits, &result);
    const bool linking = !changes.addLibraryIds.isEmpty() && changes.addLibraryIds.size() == changes.addFiles.size();
    AddRun run;
    const QList<quint64> added = addFiles(changes.addFiles, changes.addOptions, &result, run, {},
                                          changes.addVolumeGains);
    lap("changes");

    // Into the playlist, in the order given: the new copies, and songs that
    // were already on the iPod (not copied again).
    QList<PlaylistChange> playlistChanges = changes.playlists;
    int alreadyThere = 0;
    if (changes.addToPlaylist != 0) {
        PlaylistChange add;
        add.kind = PlaylistChange::Kind::AddTracks;
        add.playlistId = changes.addToPlaylist;
        for (int i = 0; i < run.processed; ++i) {
            if (run.idsByFile[i]) {
                add.trackIds << run.idsByFile[i];
            } else if (run.existingByFile[i]) {
                add.trackIds << run.existingByFile[i];
                ++alreadyThere;
            }
        }
        if (!add.trackIds.isEmpty()) playlistChanges.append(add);
    } else {
        // Not going into a playlist: a song already there was just skipped.
        for (int i = 0; i < run.processed; ++i) {
            if (run.existingByFile[i])
                result.warnings << tr("%1: already on the iPod (skipped)").arg(QFileInfo(changes.addFiles[i]).fileName());
        }
    }
    changePlaylists(playlistChanges, &result);
    if (renamed) setString(&master->name, name);
    const bool voiceOverChanged = changes.voiceOver && m_snapshot->device.shuffleGeneration >= 3 &&
                                  *changes.voiceOver != m_snapshot->device.voiceOver;
    if (voiceOverChanged) m_pendingVoiceOver = changes.voiceOver;

    // Nothing actually changed (e.g. every file was a duplicate): leave the
    // database untouched.
    if (deleted == 0 && edited == 0 && added.isEmpty() && playlistChanges.isEmpty() && !renamed &&
        !voiceOverChanged) {
        result.ok = true;
        result.message = tr("No changes were needed");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }

    if (!writeDatabase(&result, run.copiedFiles, retiredFiles)) {
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }

    lap("write");

    QStringList summary;
    if (renamed) summary << tr("iPod renamed to %1").arg(name);
    if (voiceOverChanged) summary << (*changes.voiceOver ? tr("VoiceOver turned on") : tr("VoiceOver turned off"));
    if (deleted) summary << tr("%1 deleted").arg(plural(deleted, "song", "songs"));
    if (edited) summary << tr("%1 updated").arg(plural(edited, "song", "songs"));
    if (!changes.addFiles.isEmpty() && (!added.isEmpty() || !alreadyThere))
        summary << tr("%1 added").arg(plural(added.size(), "song", "songs"));
    if (alreadyThere)
        summary << tr("%1 already on the iPod, added to the playlist").arg(plural(alreadyThere, "song", "songs"));
    if (!playlistChanges.isEmpty() && summary.isEmpty()) summary << tr("Playlists updated");
    if (m_cancel) summary << tr("cancelled before finishing");
    result.ok = true;
    result.message = summary.isEmpty() ? tr("No changes") : summary.join(QStringLiteral(", "));

    publish();
    lap("snapshot");

    // Library songs copied by hand: remember which iPod song is which, so
    // sync keeps them up to date.
    if (linking) {
        QList<SyncLink> linked;
        for (int i = 0; i < run.processed; ++i) {
            if (run.idsByFile[i] == 0) continue;
            const QFileInfo source(changes.addFiles[i]);
            linked.append({run.idsByFile[i], changes.addLibraryIds[i], source.size(),
                           source.lastModified().toMSecsSinceEpoch(), 0, 0, 0, false, run.losslessAacBitrates[i]});
        }
        if (!linked.isEmpty()) Q_EMIT syncSaved(m_snapshot->device.backupKey, linked, {});
    }

    // Keep a local copy of what was just written (still cached by the OS),
    // so the next backup does not have to read it back over USB.
    BackupManager::refreshBaseline(m_mountPoint, m_snapshot->device.backupKey);
    lap("baseline");
    result.timing = timing.join(QStringLiteral(", "));
    Q_EMIT changesApplied(result, m_snapshot);
}

int DeviceSession::deleteTracks(const QList<quint64>& ids, QStringList& retiredFiles) {
    int deleted = 0;
    for (quint64 id : ids) {
        Itdb_Track* track = trackById(id);
        if (!track) continue;
        Q_EMIT progress(tr("Deleting songs…"), deleted, static_cast<int>(ids.size()));

        const QString filename = trackFilename(track);
        for (GList* it = m_db->playlists; it; it = it->next) {
            auto* pl = static_cast<Itdb_Playlist*>(it->data);
            while (itdb_playlist_contains_track(pl, track)) itdb_playlist_remove_track(pl, track);
        }
        m_tracks.remove(id);
        itdb_track_remove(track);
        if (!filename.isEmpty()) retiredFiles.append(filename);
        ++deleted;
    }
    return deleted;
}

int DeviceSession::editTracks(const QList<TrackEdit>& edits, ChangeResult* result, QSet<quint64>* artworkUpdated) {
    QSet<quint64> touched;
    const time_t now = std::time(nullptr);
    for (const TrackEdit& edit : edits) {
        for (quint64 id : edit.trackIds) {
            Itdb_Track* t = trackById(id);
            if (!t) continue;
            for (auto it = edit.fields.cbegin(); it != edit.fields.cend(); ++it) {
                const QVariant& v = it.value();
                switch (it.key()) {
                    case TrackField::Title: setString(&t->title, v.toString()); clearString(&t->sort_title); break;
                    case TrackField::Artist: setString(&t->artist, v.toString()); clearString(&t->sort_artist); break;
                    case TrackField::AlbumArtist:
                        setString(&t->albumartist, v.toString());
                        clearString(&t->sort_albumartist);
                        break;
                    case TrackField::Album: setString(&t->album, v.toString()); clearString(&t->sort_album); break;
                    case TrackField::Genre: setString(&t->genre, v.toString()); break;
                    case TrackField::Composer:
                        setString(&t->composer, v.toString());
                        clearString(&t->sort_composer);
                        break;
                    case TrackField::Comment: setString(&t->comment, v.toString()); break;
                    case TrackField::Year: t->year = v.toInt(); break;
                    case TrackField::TrackNumber: t->track_nr = v.toInt(); break;
                    case TrackField::TrackCount: t->tracks = v.toInt(); break;
                    case TrackField::DiscNumber: t->cd_nr = v.toInt(); break;
                    case TrackField::DiscCount: t->cds = v.toInt(); break;
                    case TrackField::Rating:
                        t->rating = static_cast<guint32>(std::clamp(v.toInt(), 0, 5)) * ITDB_RATING_STEP;
                        break;
                    case TrackField::PlayCount: t->playcount = v.toUInt(); break;
                    case TrackField::SoundCheck: t->soundcheck = v.toUInt(); break;
                    case TrackField::SkipCount: t->skipcount = v.toUInt(); break;
                    case TrackField::Compilation: t->compilation = v.toBool() ? 1 : 0; break;
                }
            }
            if (edit.removeArtwork) itdb_track_remove_thumbnails(t);
            if (!edit.artworkFile.isEmpty()) {
                if (!itdb_track_set_thumbnails(t, edit.artworkFile.toUtf8().constData())) {
                    result->warnings << tr("Could not use %1 as artwork").arg(edit.artworkFile);
                }
            }
            if (!edit.artworkFromSong.isEmpty()) {
                AudioTags tags;
                QString error;
                if (!TagReader::read(QDir::toNativeSeparators(edit.artworkFromSong), &tags, &error)) {
                    result->warnings << tr("%1: %2").arg(edit.artworkFromSong, error);
                } else if (tags.artwork.isEmpty()) {
                    itdb_track_remove_thumbnails(t);
                    if (artworkUpdated) artworkUpdated->insert(id);
                } else if (itdb_track_set_thumbnails_from_data(
                               t, reinterpret_cast<const guchar*>(tags.artwork.constData()),
                               static_cast<gsize>(tags.artwork.size()))) {
                    if (artworkUpdated) artworkUpdated->insert(id);
                } else {
                    result->warnings << tr("Could not use the artwork in %1").arg(edit.artworkFromSong);
                }
            }
            t->time_modified = now;
            touched.insert(id);
        }
    }
    return static_cast<int>(touched.size());
}

QList<quint64> DeviceSession::addFiles(const QStringList& files, const AddOptions& requested, ChangeResult* result,
                                       AddRun& run, const QList<quint64>& replacementIds,
                                       const QList<std::optional<double>>& volumeGains) {
    // Formats this iPod can't play are converted, whatever was asked for.
    AddOptions options = requested;
    options.alacSupported = requested.alacSupported && m_snapshot->device.supportsAlac;
    options.aiffSupported = requested.aiffSupported && m_snapshot->device.supportsAiff;
    QList<quint64> added;
    run.idsByFile.resize(files.size());
    run.losslessAacBitrates.resize(files.size());
    run.existingByFile.resize(files.size());
    if (files.isEmpty()) return added;

    QTemporaryDir workDir;
    const QString workPath = workDir.isValid() ? workDir.path() : QString();
    Itdb_Playlist* mpl = itdb_playlist_mpl(m_db);

    // Existing songs, to skip duplicates.
    SongIndex existing;
    if (options.skipDuplicates) {
        for (const Track& t : m_snapshot->tracks) {
            if (!t.missing) existing.add(DuplicateTrackIdentity(t), t.id);
        }
    }

    // Reading tags and converting run on several threads, a few songs ahead
    // of the one being copied; copying and every libgpod call stay on this
    // thread, in order. The workers only see the songs that were on the iPod
    // before (duplicates among the files being added are caught below).
    const int threads = CpuInfo::effectiveProcessingThreads(options.processingThreads);
    QThreadPool pool;
    pool.setMaxThreadCount(threads);
    const SongIndex onIpod = existing;
    const SongIndex* skip = options.skipDuplicates ? &onIpod : nullptr;
    const int total = static_cast<int>(files.size());
    QVector<QFuture<PreparedFile>> prepared(total);
    int submitted = 0;
    auto submitUpTo = [&](int limit) {
        for (; submitted < total && submitted < limit && !m_cancel; ++submitted) {
            prepared[submitted] = QtConcurrent::run(&pool, prepareFile, files[submitted], options, workPath, skip, &m_cancel);
        }
    };
    const int lookAhead = threads * 2;
    submitUpTo(lookAhead);

    int next = 0;  // first file whose preparation hasn't been collected
    for (; next < total; ++next) {
        if (m_cancel || next >= submitted) break;
        if (next > 0 && run.deadline.hasExpired()) break;
        const QString& source = files[next];
        const QString name = QFileInfo(source).fileName();
        submitUpTo(next + 1 + lookAhead);
        if (!prepared[next].isFinished()) {
            Q_EMIT progress(threads > 1 ? tr("Converting %1 (%2 songs at a time)").arg(name).arg(threads)
                                        : tr("Converting %1").arg(name),
                            next, total);
        }
        PreparedFile p = prepared[next].result();
        if (m_cancel) break;
        const quint64 replacementId = replacementIds.value(next);
        Itdb_Track* replacement = replacementId ? trackById(replacementId) : nullptr;
        Q_EMIT progress(replacementId ? tr("Replacing %1").arg(name) : tr("Adding %1").arg(name), next, total);
        if (replacementId && m_cancel) break;
        if (replacementId && !replacement) {
            result->warnings << tr("%1: the iPod song to replace is missing").arg(name);
            if (p.temporaryCopy) QFile::remove(p.fileToCopy);
            continue;
        }
        if (!p.error.isEmpty()) {
            result->warnings << tr("%1: %2").arg(name, p.error);
            continue;
        }
        if (const auto* match = p.identity ? existing.find(*p.identity) : nullptr) {
            run.existingByFile[next] = match->id;
            if (p.temporaryCopy) QFile::remove(p.fileToCopy);
            continue;
        }
        // A cached conversion can be trimmed away while it waits: convert again.
        if (!QFileInfo::exists(p.fileToCopy)) {
            if (p.conversion.target == AudioTarget::Copy) {
                result->warnings << tr("%1: the source file is missing").arg(name);
                continue;
            }
            QString error;
            bool fromCache = false;
            p.fileToCopy = ConversionCache::convert(source, p.conversion, p.sourceSampleRate,
                                                   0, workPath, &p.temporaryCopy, &fromCache, &error, &m_cancel);
            if (m_cancel) break;
            if (p.fileToCopy.isEmpty()) {
                result->warnings << tr("%1: %2").arg(name, error);
                continue;
            }
        }

        const qint64 size = QFileInfo(p.fileToCopy).size();
        QStorageInfo storage(m_mountPoint);
        storage.refresh();
        if (storage.bytesAvailable() < size + kTransferFreeSpaceMargin) {
            result->warnings << tr("%1: not enough free space on the iPod").arg(name);
            if (p.temporaryCopy) QFile::remove(p.fileToCopy);
            run.outOfSpace = true;
            ++next;
            break;
        }

        if (replacement && m_cancel) {
            if (p.temporaryCopy) QFile::remove(p.fileToCopy);
            break;
        }
        const QString& mediaName = p.conversion.target == AudioTarget::Copy ? p.copyName : p.fileToCopy;
        Itdb_Track* t = newTrack(p.tags, mediaName, size);

        itdb_track_add(m_db, t, -1);
        GError* gerror = nullptr;
        if (!copyToIpod(t, p.fileToCopy, mediaName, &gerror)) {
            result->warnings << tr("%1: copy failed (%2)").arg(name, errorText(gerror, "unknown error"));
            itdb_track_remove(t);
            if (p.temporaryCopy) QFile::remove(p.fileToCopy);
            continue;
        }
        const QString copiedFile = trackFilename(t);
        if (replacement && m_cancel) {
            removeMediaFile(copiedFile, result);
            itdb_track_remove(t);
            if (p.temporaryCopy) QFile::remove(p.fileToCopy);
            break;
        }
        run.copiedFiles.append(copiedFile);
        if (replacement) {
            // Keep the existing track and its playlist memberships until the new copy is ready.
            const QString oldFile = trackFilename(replacement);
            if (!oldFile.isEmpty()) run.retiredFiles.append(oldFile);
            setMediaFields(replacement, p.tags, mediaName, t->size);
            std::swap(replacement->ipod_path, t->ipod_path);
            replacement->filetype_marker = t->filetype_marker;
            replacement->samplerate2 = t->samplerate2;
            replacement->unk126 = t->unk126;
            replacement->unk144 = t->unk144;
            replacement->transferred = t->transferred;
            itdb_track_remove(t);
            t = replacement;
            clearString(&t->sort_title);
            clearString(&t->sort_artist);
            clearString(&t->sort_albumartist);
            clearString(&t->sort_album);
            clearString(&t->sort_composer);
            itdb_track_remove_thumbnails(t);
        } else {
            itdb_playlist_add_track(mpl, t, -1);
            m_tracks.insert(t->dbid, t);
            if (p.identity) existing.add(*p.identity, t->dbid);
            added.append(t->dbid);
        }
        if (options.setSoundCheck) {
            auto gain = volumeGains.value(next);
            if (!gain) gain = p.tags.volumeGainDb;
            if (const auto value = soundCheckValue(gain)) t->soundcheck = value;
        }
        if (!p.tags.artwork.isEmpty() &&
            !itdb_track_set_thumbnails_from_data(t, reinterpret_cast<const guchar*>(p.tags.artwork.constData()),
                                                 static_cast<gsize>(p.tags.artwork.size())) && replacement)
            result->warnings << tr("%1: could not set artwork").arg(name);
        if (p.temporaryCopy) QFile::remove(p.fileToCopy);
        run.idsByFile[next] = t->dbid;
        run.losslessAacBitrates[next] = p.conversion.losslessAacBitrateKbps;
    }
    run.processed = next;

    // Stopped early: wait for conversions already started and remove their
    // temporary files (cached ones stay in the cache).
    for (int i = next; i < submitted; ++i) {
        const PreparedFile p = prepared[i].result();
        if (p.temporaryCopy) QFile::remove(p.fileToCopy);
    }
    return added;
}

bool DeviceSession::writeDatabase(ChangeResult* result, const QStringList& copiedFiles,
                                  const QStringList& retiredFiles) {
    Q_EMIT progress(tr("Writing the iPod database…"), 0, 0);
    GError* error = nullptr;
    if (itdb_write(m_db, &error)) {
        for (const QString& path : retiredFiles) removeMediaFile(path, result);
        finishShuffleWrite(result);
        return true;
    }
    m_pendingVoiceOver.reset();
    result->ok = false;
    result->message = tr("Writing the database failed: %1\nA backup from just before this change is in %2.")
                          .arg(errorText(error, "unknown error"), QDir::toNativeSeparators(result->backupPath));
    // Reload what is actually on the device.
    const QString mp = m_mountPoint;
    open(mp);
    // libgpod can report an error after writing the database. Keep any copies
    // the reloaded database already references.
    QSet<QString> referenced;
    if (!copiedFiles.isEmpty()) {
        for (Itdb_Track* track : std::as_const(m_tracks)) {
            const QString path = trackFilename(track);
            if (!path.isEmpty()) referenced.insert(fileKey(path));
        }
        for (const QString& path : copiedFiles)
            if (!referenced.contains(fileKey(path))) removeMediaFile(path, result);
    }
    return false;
}

void DeviceSession::finishShuffleWrite(ChangeResult* result) {
    const std::optional<bool> pending = std::exchange(m_pendingVoiceOver, std::nullopt);
    if (!m_snapshot || m_snapshot->device.shuffleGeneration < 3) return;
    QString error;
    if (pending && !ShuffleDatabase::setVoiceOver(m_mountPoint, *pending, &error))
        result->warnings << tr("Could not change VoiceOver: %1").arg(error);
    if (!ShuffleDatabase::voiceOver(m_mountPoint).value_or(false)) return;

    QList<ShuffleDatabase::Spoken> tracks;
    for (GList* it = m_db->tracks; it; it = it->next) {
        const auto* t = static_cast<const Itdb_Track*>(it->data);
        tracks.append({t->dbid, ShuffleDatabase::trackAnnouncement(fromUtf8(t->title), fromUtf8(t->artist),
                                                                   tr("Unknown song"))});
    }
    // The shuffle announces the master playlist ("All Songs") itself, and
    // skips empty playlists.
    QList<ShuffleDatabase::Spoken> playlists;
    for (GList* it = m_db->playlists; it; it = it->next) {
        const auto* pl = static_cast<const Itdb_Playlist*>(it->data);
        if (itdb_playlist_is_mpl(const_cast<Itdb_Playlist*>(pl)) || !pl->members) continue;
        playlists.append({pl->id, fromUtf8(pl->name)});
    }

    std::unique_ptr<SpeechSynthesizer> speech;  // only started when something needs saying
    const auto synthesize = [&speech](const QString& text, const QString& path, QString* why) {
        if (!speech) speech = std::make_unique<SpeechSynthesizer>();
        return speech->speakToFile(text, path, why);
    };
    const auto spoken = ShuffleDatabase::updateSpeakable(
        m_mountPoint, tracks, playlists, synthesize,
        [this](int done, int total) { Q_EMIT progress(tr("Recording VoiceOver names…"), done, total); }, &m_cancel);
    if (!spoken.errors.isEmpty()) {
        result->warnings << tr("VoiceOver could not record %1: %2")
                                .arg(plural(static_cast<int>(spoken.errors.size()), "name", "names"),
                                     spoken.errors.first());
    }
}

void DeviceSession::sync(const SyncJob& job) {
    ChangeResult result;
    m_cancel = false;
    if (!m_db || !m_snapshot || job.deviceKey != m_snapshot->device.backupKey) {
        result.message = tr("The iPod to sync is no longer open.");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    if (!m_snapshot->device.canWrite) {
        result.message = m_snapshot->device.writeBlocker;
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    Q_EMIT progress(tr("Backing up the iPod database…"), 0, 0);
    if (!job.isEmpty() && !backupBeforeWrite(tr("Before sync"), &result)) {
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    auto failed = [&] { Q_EMIT changesApplied(result, m_snapshot); };

    // 1. Removals first, to make room; written straight away.
    QStringList retiredFiles;
    const int removed = deleteTracks(job.removeTracks, retiredFiles);
    if (removed > 0 && !writeDatabase(&result, {}, retiredFiles)) return failed();
    if (!job.removeTracks.isEmpty()) Q_EMIT syncSaved(job.deviceKey, {}, job.removeTracks);

    // 2. Tags and stats, written with the first batch of additions.
    QSet<quint64> artworkUpdated;
    const int edited = m_cancel ? 0 : editTracks(job.edits, &result, &artworkUpdated);
    bool unsaved = edited > 0;
    QList<SyncLink> savedLinks;
    if (unsaved) {
        for (SyncLink link : job.statsLinks) {
            const Itdb_Track* track = trackById(link.ipodTrackId);
            if (!track) continue;
            link.playCount = static_cast<int>(track->playcount);
            link.skipCount = static_cast<int>(track->skipcount);
            link.rating = static_cast<int>(track->rating / ITDB_RATING_STEP);
            if (artworkUpdated.contains(link.ipodTrackId)) link.artworkChanged = false;
            savedLinks.append(link);
        }
    }

    // 3. Replace changed files and add new songs in batches.
    int added = 0;
    int replaced = 0;
    auto tracksByLibrary = job.ipodTracksByLibrary;
    bool outOfSpace = false;
    const int replacementCount = static_cast<int>(job.replacements.size());
    const int total = replacementCount + static_cast<int>(job.additions.size());
    const int batchSize = std::max(1, job.batchSize);
    for (int start = 0; start < total && !m_cancel && !outOfSpace;) {
        QStringList files;
        QList<quint64> replacementIds;
        QList<std::optional<double>> volumeGains;
        for (int i = start; i < total && i - start < batchSize; ++i) {
            if (i < replacementCount) {
                const auto& replacement = job.replacements[i];
                files.append(replacement.path);
                replacementIds.append(replacement.link.ipodTrackId);
                volumeGains.append(replacement.volumeGainDb);
            } else {
                const auto& addition = job.additions[i - replacementCount];
                files.append(addition.path);
                volumeGains.append(addition.volumeGainDb);
            }
        }
        AddRun run;
        run.deadline = QDeadlineTimer(std::max<qint64>(1, job.batchMs));
        addFiles(files, job.options, &result, run, replacementIds, volumeGains);
        QList<SyncLink> linked;
        for (int i = 0; i < run.processed; ++i) {
            if (run.idsByFile[i] == 0) continue;
            const int index = start + i;
            if (index < replacementCount) {
                SyncLink link = job.replacements[index].link;
                link.losslessAacBitrateKbps = run.losslessAacBitrates[i];
                linked.append(link);
                tracksByLibrary.insert(link.libraryTrackId, link.ipodTrackId);
                ++replaced;
                continue;
            }
            const SyncAddition& a = job.additions[index - replacementCount];
            ++added;
            if (auto* track = trackById(run.idsByFile[i])) {
                track->playcount = track->playcount2 = a.playCount;
                track->skipcount = a.skipCount;
                track->rating = a.rating * ITDB_RATING_STEP;
                if (a.added.isValid()) track->time_added = a.added.toSecsSinceEpoch();
                if (a.lastPlayed.isValid()) track->time_played = a.lastPlayed.toSecsSinceEpoch();
                if (a.lastSkipped.isValid()) track->last_skipped = a.lastSkipped.toSecsSinceEpoch();
            }
            linked.append({run.idsByFile[i], a.libraryTrackId, a.sourceSize, a.sourceModifiedMs,
                           a.playCount, a.skipCount, a.rating, false, run.losslessAacBitrates[i]});
            tracksByLibrary.insert(a.libraryTrackId, run.idsByFile[i]);
        }
        outOfSpace = run.outOfSpace;
        if (!linked.isEmpty() || unsaved) {
            if (!writeDatabase(&result, run.copiedFiles, run.retiredFiles)) return failed();
            unsaved = false;
            linked.append(savedLinks);
            savedLinks.clear();
            Q_EMIT syncSaved(job.deviceKey, linked, {});
        }
        if (run.processed == 0) break;  // stopped before the first song
        start += run.processed;
    }
    if (unsaved) {
        if (!writeDatabase(&result)) return failed();
        if (!savedLinks.isEmpty()) Q_EMIT syncSaved(job.deviceKey, savedLinks, {});
    }

    // Resolve playlist members after additions have been saved. A stopped
    // sync leaves this phase for the next run.
    int playlistsChanged = 0;
    if (!m_cancel && !outOfSpace) {
        auto playlistLinks = job.retainedPlaylists;
        QHash<quint64, quint64> playlistsByLibrary;
        for (const auto& link : playlistLinks) playlistsByLibrary.insert(link.libraryPlaylistId, link.ipodPlaylistId);
        using Kind = SyncPlaylistChange::Kind;
        QList<QPair<const SyncPlaylistChange*, Itdb_Playlist*>> pending;
        for (const auto& change : job.playlists) {
            auto link = change.link;
            auto* current = link.ipodPlaylistId ? itdb_playlist_by_id(m_db, link.ipodPlaylistId) : nullptr;
            if (change.kind != Kind::Create &&
                (!current || itdb_playlist_is_mpl(current) || itdb_playlist_is_podcasts(current)))
                continue;
            if (change.kind == Kind::Remove) {
                itdb_playlist_remove(current);
            } else {
                if (change.kind == Kind::Create) {
                    current = itdb_playlist_new(change.name.toUtf8().constData(), change.rules.has_value());
                    itdb_playlist_add(m_db, current, -1);
                    link.ipodPlaylistId = current->id;
                }
                playlistLinks.append(link);
                playlistsByLibrary.insert(link.libraryPlaylistId, link.ipodPlaylistId);
                pending.append({&change, current});
            }
            ++playlistsChanged;
        }

        // Create every target before replacing library IDs with iPod IDs.
        bool refreshSmart = false;
        for (const auto& [change, current] : std::as_const(pending)) {
            setString(&current->name, change->name);
            auto rules = change->rules;
            if (rules) {
                bool resolved = true;
                for (auto& rule : rules->rules) {
                    if (rule.field != SmartField::Playlist) continue;
                    const auto id = playlistsByLibrary.value(quint64(rule.value));
                    if (!id) resolved = false;
                    rule.value = static_cast<qint64>(id);
                }
                if (resolved && writeSmartPlaylist(*current, *rules)) {
                    refreshSmart = true;
                    continue;
                }
                result.warnings << tr("%1 was saved as a regular playlist because its rules could not be written")
                                       .arg(change->name);
            }
            while (current->splrules.rules)
                itdb_splr_remove(current, static_cast<Itdb_SPLRule*>(current->splrules.rules->data));
            current->is_spl = FALSE;
            g_list_free(current->members);
            current->members = nullptr;
            current->num = 0;
            current->sortorder = ITDB_PSO_MANUAL;
            for (quint64 libraryId : change->libraryTrackIds)
                if (auto* track = trackById(tracksByLibrary.value(libraryId))) itdb_playlist_add_track(current, track, -1);
        }

        const bool tracksChanged = added || replaced || edited || removed;
        if (tracksChanged || playlistsChanged) {
            QHash<quint64, Itdb_Playlist*> managedSmart;
            for (const auto& link : std::as_const(playlistLinks)) {
                auto* playlist = itdb_playlist_by_id(m_db, link.ipodPlaylistId);
                if (playlist && playlist->is_spl) managedSmart.insert(link.ipodPlaylistId, playlist);
            }
            if (refreshSmart || !managedSmart.isEmpty()) {
                // Keep the saved membership of smart playlists whose rules
                // libgpod cannot safely evaluate through our supported model.
                QList<Itdb_Playlist*> unsupported;
                for (GList* item = m_db->playlists; item; item = item->next) {
                    auto* playlist = static_cast<Itdb_Playlist*>(item->data);
                    if (playlist->is_spl && !readSmartPlaylist(*playlist)) {
                        unsupported.append(playlist);
                        playlist->is_spl = FALSE;
                    }
                }
                itdb_spl_update_all(m_db);
                for (auto* playlist : unsupported) playlist->is_spl = TRUE;
                // The libgpod bulk update visits playlists in sidebar order.
                // Finish in dependency order so each rule sees current membership.
                QSet<quint64> visited;
                const auto update = [&](auto&& self, quint64 id) -> void {
                    auto* playlist = managedSmart.value(id);
                    if (!playlist || visited.contains(id)) return;
                    visited.insert(id);
                    for (const GList* item = playlist->splrules.rules; item; item = item->next) {
                        const auto* rule = static_cast<const Itdb_SPLRule*>(item->data);
                        if (rule->field == ITDB_SPLFIELD_PLAYLIST) self(self, rule->fromvalue);
                    }
                    itdb_spl_update(playlist);
                };
                for (auto id : managedSmart.keys()) update(update, id);
                refreshSmart = true;
            }
        }
        if ((playlistsChanged || refreshSmart) && !writeDatabase(&result)) return failed();
        Q_EMIT syncFinished(job.deviceKey, playlistLinks);
    }

    QStringList summary;
    if (added) summary << tr("%1 added").arg(plural(added, "song", "songs"));
    if (replaced) summary << tr("%1 replaced").arg(plural(replaced, "song", "songs"));
    if (edited) summary << tr("%1 updated").arg(plural(edited, "song", "songs"));
    if (removed) summary << tr("%1 removed").arg(plural(removed, "song", "songs"));
    if (playlistsChanged) summary << tr("playlists updated");
    if (outOfSpace) summary << tr("stopped: the iPod is full");
    else if (m_cancel) summary << tr("stopped before finishing");
    result.ok = true;
    result.message = summary.isEmpty() ? tr("The iPod is already in sync") : tr("Synced: %1").arg(summary.join(QStringLiteral(", ")));
    if (removed || edited || added || replaced || playlistsChanged) {
        publish();
        BackupManager::refreshBaseline(m_mountPoint, m_snapshot->device.backupKey);
    }
    Q_EMIT changesApplied(result, m_snapshot);
}

QList<quint64> DeviceSession::changePlaylists(const QList<PlaylistChange>& changes, ChangeResult* result) {
    auto find = [this](quint64 id) -> Itdb_Playlist* {
        Itdb_Playlist* pl = itdb_playlist_by_id(m_db, id);
        // Never touch the master playlist or the podcasts list through this path.
        return pl && !itdb_playlist_is_mpl(pl) && !itdb_playlist_is_podcasts(pl) ? pl : nullptr;
    };

    QList<quint64> created;
    for (const PlaylistChange& change : changes) {
        switch (change.kind) {
            case PlaylistChange::Kind::Create: {
                Itdb_Playlist* pl = itdb_playlist_new(change.name.toUtf8().constData(), change.rules.has_value());
                if (change.rules && !writeSmartPlaylist(*pl, *change.rules)) {
                    itdb_playlist_free(pl);
                    result->warnings << tr("Smart playlist rules could not be written");
                    created.append(0);
                    break;
                }
                itdb_playlist_add(m_db, pl, -1);
                created.append(pl->id);
                if (change.rules) {
                    itdb_spl_update(pl);
                    break;
                }
                for (quint64 id : change.trackIds) {
                    if (Itdb_Track* t = trackById(id)) itdb_playlist_add_track(pl, t, -1);
                }
                break;
            }
            case PlaylistChange::Kind::SetRules:
                if (Itdb_Playlist* pl = find(change.playlistId);
                    pl && pl->is_spl && readSmartPlaylist(*pl) && change.rules && writeSmartPlaylist(*pl, *change.rules)) {
                    if (!change.name.trimmed().isEmpty()) setString(&pl->name, change.name);
                    itdb_spl_update(pl);
                } else {
                    result->warnings << tr("Smart playlist rules could not be written");
                }
                break;
            case PlaylistChange::Kind::Rename:
                if (Itdb_Playlist* pl = find(change.playlistId)) setString(&pl->name, change.name);
                break;
            case PlaylistChange::Kind::Delete:
                if (Itdb_Playlist* pl = find(change.playlistId)) itdb_playlist_remove(pl);
                break;
            case PlaylistChange::Kind::AddTracks:
                if (Itdb_Playlist* pl = find(change.playlistId)) {
                    if (pl->is_spl) {
                        result->warnings << tr("Songs cannot be added to a smart playlist.");
                        break;
                    }
                    for (quint64 id : change.trackIds) {
                        if (Itdb_Track* t = trackById(id)) itdb_playlist_add_track(pl, t, -1);
                    }
                }
                break;
            case PlaylistChange::Kind::RemoveTracks:
                if (Itdb_Playlist* pl = find(change.playlistId)) {
                    if (pl->is_spl) {
                        result->warnings << tr("Songs cannot be removed from a smart playlist.");
                        break;
                    }
                    if (change.trackPositions.isEmpty()) {
                        for (quint64 id : change.trackIds) {
                            if (Itdb_Track* t = trackById(id)) itdb_playlist_remove_track(pl, t);
                        }
                    } else {
                        int position = 0;
                        for (GList* member = pl->members; member; ++position) {
                            GList* next = member->next;
                            if (change.trackPositions.contains(position))
                                pl->members = g_list_delete_link(pl->members, member);
                            member = next;
                        }
                    }
                }
                break;
        }
    }
    return created;
}

// --- Rebuilding the database ----------------------------------------------------

void DeviceSession::scanForRebuild(const QString& mountPoint) {
    RebuildPlan plan;
    plan.mountPoint = mountPoint;
    const bool haveDb = m_db && m_snapshot && QDir(m_mountPoint) == QDir(mountPoint);
    Q_EMIT progress(tr("Looking at the music files on the iPod…"), 0, 0);

    if (haveDb) {
        if (!m_snapshot->device.canWrite) plan.blocker = m_snapshot->device.writeBlocker;
    } else {
        QHash<QString, QString> extended;
        QString error;
        if (Itdb_iTunesDB* db = IpodDatabase::open(mountPoint, &extended, &error)) {
            IpodDatabase::close(db);
            plan.blocker = tr("The iPod's database can be read now. Reload the iPod (Device → Reload) and try again.");
            Q_EMIT rebuildScanned(plan);
            return;
        }
        plan.fromScratch = true;
        plan.readError = error;
        // Check that a new database could be written (model, checksum).
        QString createError;
        Itdb_iTunesDB* fresh = IpodDatabase::createEmpty(mountPoint, tr("iPod"), &extended, &createError);
        if (!fresh) {
            plan.blocker = tr("The iPod's device information could not be read: %1").arg(createError);
        } else {
            const DeviceInfo info = IpodDatabase::buildSnapshot(fresh, mountPoint, extended).device;
            IpodDatabase::close(fresh);
            if (!info.canWrite) plan.blocker = info.writeBlocker;
        }
    }
    if (!plan.blocker.isEmpty()) {
        Q_EMIT rebuildScanned(plan);
        return;
    }

    QSet<QString> known;
    if (haveDb) {
        for (GList* it = m_db->tracks; it; it = it->next) {
            ++plan.tracksInDatabase;
            if (gchar* file = itdb_filename_on_ipod(static_cast<Itdb_Track*>(it->data))) {
                known.insert(fileKey(fromUtf8(file)));
                g_free(file);
            } else {
                ++plan.missingFiles;
            }
        }
    }
    const QStringList files = mediaFilesOnIpod(mountPoint);
    plan.filesOnIpod = static_cast<int>(files.size());
    QStringList unlisted;
    for (const QString& file : files) {
        if (!known.contains(fileKey(file))) unlisted << file;
    }

    // Sort out copies of songs that are already in the database (or of
    // another unlisted file), so they aren't added twice.
    SongIndex songs;
    if (haveDb) {
        for (const Track& t : m_snapshot->tracks) {
            if (!t.missing) songs.add(DuplicateTrackIdentity(t));
        }
    }
    const QDir root(mountPoint);
    for (int i = 0; i < unlisted.size(); ++i) {
        const QString& file = unlisted[i];
        Q_EMIT progress(tr("Reading %1").arg(QDir::toNativeSeparators(root.relativeFilePath(file))), i,
                        static_cast<int>(unlisted.size()));
        AudioTags tags;
        if (TagReader::read(file, &tags)) {
            const auto identity = songIdentity(tags);
            if (songs.find(identity)) {
                plan.copies << file;
                plan.copiesBytes += QFileInfo(file).size();
                continue;
            }
            songs.add(identity);
        }
        plan.filesToAdd << file;
    }
    // No files at all usually means the folder could not be read, not that
    // every song is gone: never empty the database because of that.
    if (files.isEmpty() && (plan.fromScratch || plan.tracksInDatabase > 0)) {
        plan.blocker = tr("No music files were found on the iPod, so there is nothing to rebuild the database from.");
    }
    Q_EMIT rebuildScanned(plan);
}

void DeviceSession::rebuildDatabase(const RebuildPlan& plan) {
    ChangeResult result;
    m_cancel = false;
    const bool haveDb = m_db && m_snapshot && QDir(m_mountPoint) == QDir(plan.mountPoint);
    if (!plan.fromScratch && !haveDb) {
        result.message = tr("The iPod is no longer open. Nothing was changed.");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    // Gives up, leaving the iPod as it was.
    auto fail = [&](const QString& message) {
        result.ok = false;
        result.message = message;
        if (plan.fromScratch) close();
        Q_EMIT changesApplied(result, plan.fromScratch ? SnapshotPtr() : m_snapshot);
    };

    if (plan.fromScratch) {
        close();
        QString error;
        m_db = IpodDatabase::createEmpty(plan.mountPoint, tr("iPod"), &m_extended, &error);
        if (!m_db) return fail(tr("The iPod's device information could not be read: %1").arg(error));
        m_mountPoint = plan.mountPoint;
        publish();
        // Keep the iPod's name: mamPod's backups of this iPod record it.
        if (const QString serial = m_snapshot->device.serial; !serial.isEmpty()) {
            for (const BackupInfo& backup : BackupManager::list(serial)) {
                if (backup.deviceName.isEmpty()) continue;
                setString(&itdb_playlist_mpl(m_db)->name, backup.deviceName);
                publish();
                break;
            }
        }
    }
    if (!m_snapshot->device.canWrite) return fail(m_snapshot->device.writeBlocker);

    Q_EMIT progress(tr("Backing up the iPod database…"), 0, 0);
    if (!backupBeforeWrite(tr("Before rebuilding the database"), &result)) return fail(result.message);

    const int removed = plan.fromScratch ? 0 : removeTracksWithoutFiles();
    const int added = addFilesInPlace(plan.filesToAdd, &result);

    // Leftover copies: only files the database still doesn't list.
    int deletedCopies = 0;
    qint64 freed = 0;
    if (plan.deleteCopies && !m_cancel) {
        QSet<QString> listed;
        for (GList* it = m_db->tracks; it; it = it->next) {
            if (gchar* file = itdb_filename_on_ipod(static_cast<Itdb_Track*>(it->data))) {
                listed.insert(fileKey(fromUtf8(file)));
                g_free(file);
            }
        }
        for (const QString& copy : plan.copies) {
            if (listed.contains(fileKey(copy))) continue;
            const qint64 size = QFileInfo(copy).size();
            if (QFile::remove(copy)) {
                ++deletedCopies;
                freed += size;
            } else {
                result.warnings << tr("Could not delete the leftover copy %1").arg(QDir::toNativeSeparators(copy));
            }
        }
    }

    Q_EMIT progress(tr("Writing the iPod database…"), 0, 0);
    GError* error = nullptr;
    if (!itdb_write(m_db, &error)) {
        const QString message = tr("Writing the database failed: %1\nA backup from just before the rebuild is in %2.")
                                    .arg(errorText(error, "unknown error"), QDir::toNativeSeparators(result.backupPath));
        if (plan.fromScratch) return fail(message);
        result.message = message;
        open(plan.mountPoint);  // reload what is actually on the device
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }
    finishShuffleWrite(&result);

    QStringList summary;
    if (plan.fromScratch) {
        summary << tr("Rebuilt the database with %1").arg(plural(added, "song", "songs"));
    } else {
        if (added) summary << tr("%1 recovered").arg(plural(added, "song", "songs"));
        if (removed) summary << tr("%1 without a file removed").arg(plural(removed, "song", "songs"));
    }
    if (deletedCopies) {
        summary << tr("%1 deleted (%2 freed)")
                       .arg(plural(deletedCopies, "leftover copy", "leftover copies"), QLocale().formattedDataSize(freed));
    }
    if (m_cancel) summary << tr("stopped before finishing");
    result.ok = true;
    result.message = summary.isEmpty() ? tr("No changes were needed") : summary.join(QStringLiteral(", "));

    publish();
    BackupManager::refreshBaseline(m_mountPoint, m_snapshot->device.backupKey);
    Q_EMIT changesApplied(result, m_snapshot);
}

int DeviceSession::removeTracksWithoutFiles() {
    QList<Itdb_Track*> gone;
    for (GList* it = m_db->tracks; it; it = it->next) {
        auto* t = static_cast<Itdb_Track*>(it->data);
        gchar* file = itdb_filename_on_ipod(t);
        if (!file) gone << t;
        g_free(file);
    }
    for (Itdb_Track* t : std::as_const(gone)) {
        for (GList* it = m_db->playlists; it; it = it->next) {
            auto* pl = static_cast<Itdb_Playlist*>(it->data);
            while (itdb_playlist_contains_track(pl, t)) itdb_playlist_remove_track(pl, t);
        }
        m_tracks.remove(t->dbid);
        itdb_track_remove(t);
    }
    return static_cast<int>(gone.size());
}

int DeviceSession::addFilesInPlace(const QStringList& files, ChangeResult* result) {
    // Files the database already lists (in case the plan is out of date).
    QSet<QString> known;
    for (GList* it = m_db->tracks; it; it = it->next) {
        if (gchar* file = itdb_filename_on_ipod(static_cast<Itdb_Track*>(it->data))) {
            known.insert(fileKey(fromUtf8(file)));
            g_free(file);
        }
    }
    Itdb_Playlist* mpl = itdb_playlist_mpl(m_db);
    const QDir root(m_mountPoint);
    int added = 0;
    for (int i = 0; i < files.size(); ++i) {
        if (m_cancel) break;
        const QString& file = files[i];
        const QFileInfo info(file);
        if (!info.exists() || known.contains(fileKey(file))) continue;
        const QString shown = QDir::toNativeSeparators(root.relativeFilePath(file));
        Q_EMIT progress(tr("Recovering %1").arg(shown), i, static_cast<int>(files.size()));

        AudioTags tags;
        if (!TagReader::read(file, &tags)) tags = AudioTags();
        // TagReader also falls back to the file name when there is no title.
        if (tags.title.trimmed().isEmpty() || tags.title == info.completeBaseName()) {
            tags.title = info.completeBaseName();
            result->warnings << tr("%1: the file has no song title, so the song is named after the file").arg(shown);
        }

        Itdb_Track* t = newTrack(tags, file, info.size());
        setString(&t->ipod_path, ipodPathFor(m_mountPoint, file));
        t->transferred = TRUE;
        if (const QDateTime modified = info.lastModified(); modified.isValid()) {
            t->time_added = static_cast<time_t>(modified.toSecsSinceEpoch());
        }
        itdb_track_add(m_db, t, -1);
        itdb_playlist_add_track(mpl, t, -1);
        if (!tags.artwork.isEmpty()) {
            itdb_track_set_thumbnails_from_data(t, reinterpret_cast<const guchar*>(tags.artwork.constData()),
                                                static_cast<gsize>(tags.artwork.size()));
        }
        m_tracks.insert(t->dbid, t);
        known.insert(fileKey(file));
        ++added;
    }
    return added;
}

}  // namespace mampod
