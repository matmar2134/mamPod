#include "device/DeviceSession.h"

#include "device/BackupManager.h"
#include "device/Ejector.h"
#include "device/IpodDatabase.h"
#include "library/Plural.h"
#include "media/TagReader.h"
#include "media/Transcoder.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStorageInfo>
#include <QTemporaryDir>

#include <itdb.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>

#include <ctime>

namespace mampod {
namespace {

constexpr qint64 kFreeSpaceMargin = 64LL * 1024 * 1024;  // never fill the disk completely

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

QString fileTypeFor(const QString& path, const AudioTags& tags) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == u"mp3") return QStringLiteral("MPEG audio file");
    if (suffix == u"wav") return QStringLiteral("WAV audio file");
    if (suffix == u"aif" || suffix == u"aiff") return QStringLiteral("AIFF audio file");
    // M4A holds either AAC or Apple Lossless; lossless has a high bitrate.
    if (tags.bitrateKbps > 400) return QStringLiteral("Apple Lossless audio file");
    return QStringLiteral("AAC audio file");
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

void DeviceSession::requestArtwork(quint64 trackId, int size) {
    Itdb_Track* track = m_db ? trackById(trackId) : nullptr;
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
    Q_EMIT artworkReady(trackId, image);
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

    const int deleted = deleteTracks(changes.deleteTracks, &result);
    const int edited = editTracks(changes.edits, &result);
    const QList<quint64> added = addFiles(changes.addFiles, changes.addOptions, &result);
    lap("changes");

    QList<PlaylistChange> playlistChanges = changes.playlists;
    if (changes.addToPlaylist != 0 && !added.isEmpty()) {
        PlaylistChange add;
        add.kind = PlaylistChange::Kind::AddTracks;
        add.playlistId = changes.addToPlaylist;
        add.trackIds = added;
        playlistChanges.append(add);
    }
    changePlaylists(playlistChanges, &result);
    if (renamed) setString(&master->name, name);

    // Nothing actually changed (e.g. every file was a duplicate): leave the
    // database untouched.
    if (deleted == 0 && edited == 0 && added.isEmpty() && playlistChanges.isEmpty() && !renamed) {
        result.ok = true;
        result.message = tr("No changes were needed");
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }

    Q_EMIT progress(tr("Writing the iPod database…"), 0, 0);
    GError* error = nullptr;
    if (!itdb_write(m_db, &error)) {
        result.ok = false;
        result.message = tr("Writing the database failed: %1\nA backup from just before this change is in %2.")
                             .arg(errorText(error, "unknown error"), QDir::toNativeSeparators(result.backupPath));
        // Reload what is actually on the device.
        const QString mp = m_mountPoint;
        open(mp);
        Q_EMIT changesApplied(result, m_snapshot);
        return;
    }

    lap("write");

    QStringList summary;
    if (renamed) summary << tr("iPod renamed to %1").arg(name);
    if (deleted) summary << tr("%1 deleted").arg(plural(deleted, "song", "songs"));
    if (edited) summary << tr("%1 updated").arg(plural(edited, "song", "songs"));
    if (!changes.addFiles.isEmpty()) summary << tr("%1 added").arg(plural(added.size(), "song", "songs"));
    if (!playlistChanges.isEmpty() && summary.isEmpty()) summary << tr("Playlists updated");
    if (m_cancel) summary << tr("cancelled before finishing");
    result.ok = true;
    result.message = summary.isEmpty() ? tr("No changes") : summary.join(QStringLiteral(", "));

    publish();
    lap("snapshot");

    // Keep a local copy of what was just written (still cached by the OS),
    // so the next backup does not have to read it back over USB.
    BackupManager::refreshBaseline(m_mountPoint, m_snapshot->device.backupKey);
    lap("baseline");
    result.timing = timing.join(QStringLiteral(", "));
    Q_EMIT changesApplied(result, m_snapshot);
}

int DeviceSession::deleteTracks(const QList<quint64>& ids, ChangeResult* result) {
    int deleted = 0;
    for (quint64 id : ids) {
        Itdb_Track* track = trackById(id);
        if (!track) continue;
        Q_EMIT progress(tr("Deleting songs…"), deleted, static_cast<int>(ids.size()));

        gchar* filename = itdb_filename_on_ipod(track);
        for (GList* it = m_db->playlists; it; it = it->next) {
            auto* pl = static_cast<Itdb_Playlist*>(it->data);
            while (itdb_playlist_contains_track(pl, track)) itdb_playlist_remove_track(pl, track);
        }
        m_tracks.remove(id);
        itdb_track_remove(track);
        if (filename) {
            if (g_remove(filename) != 0) {
                result->warnings << tr("Could not delete the file %1").arg(fromUtf8(filename));
            }
            g_free(filename);
        }
        ++deleted;
    }
    return deleted;
}

int DeviceSession::editTracks(const QList<TrackEdit>& edits, ChangeResult* result) {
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
                    case TrackField::Compilation: t->compilation = v.toBool() ? 1 : 0; break;
                }
            }
            if (edit.removeArtwork) itdb_track_remove_thumbnails(t);
            if (!edit.artworkFile.isEmpty()) {
                if (!itdb_track_set_thumbnails(t, edit.artworkFile.toUtf8().constData())) {
                    result->warnings << tr("Could not use %1 as artwork").arg(edit.artworkFile);
                }
            }
            t->time_modified = now;
            touched.insert(id);
        }
    }
    return static_cast<int>(touched.size());
}

QList<quint64> DeviceSession::addFiles(const QStringList& files, const AddOptions& options, ChangeResult* result) {
    QList<quint64> added;
    if (files.isEmpty()) return added;

    QTemporaryDir workDir;
    Itdb_Playlist* mpl = itdb_playlist_mpl(m_db);

    // Existing songs, to skip duplicates.
    QSet<QString> existing;
    if (options.skipDuplicates) {
        for (const Track& t : m_snapshot->tracks) {
            existing.insert(t.artist.toCaseFolded() + u'\x1f' + t.album.toCaseFolded() + u'\x1f' +
                            t.title.toCaseFolded());
        }
    }

    for (int i = 0; i < files.size(); ++i) {
        if (m_cancel) break;
        const QString& source = files[i];
        const QString name = QFileInfo(source).fileName();
        Q_EMIT progress(tr("Adding %1").arg(name), i, static_cast<int>(files.size()));

        if (!Transcoder::isSupportedInput(source)) {
            result->warnings << tr("%1: not an audio format mamPod can add").arg(name);
            continue;
        }
        AudioTags tags;
        QString error;
        if (!TagReader::read(source, &tags, &error)) {
            result->warnings << tr("%1: %2").arg(name, error);
            continue;
        }
        const QString key = tags.artist.toCaseFolded() + u'\x1f' + tags.album.toCaseFolded() + u'\x1f' +
                            tags.title.toCaseFolded();
        if (options.skipDuplicates && existing.contains(key)) {
            result->warnings << tr("%1: already on the iPod (skipped)").arg(name);
            continue;
        }

        // Convert anything the iPod cannot play, including hi-res files.
        QString fileToCopy = source;
        if (!Transcoder::isNativeFormat(source) || tags.sampleRate > 48000) {
            if (!workDir.isValid()) {
                result->warnings << tr("%1: no temporary folder for conversion").arg(name);
                continue;
            }
            Q_EMIT progress(tr("Converting %1").arg(name), i, static_cast<int>(files.size()));
            fileToCopy = Transcoder::convert(source, workDir.path(), options, &error);
            if (fileToCopy.isEmpty()) {
                result->warnings << tr("%1: %2").arg(name, error);
                continue;
            }
            AudioTags converted;
            if (TagReader::read(fileToCopy, &converted)) {
                tags.bitrateKbps = converted.bitrateKbps;
                tags.sampleRate = converted.sampleRate;
                tags.lengthMs = converted.lengthMs;
            }
        }

        const qint64 size = QFileInfo(fileToCopy).size();
        QStorageInfo storage(m_mountPoint);
        storage.refresh();
        if (storage.bytesAvailable() < size + kFreeSpaceMargin) {
            result->warnings << tr("%1: not enough free space on the iPod").arg(name);
            if (fileToCopy != source) QFile::remove(fileToCopy);
            break;
        }

        Itdb_Track* t = itdb_track_new();
        setString(&t->title, tags.title);
        setString(&t->artist, tags.artist);
        setString(&t->albumartist, tags.albumArtist);
        setString(&t->album, tags.album);
        setString(&t->genre, tags.genre);
        setString(&t->composer, tags.composer);
        setString(&t->comment, tags.comment);
        setString(&t->filetype, fileTypeFor(fileToCopy, tags));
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
        t->mediatype = ITDB_MEDIATYPE_AUDIO;
        t->time_added = t->time_modified = std::time(nullptr);

        itdb_track_add(m_db, t, -1);
        GError* gerror = nullptr;
        if (!itdb_cp_track_to_ipod(t, fileToCopy.toUtf8().constData(), &gerror)) {
            result->warnings << tr("%1: copy failed (%2)").arg(name, errorText(gerror, "unknown error"));
            itdb_track_remove(t);
            if (fileToCopy != source) QFile::remove(fileToCopy);
            continue;
        }
        itdb_playlist_add_track(mpl, t, -1);
        if (!tags.artwork.isEmpty()) {
            itdb_track_set_thumbnails_from_data(t, reinterpret_cast<const guchar*>(tags.artwork.constData()),
                                                static_cast<gsize>(tags.artwork.size()));
        }
        if (fileToCopy != source) QFile::remove(fileToCopy);

        m_tracks.insert(t->dbid, t);
        existing.insert(key);
        added.append(t->dbid);
    }
    return added;
}

void DeviceSession::changePlaylists(const QList<PlaylistChange>& changes, ChangeResult* result) {
    auto find = [this](quint64 id) -> Itdb_Playlist* {
        Itdb_Playlist* pl = itdb_playlist_by_id(m_db, id);
        // Never touch the master playlist or the podcasts list through this path.
        return pl && !itdb_playlist_is_mpl(pl) && !itdb_playlist_is_podcasts(pl) ? pl : nullptr;
    };

    for (const PlaylistChange& change : changes) {
        switch (change.kind) {
            case PlaylistChange::Kind::Create: {
                Itdb_Playlist* pl = itdb_playlist_new(change.name.toUtf8().constData(), FALSE);
                itdb_playlist_add(m_db, pl, -1);
                for (quint64 id : change.trackIds) {
                    if (Itdb_Track* t = trackById(id)) itdb_playlist_add_track(pl, t, -1);
                }
                break;
            }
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
                    for (quint64 id : change.trackIds) {
                        if (Itdb_Track* t = trackById(id)) itdb_playlist_remove_track(pl, t);
                    }
                }
                break;
        }
    }
}

}  // namespace mampod
