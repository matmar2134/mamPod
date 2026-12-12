#include "library/LibraryDatabase.h"

#include "library/PlaylistNames.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QAtomicInt>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

#include <algorithm>

namespace mampod {
namespace {

constexpr int kSchemaVersion = 10;
constexpr int kBackupsKept = 5;

QAtomicInt g_connectionCounter;

// Columns read into a Track, in this order (see readTrack()).
const char* const kTrackColumns =
    "id, path, title, artist, album_artist, album, genre, composer, comment, year, track_number, "
    "track_count, disc_number, disc_count, compilation, length_ms, bitrate, sample_rate, file_type, "
    "size, has_artwork, rating, play_count, skip_count, last_played, date_added, missing, modified_ms, "
    "last_skipped, artwork_checked, volume_gain_db, volume_tags_checked";

Track readTrack(const QSqlQuery& q) {
    Track t;
    t.id = q.value(0).toULongLong();
    t.localPath = QDir::toNativeSeparators(q.value(1).toString());
    t.title = q.value(2).toString();
    t.artist = q.value(3).toString();
    t.albumArtist = q.value(4).toString();
    t.album = q.value(5).toString();
    t.genre = q.value(6).toString();
    t.composer = q.value(7).toString();
    t.comment = q.value(8).toString();
    t.year = q.value(9).toInt();
    t.trackNumber = q.value(10).toInt();
    t.trackCount = q.value(11).toInt();
    t.discNumber = q.value(12).toInt();
    t.discCount = q.value(13).toInt();
    t.compilation = q.value(14).toBool();
    t.lengthMs = q.value(15).toLongLong();
    t.bitrateKbps = q.value(16).toInt();
    t.sampleRate = q.value(17).toInt();
    t.fileType = q.value(18).toString();
    t.sizeBytes = q.value(19).toLongLong();
    t.hasArtwork = q.value(20).toBool();
    t.rating = q.value(21).toInt();
    t.playCount = q.value(22).toInt();
    t.skipCount = q.value(23).toInt();
    if (const qint64 ms = q.value(24).toLongLong(); ms > 0) t.lastPlayed = QDateTime::fromMSecsSinceEpoch(ms);
    if (const qint64 ms = q.value(25).toLongLong(); ms > 0) t.added = QDateTime::fromMSecsSinceEpoch(ms);
    t.missing = q.value(26).toBool();
    t.sourceModifiedMs = q.value(27).toLongLong();
    if (const qint64 ms = q.value(28).toLongLong(); ms > 0) t.lastSkipped = QDateTime::fromMSecsSinceEpoch(ms);
    t.mediaType = 0x01;  // audio
    t.artworkChecked = q.value(29).toBool();
    if (!q.isNull(30)) t.volumeGainDb = q.value(30).toDouble();
    t.volumeTagsChecked = q.value(31).toBool();
    return t;
}

QString columnFor(TrackField field) {
    switch (field) {
    case TrackField::Title: return QStringLiteral("title");
    case TrackField::Artist: return QStringLiteral("artist");
    case TrackField::AlbumArtist: return QStringLiteral("album_artist");
    case TrackField::Album: return QStringLiteral("album");
    case TrackField::Genre: return QStringLiteral("genre");
    case TrackField::Composer: return QStringLiteral("composer");
    case TrackField::Comment: return QStringLiteral("comment");
    case TrackField::Year: return QStringLiteral("year");
    case TrackField::TrackNumber: return QStringLiteral("track_number");
    case TrackField::TrackCount: return QStringLiteral("track_count");
    case TrackField::DiscNumber: return QStringLiteral("disc_number");
    case TrackField::DiscCount: return QStringLiteral("disc_count");
    case TrackField::Rating: return QStringLiteral("rating");
    case TrackField::Compilation: return QStringLiteral("compilation");
    case TrackField::PlayCount: return QStringLiteral("play_count");
    case TrackField::SkipCount: return QStringLiteral("skip_count");
    case TrackField::SoundCheck: return {};
    }
    return {};
}

bool isTextField(TrackField field) {
    switch (field) {
    case TrackField::Title:
    case TrackField::Artist:
    case TrackField::AlbumArtist:
    case TrackField::Album:
    case TrackField::Genre:
    case TrackField::Composer:
    case TrackField::Comment: return true;
    default: return false;
    }
}

}  // namespace

LibraryDatabase::LibraryDatabase()
    : m_connection(QStringLiteral("mampod-library-%1").arg(g_connectionCounter.fetchAndAddRelaxed(1))) {}

LibraryDatabase::~LibraryDatabase() {
    {
        QSqlDatabase db = QSqlDatabase::database(m_connection, false);
        if (db.isOpen()) db.close();
    }
    if (QSqlDatabase::contains(m_connection)) QSqlDatabase::removeDatabase(m_connection);
}

QString LibraryDatabase::normalizePath(const QString& path) {
    return QDir::cleanPath(QFileInfo(QDir::fromNativeSeparators(path)).absoluteFilePath());
}

QString LibraryDatabase::pathKey(const QString& path) {
#ifdef _WIN32
    return normalizePath(path).toCaseFolded();
#else
    return normalizePath(path);
#endif
}

QString LibraryDatabase::fileTypeFor(const QString& path, const AudioTags& tags) {
    const QString suffix = tags.detectedSuffix.isEmpty() ? QFileInfo(path).suffix().toLower() : tags.detectedSuffix;
    if (suffix == u"mp3") return QStringLiteral("MPEG audio file");
    if (suffix == u"m4a" || suffix == u"mp4" || suffix == u"m4b" || suffix == u"aac") {
        if (!tags.mp4AudioType.isEmpty()) return tags.mp4AudioType;
        return suffix == u"aac" ? QStringLiteral("AAC audio file") : QStringLiteral("MP4 audio file");
    }
    if (suffix == u"flac") return QStringLiteral("FLAC audio file");
    if (suffix == u"ogg" || suffix == u"oga") return QStringLiteral("Ogg Vorbis audio file");
    if (suffix == u"opus") return QStringLiteral("Opus audio file");
    if (suffix == u"wma") return QStringLiteral("Windows Media audio file");
    if (suffix == u"wav") return QStringLiteral("WAV audio file");
    if (suffix == u"aif" || suffix == u"aiff") return QStringLiteral("AIFF audio file");
    return suffix.toUpper() + QStringLiteral(" audio file");
}

bool LibraryDatabase::exec(const QString& sql) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    if (q.exec(sql)) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::open(const QString& path, QString* error) {
    m_path = path;
    QDir().mkpath(QFileInfo(path).absolutePath());
    const bool existed = QFileInfo::exists(path);
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(path);
    if (!db.open()) {
        if (error) *error = db.lastError().text();
        return false;
    }
    auto fail = [&] {
        if (error) *error = m_lastError;
        return false;
    };
    if (!exec(QStringLiteral("PRAGMA journal_mode=WAL")) || !exec(QStringLiteral("PRAGMA foreign_keys=ON")) ||
        !exec(QStringLiteral("PRAGMA synchronous=NORMAL")))
        return fail();

    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA user_version")) || !q.next()) {
        m_lastError = q.lastError().text();
        return fail();
    }
    const int version = q.value(0).toInt();
    q.finish();  // VACUUM INTO (the backup) refuses to run while a statement is active
    if (version > kSchemaVersion) {
        if (error)
            *error = QStringLiteral("The library was created by a newer version of mamPod. Update mamPod to open it.");
        return false;
    }
    if (version < kSchemaVersion) {
        if (existed && version > 0 && !backupIfDue(true)) return fail();
        if (!migrate(version)) return fail();
    }
    backupIfDue(false);
    return true;
}

bool LibraryDatabase::migrate(int fromVersion) {
    if (!transaction()) return false;
    bool ok = true;
    if (fromVersion < 1) {
        const char* const statements[] = {
            "CREATE TABLE folders ("
            "  id INTEGER PRIMARY KEY,"
            "  path TEXT NOT NULL,"
            "  path_key TEXT NOT NULL UNIQUE)",
            "CREATE TABLE tracks ("
            "  id INTEGER PRIMARY KEY,"
            "  path TEXT NOT NULL,"
            "  path_key TEXT NOT NULL UNIQUE,"
            "  size INTEGER NOT NULL DEFAULT 0,"
            "  modified_ms INTEGER NOT NULL DEFAULT 0,"
            "  missing INTEGER NOT NULL DEFAULT 0,"
            "  title TEXT, artist TEXT, album_artist TEXT, album TEXT, genre TEXT, composer TEXT, comment TEXT,"
            "  year INTEGER NOT NULL DEFAULT 0,"
            "  track_number INTEGER NOT NULL DEFAULT 0, track_count INTEGER NOT NULL DEFAULT 0,"
            "  disc_number INTEGER NOT NULL DEFAULT 0, disc_count INTEGER NOT NULL DEFAULT 0,"
            "  compilation INTEGER NOT NULL DEFAULT 0,"
            "  length_ms INTEGER NOT NULL DEFAULT 0,"
            "  bitrate INTEGER NOT NULL DEFAULT 0,"
            "  sample_rate INTEGER NOT NULL DEFAULT 0,"
            "  file_type TEXT,"
            "  has_artwork INTEGER NOT NULL DEFAULT 0,"
            "  rating INTEGER NOT NULL DEFAULT 0,"
            "  play_count INTEGER NOT NULL DEFAULT 0,"
            "  skip_count INTEGER NOT NULL DEFAULT 0,"
            "  last_played INTEGER NOT NULL DEFAULT 0,"
            "  last_skipped INTEGER NOT NULL DEFAULT 0,"
            "  date_added INTEGER NOT NULL DEFAULT 0)",
            "CREATE TABLE playlists ("
            "  id INTEGER PRIMARY KEY,"
            "  name TEXT NOT NULL,"
            "  kind INTEGER NOT NULL DEFAULT 0,"  // 0 = normal, 1 = smart (stage 5)
            "  rules TEXT,"
            "  position INTEGER NOT NULL DEFAULT 0)",
            "CREATE TABLE playlist_items ("
            "  playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,"
            "  position INTEGER NOT NULL,"
            "  track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE)",
            "CREATE INDEX playlist_items_by_playlist ON playlist_items(playlist_id, position)",
            "CREATE INDEX playlist_items_by_track ON playlist_items(track_id)",
        };
        for (const char* sql : statements) {
            if (!exec(QString::fromLatin1(sql))) {
                ok = false;
                break;
            }
        }
    }
    if (ok && fromVersion < 2) {
        // Sync (stage 2). device_tracks.library_track_id has no foreign key:
        // when a library song is removed the row stays, with NULL, so sync
        // still knows the iPod copy came from the library.
        const char* const statements[] = {
            "CREATE TABLE devices ("
            "  id INTEGER PRIMARY KEY,"
            "  device_key TEXT NOT NULL UNIQUE,"
            "  name TEXT,"
            "  sync_mode INTEGER NOT NULL DEFAULT 0,"
            "  selection TEXT,"
            "  remove_unknown INTEGER NOT NULL DEFAULT 0,"
            "  last_sync INTEGER NOT NULL DEFAULT 0)",
            "CREATE TABLE device_tracks ("
            "  device_id INTEGER NOT NULL REFERENCES devices(id) ON DELETE CASCADE,"
            "  ipod_track_id INTEGER NOT NULL,"
            "  library_track_id INTEGER,"
            "  source_size INTEGER NOT NULL DEFAULT 0,"
            "  source_modified_ms INTEGER NOT NULL DEFAULT 0,"
            "  play_count INTEGER NOT NULL DEFAULT 0,"
            "  skip_count INTEGER NOT NULL DEFAULT 0,"
            "  rating INTEGER NOT NULL DEFAULT 0,"
            "  PRIMARY KEY (device_id, ipod_track_id))",
            "CREATE INDEX device_tracks_by_library ON device_tracks(library_track_id)",
            "CREATE TRIGGER tracks_removed_from_library AFTER DELETE ON tracks BEGIN"
            "  UPDATE device_tracks SET library_track_id = NULL WHERE library_track_id = OLD.id;"
            " END",
        };
        for (const char* sql : statements) {
            if (!exec(QString::fromLatin1(sql))) {
                ok = false;
                break;
            }
        }
    }
    if (ok && fromVersion < 3) {
        ok = exec(QStringLiteral("ALTER TABLE devices ADD COLUMN sync_on_connect INTEGER NOT NULL DEFAULT 0")) &&
             exec(QStringLiteral(
                 "CREATE TABLE device_playlists ("
                 "  device_id INTEGER NOT NULL REFERENCES devices(id) ON DELETE CASCADE,"
                 "  ipod_playlist_id INTEGER NOT NULL,"
                 "  library_playlist_id INTEGER REFERENCES playlists(id) ON DELETE SET NULL,"
                 "  PRIMARY KEY (device_id, ipod_playlist_id),"
                 "  UNIQUE (device_id, library_playlist_id))"));
    }
    if (ok && fromVersion < 4) {
        ok = exec(QStringLiteral("ALTER TABLE playlists ADD COLUMN import_key TEXT")) &&
             exec(QStringLiteral("CREATE UNIQUE INDEX playlists_by_import_key ON playlists(import_key)"));
    }
    if (ok && fromVersion < 5)
        ok = exec(QStringLiteral("CREATE TABLE excluded_paths (path_key TEXT PRIMARY KEY NOT NULL)"));
    if (ok && fromVersion < 6)
        ok = exec(QStringLiteral("ALTER TABLE playlists RENAME COLUMN rules TO rules_json"));
    if (ok && fromVersion < 7)
        ok = exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN artwork_checked INTEGER NOT NULL DEFAULT 0")) &&
             exec(QStringLiteral("ALTER TABLE device_tracks ADD COLUMN artwork_changed INTEGER NOT NULL DEFAULT 0"));
    if (ok && fromVersion < 8) {
        ok = exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN volume_gain_db REAL")) &&
             exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN volume_tags_checked INTEGER NOT NULL DEFAULT 0"));
    }
    if (ok && fromVersion < 9)
        ok = exec(QStringLiteral("ALTER TABLE devices ADD COLUMN convert_lossless_to_aac INTEGER NOT NULL DEFAULT 0")) &&
             exec(QStringLiteral("ALTER TABLE devices ADD COLUMN lossless_aac_bitrate INTEGER NOT NULL DEFAULT 256")) &&
             exec(QStringLiteral("ALTER TABLE device_tracks ADD COLUMN lossless_aac_bitrate INTEGER NOT NULL DEFAULT 0"));
    if (ok && fromVersion < 10)
        ok = exec(QStringLiteral("CREATE TABLE sound_lookup_results ("
                                 "fingerprint BLOB PRIMARY KEY NOT NULL, response BLOB NOT NULL, suggestion BLOB)")) &&
             exec(QStringLiteral("CREATE TABLE sound_lookup_files ("
                                 "path_key TEXT PRIMARY KEY NOT NULL, size INTEGER NOT NULL, modified_ms INTEGER NOT NULL, "
                                 "fingerprint BLOB NOT NULL REFERENCES sound_lookup_results(fingerprint))"));
    if (ok) ok = exec(QStringLiteral("PRAGMA user_version=%1").arg(kSchemaVersion));
    if (!ok) {
        rollback();
        return false;
    }
    return commit();
}

LibraryDatabase::SoundLookup LibraryDatabase::soundLookup(const QString& path, qint64 size, qint64 modifiedMs) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT r.fingerprint, r.response, r.suggestion FROM sound_lookup_files f "
                             "JOIN sound_lookup_results r ON r.fingerprint = f.fingerprint "
                             "WHERE f.path_key = ? AND f.size = ? AND f.modified_ms = ?"));
    q.addBindValue(pathKey(path));
    q.addBindValue(size);
    q.addBindValue(modifiedMs);
    if (q.exec() && q.next())
        return {q.value(0).toByteArray(), q.value(1).toByteArray(), q.value(2).toByteArray()};
    return {};
}

LibraryDatabase::SoundLookup LibraryDatabase::soundLookup(const QByteArray& fingerprint) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT response, suggestion FROM sound_lookup_results WHERE fingerprint = ?"));
    q.addBindValue(fingerprint);
    if (q.exec() && q.next())
        return {fingerprint, q.value(0).toByteArray(), q.value(1).toByteArray()};
    return {};
}

bool LibraryDatabase::saveSoundLookup(const SoundLookup& lookup) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("INSERT INTO sound_lookup_results (fingerprint, response, suggestion) VALUES (?, ?, ?) "
                             "ON CONFLICT(fingerprint) DO UPDATE SET "
                             "suggestion = COALESCE(excluded.suggestion, sound_lookup_results.suggestion)"));
    q.addBindValue(lookup.fingerprint);
    q.addBindValue(lookup.response);
    q.addBindValue(lookup.suggestion);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::linkSoundLookup(const QString& path, qint64 size, qint64 modifiedMs,
                                     const QByteArray& fingerprint) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO sound_lookup_files (path_key, size, modified_ms, fingerprint) "
                             "VALUES (?, ?, ?, ?)"));
    q.addBindValue(pathKey(path));
    q.addBindValue(size);
    q.addBindValue(modifiedMs);
    q.addBindValue(fingerprint);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::backupIfDue(bool force) {
    const QDir dir(QFileInfo(m_path).absolutePath() + QStringLiteral("/library-backups"));
    const QString name = QStringLiteral("library-%1.sqlite").arg(QDate::currentDate().toString(u"yyyyMMdd"));
    if (!force && dir.exists(name)) return true;
    // Nothing to back up in a library that has never had a song.
    {
        QSqlQuery q(QSqlDatabase::database(m_connection));
        if (!force && (!q.exec(QStringLiteral("SELECT EXISTS(SELECT 1 FROM tracks)")) || !q.next() ||
                       !q.value(0).toBool()))
            return true;
    }
    if (!QDir().mkpath(dir.path())) {
        m_lastError = QStringLiteral("Could not create the library backup folder: %1").arg(dir.path());
        return false;
    }
    const QString target = dir.filePath(name);
    QFile::remove(target);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("VACUUM INTO ?"));
    q.addBindValue(QDir::toNativeSeparators(target));
    if (!q.exec()) {
        m_lastError = QStringLiteral("Library backup failed: %1").arg(q.lastError().text());
        qWarning("%s", qPrintable(m_lastError));
        return false;
    }
    QStringList backups = dir.entryList({QStringLiteral("library-*.sqlite")}, QDir::Files, QDir::Name);
    while (backups.size() > kBackupsKept) QFile::remove(dir.filePath(backups.takeFirst()));
    return true;
}

bool LibraryDatabase::transaction() {
    if (QSqlDatabase::database(m_connection).transaction()) return true;
    m_lastError = QSqlDatabase::database(m_connection).lastError().text();
    return false;
}

bool LibraryDatabase::commit() {
    if (QSqlDatabase::database(m_connection).commit()) return true;
    m_lastError = QSqlDatabase::database(m_connection).lastError().text();
    return false;
}

void LibraryDatabase::rollback() {
    QSqlDatabase::database(m_connection).rollback();
}

QStringList LibraryDatabase::folders() const {
    QStringList result;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    if (!q.exec(QStringLiteral("SELECT path FROM folders ORDER BY path_key"))) return result;
    while (q.next()) result << QDir::toNativeSeparators(q.value(0).toString());
    return result;
}

bool LibraryDatabase::addFolder(const QString& folder, QString* error) {
    const QString path = normalizePath(folder);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    if (!transaction()) {
        if (error) *error = m_lastError;
        return false;
    }
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO folders (path, path_key) VALUES (?, ?)"));
    q.addBindValue(path);
    QString prefix = pathKey(path);
    q.addBindValue(prefix);
    bool ok = q.exec();
    if (ok) {
        if (!prefix.endsWith(u'/')) prefix += u'/';
        q.prepare(QStringLiteral("DELETE FROM excluded_paths WHERE substr(path_key, 1, length(?)) = ?"));
        q.addBindValue(prefix);
        q.addBindValue(prefix);
        ok = q.exec();
    }
    if (ok && commit()) return true;
    if (error) *error = ok ? m_lastError : q.lastError().text();
    rollback();
    return false;
}

int LibraryDatabase::removeFolder(const QString& folder, QString* error) {
    const QString key = pathKey(folder);
    QStringList others;
    {
        QSqlQuery q(QSqlDatabase::database(m_connection));
        if (!q.exec(QStringLiteral("SELECT path_key FROM folders"))) {
            if (error) *error = q.lastError().text();
            return -1;
        }
        while (q.next()) {
            if (q.value(0).toString() != key) others << q.value(0).toString();
        }
    }
    auto inside = [](const QString& fileKey, const QString& folderKey) {
        return fileKey.startsWith(folderKey.endsWith(u'/') ? folderKey : folderKey + u'/');
    };
    QList<quint64> remove;
    const auto states = fileStates();
    for (auto it = states.begin(); it != states.end(); ++it) {
        if (!inside(it.key(), key)) continue;
        if (std::any_of(others.begin(), others.end(), [&](const QString& o) { return inside(it.key(), o); }))
            continue;
        remove << it->id;
    }
    if (!transaction()) {
        if (error) *error = m_lastError;
        return -1;
    }
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("DELETE FROM folders WHERE path_key = ?"));
    q.addBindValue(key);
    if (!q.exec() || !removeTracks(remove, true) || !commit()) {
        if (error) *error = q.lastError().isValid() ? q.lastError().text() : m_lastError;
        rollback();
        return -1;
    }
    return static_cast<int>(remove.size());
}

QHash<QString, LibraryDatabase::FileState> LibraryDatabase::fileStates() const {
    QHash<QString, FileState> result;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT id, path, path_key, size, modified_ms, missing, volume_tags_checked FROM tracks"))) {
        m_lastError = q.lastError().text();
        return result;
    }
    while (q.next()) {
        FileState s;
        s.id = q.value(0).toULongLong();
        s.path = q.value(1).toString();
        s.size = q.value(3).toLongLong();
        s.modifiedMs = q.value(4).toLongLong();
        s.missing = q.value(5).toBool();
        s.volumeTagsChecked = q.value(6).toBool();
        result.insert(q.value(2).toString(), s);
    }
    return result;
}

quint64 LibraryDatabase::insertTrack(const QString& path, qint64 size, qint64 modifiedMs, const AudioTags& tags,
                                    qint64 addedMs) {
    const QString clean = normalizePath(path);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "INSERT INTO tracks (path, path_key, size, modified_ms, title, artist, album_artist, album, genre, "
        "composer, comment, year, track_number, track_count, disc_number, disc_count, compilation, length_ms, "
        "bitrate, sample_rate, file_type, has_artwork, date_added, artwork_checked, volume_gain_db, volume_tags_checked) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, ?, 1)"));
    for (const QVariant& v :
         {QVariant(clean), QVariant(pathKey(clean)), QVariant(size), QVariant(modifiedMs), QVariant(tags.title),
          QVariant(tags.artist), QVariant(tags.albumArtist), QVariant(tags.album), QVariant(tags.genre),
          QVariant(tags.composer), QVariant(tags.comment), QVariant(tags.year), QVariant(tags.trackNumber),
          QVariant(tags.trackCount), QVariant(tags.discNumber), QVariant(tags.discCount),
          QVariant(tags.compilation ? 1 : 0), QVariant(tags.lengthMs), QVariant(tags.bitrateKbps),
          QVariant(tags.sampleRate), QVariant(fileTypeFor(clean, tags)), QVariant(tags.artwork.isEmpty() ? 0 : 1),
          QVariant(addedMs > 0 ? addedMs : QDateTime::currentMSecsSinceEpoch()),
          tags.volumeGainDb ? QVariant(*tags.volumeGainDb) : QVariant()})
        q.addBindValue(v);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toULongLong();
}

bool LibraryDatabase::setVolumeGain(quint64 id, std::optional<double> gainDb) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET volume_gain_db = ?, volume_tags_checked = 1 WHERE id = ?"));
    q.addBindValue(gainDb ? QVariant(*gainDb) : QVariant());
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::updateFromFile(quint64 id, qint64 size, qint64 modifiedMs, const AudioTags& tags) {
    const QString path = trackPath(id);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "UPDATE tracks SET size = ?, modified_ms = ?, missing = 0, title = ?, artist = ?, album_artist = ?, "
        "album = ?, genre = ?, composer = ?, comment = ?, year = ?, track_number = ?, track_count = ?, "
        "disc_number = ?, disc_count = ?, compilation = ?, length_ms = ?, bitrate = ?, sample_rate = ?, "
        "file_type = ?, has_artwork = ?, artwork_checked = 1, volume_gain_db = ?, volume_tags_checked = 1 WHERE id = ?"));
    for (const QVariant& v :
         {QVariant(size), QVariant(modifiedMs), QVariant(tags.title), QVariant(tags.artist),
          QVariant(tags.albumArtist), QVariant(tags.album), QVariant(tags.genre), QVariant(tags.composer),
          QVariant(tags.comment), QVariant(tags.year), QVariant(tags.trackNumber), QVariant(tags.trackCount),
          QVariant(tags.discNumber), QVariant(tags.discCount), QVariant(tags.compilation ? 1 : 0),
          QVariant(tags.lengthMs), QVariant(tags.bitrateKbps), QVariant(tags.sampleRate),
          QVariant(fileTypeFor(path, tags)), QVariant(tags.artwork.isEmpty() ? 0 : 1),
          tags.volumeGainDb ? QVariant(*tags.volumeGainDb) : QVariant(), QVariant(id)})
        q.addBindValue(v);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::updateFileState(quint64 id, qint64 size, qint64 modifiedMs) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET size = ?, modified_ms = ?, missing = 0 WHERE id = ?"));
    q.addBindValue(size);
    q.addBindValue(modifiedMs);
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::moveTrackFile(quint64 id, const QString& path, qint64 size, qint64 modifiedMs) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET path = ?, path_key = ?, size = ?, modified_ms = ?, missing = 0 "
                             "WHERE id = ?"));
    q.addBindValue(normalizePath(path));
    q.addBindValue(pathKey(path));
    q.addBindValue(size);
    q.addBindValue(modifiedMs);
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::setMissing(quint64 id, bool missing) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET missing = ? WHERE id = ?"));
    q.addBindValue(missing ? 1 : 0);
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::excludedPaths(QSet<QString>& paths) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    if (!q.exec(QStringLiteral("SELECT path_key FROM excluded_paths"))) {
        m_lastError = q.lastError().text();
        return false;
    }
    while (q.next()) paths.insert(q.value(0).toString());
    return true;
}

bool LibraryDatabase::unexcludePath(const QString& path) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("DELETE FROM excluded_paths WHERE path_key = ?"));
    q.addBindValue(pathKey(path));
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::removeTracks(const QList<quint64>& ids, bool exclude) {
    if (exclude) {
        QSqlQuery excluded(QSqlDatabase::database(m_connection));
        excluded.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO excluded_paths SELECT path_key FROM tracks WHERE id = ?"));
        for (quint64 id : ids) {
            excluded.bindValue(0, id);
            if (excluded.exec()) continue;
            m_lastError = excluded.lastError().text();
            return false;
        }
    }
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("DELETE FROM tracks WHERE id = ?"));
    for (quint64 id : ids) {
        q.addBindValue(id);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            return false;
        }
    }
    return true;
}

bool LibraryDatabase::removeExtraCopies(const QList<DuplicateRemoval>& groups,
                                        const std::function<bool(const QString&)>& trash,
                                        const std::function<bool()>& next, int& removed,
                                        QStringList& failures, QStringList& trashed) {
    if (!transaction()) return false;
    const auto db = QSqlDatabase::database(m_connection);
    const auto run = [&](const QString& sql, quint64 keeper, quint64 extra) {
        QSqlQuery q(db);
        q.prepare(sql);
        q.bindValue(QStringLiteral(":keeper"), keeper);
        q.bindValue(QStringLiteral(":extra"), extra);
        if (q.exec()) return true;
        m_lastError = q.lastError().text();
        return false;
    };

    int count = 0;
    for (const auto& group : groups) {
        QSqlQuery keeper(db);
        keeper.prepare(QStringLiteral("SELECT rating FROM tracks WHERE id = ?"));
        keeper.addBindValue(group.keeper);
        if (!keeper.exec()) {
            m_lastError = keeper.lastError().text();
            rollback();
            return false;
        }
        if (!keeper.next()) continue;
        const bool unrated = keeper.value(0).toInt() == 0;
        keeper.finish();
        bool stopped = false;
        // Accumulate ratings separately so an unrated keeper receives the
        // highest rating across all successfully removed copies.
        for (quint64 extra : group.extras) {
            if (!next()) {
                stopped = true;
                break;
            }
            if (extra == group.keeper) continue;
            const QString path = trackPath(extra);
            if (path.isEmpty()) continue;
            // Stage the merge before trashing the file. A trash failure rolls
            // back this copy's stats and links while preserving earlier work.
            // Deleting the row then drops duplicate playlist entries and clears
            // colliding device links via the existing cascade and trigger.
            const bool staged = exec(QStringLiteral("SAVEPOINT extra_copy")) &&
                run(QStringLiteral(
                    "UPDATE tracks AS k SET (play_count, skip_count, last_played, last_skipped, date_added) = ("
                    " SELECT MAX(k.play_count, e.play_count), MAX(k.skip_count, e.skip_count),"
                    " MAX(k.last_played, e.last_played), MAX(k.last_skipped, e.last_skipped),"
                    " CASE WHEN k.date_added = 0 THEN e.date_added WHEN e.date_added = 0 THEN k.date_added"
                    " ELSE MIN(k.date_added, e.date_added) END FROM tracks e WHERE e.id = :extra)"
                    " WHERE k.id = :keeper"), group.keeper, extra) &&
                run(QStringLiteral(
                    "UPDATE playlist_items AS p SET track_id = :keeper WHERE track_id = :extra"
                    " AND NOT EXISTS (SELECT 1 FROM playlist_items k"
                    " WHERE k.playlist_id = p.playlist_id AND k.track_id = :keeper)"
                    " AND p.rowid = (SELECT e.rowid FROM playlist_items e WHERE e.playlist_id = p.playlist_id"
                    " AND e.track_id = :extra ORDER BY e.position, e.rowid LIMIT 1)"), group.keeper, extra) &&
                run(QStringLiteral(
                    "UPDATE device_tracks AS d SET library_track_id = :keeper WHERE library_track_id = :extra"
                    " AND NOT EXISTS (SELECT 1 FROM device_tracks k"
                    " WHERE k.device_id = d.device_id AND k.library_track_id = :keeper)"
                    " AND d.ipod_track_id = (SELECT MIN(e.ipod_track_id) FROM device_tracks e"
                    " WHERE e.device_id = d.device_id AND e.library_track_id = :extra)"), group.keeper, extra) &&
                (!unrated || run(QStringLiteral(
                    "UPDATE tracks SET rating = MAX(rating, (SELECT rating FROM tracks WHERE id = :extra))"
                    " WHERE id = :keeper"), group.keeper, extra));
            if (!staged) {
                rollback();
                return false;
            }
            if (!trash(path)) {
                failures << QDir::toNativeSeparators(path);
                if (exec(QStringLiteral("ROLLBACK TO extra_copy")) && exec(QStringLiteral("RELEASE extra_copy")))
                    continue;
                rollback();
                return false;
            }
            trashed << QDir::toNativeSeparators(path);
            if (!removeTracks({extra}) || !exec(QStringLiteral("RELEASE extra_copy"))) {
                rollback();
                return false;
            }
            ++count;
        }
        if (stopped) break;
    }
    if (!commit()) {
        rollback();
        return false;
    }
    removed = count;
    return true;
}

bool LibraryDatabase::editTrack(quint64 id, const QHash<TrackField, QVariant>& fields) {
    if (fields.isEmpty()) return true;
    QStringList sets;
    QVariantList values;
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        sets << columnFor(it.key()) + QStringLiteral(" = ?");
        if (isTextField(it.key())) values << it.value().toString().trimmed();
        else if (it.key() == TrackField::Compilation) values << (it.value().toBool() ? 1 : 0);
        else if (it.key() == TrackField::Rating) values << std::clamp(it.value().toInt(), 0, 5);
        else values << std::max(0, it.value().toInt());
    }
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET %1 WHERE id = ?").arg(sets.join(QStringLiteral(", "))));
    for (const QVariant& v : std::as_const(values)) q.addBindValue(v);
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::advanceSyncSources(quint64 id, qint64 oldSize, qint64 oldModifiedMs,
                                         qint64 size, qint64 modifiedMs, bool artworkChanged) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "UPDATE device_tracks SET source_size = ?, source_modified_ms = ?, artwork_changed = artwork_changed OR ? "
        "WHERE library_track_id = ? AND source_size = ? AND source_modified_ms = ?"));
    for (const QVariant& value : {QVariant(size), QVariant(modifiedMs), QVariant(artworkChanged ? 1 : 0),
                                  QVariant(id), QVariant(oldSize), QVariant(oldModifiedMs)})
        q.addBindValue(value);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::setHasArtwork(quint64 id, bool hasArtwork) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET has_artwork = ?, artwork_checked = 1 WHERE id = ?"));
    q.addBindValue(hasArtwork ? 1 : 0);
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

QString LibraryDatabase::trackPath(quint64 id) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT path FROM tracks WHERE id = ?"));
    q.addBindValue(id);
    if (!q.exec() || !q.next()) return {};
    return q.value(0).toString();
}

quint64 LibraryDatabase::createPlaylist(const QString& name, const std::optional<SmartRules>& rules) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "INSERT INTO playlists (name, kind, rules_json, position) "
        "VALUES (?, ?, ?, (SELECT COALESCE(MAX(position), 0) + 1 FROM playlists))"));
    q.addBindValue(name.trimmed());
    q.addBindValue(rules ? 1 : 0);
    q.addBindValue(rules ? QString::fromUtf8(QJsonDocument(smartRulesToJson(*rules)).toJson(QJsonDocument::Compact))
                         : QString{});
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toULongLong();
}

bool LibraryDatabase::isSmartPlaylist(quint64 id) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT kind FROM playlists WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.next() && q.value(0).toInt() == 1;
}

bool LibraryDatabase::setPlaylistRules(quint64 id, const SmartRules& rules, const QString& name) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE playlists SET rules_json = ?, name = COALESCE(NULLIF(?, ''), name) "
                             "WHERE id = ? AND kind = 1"));
    q.addBindValue(QString::fromUtf8(QJsonDocument(smartRulesToJson(rules)).toJson(QJsonDocument::Compact)));
    q.addBindValue(name.trimmed());
    q.addBindValue(id);
    if (q.exec()) return q.numRowsAffected() > 0;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::renamePlaylist(quint64 id, const QString& name) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE playlists SET name = ? WHERE id = ?"));
    q.addBindValue(name.trimmed());
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::deletePlaylist(quint64 id) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("DELETE FROM playlists WHERE id = ?"));
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::playlistExists(quint64 id) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT 1 FROM playlists WHERE id = ?"));
    q.addBindValue(id);
    return q.exec() && q.next();
}

bool LibraryDatabase::addToPlaylist(quint64 id, const QList<quint64>& trackIds, const std::atomic<bool>* cancel) {
    QSqlQuery next(QSqlDatabase::database(m_connection));
    next.prepare(QStringLiteral("SELECT COALESCE(MAX(position), -1) + 1 FROM playlist_items WHERE playlist_id = ?"));
    next.addBindValue(id);
    if (!next.exec() || !next.next()) {
        m_lastError = next.lastError().text();
        return false;
    }
    qint64 position = next.value(0).toLongLong();
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("INSERT INTO playlist_items (playlist_id, position, track_id) VALUES (?, ?, ?)"));
    for (quint64 track : trackIds) {
        if (cancel && *cancel) return false;
        q.addBindValue(id);
        q.addBindValue(position++);
        q.addBindValue(track);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            return false;
        }
    }
    return true;
}

bool LibraryDatabase::replaceImportedPlaylist(const QString& key, const QString& name,
                                              const QList<quint64>& trackIds, bool& created,
                                              const std::atomic<bool>* cancel, const std::optional<SmartRules>& rules,
                                              quint64* playlistId) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT id FROM playlists WHERE import_key = ?"));
    q.addBindValue(key);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    const auto existing = q.next() ? q.value(0).toULongLong() : 0;
    q.finish();
    created = existing == 0;
    // An imported playlist keeps the name it has now, which the user may have
    // changed. A new one doesn't take the name of a playlist that's already there.
    quint64 id = existing;
    if (created) {
        QStringList taken;
        if (!q.exec(QStringLiteral("SELECT name FROM playlists"))) {
            m_lastError = q.lastError().text();
            return false;
        }
        while (q.next()) taken << q.value(0).toString();
        q.finish();
        id = createPlaylist(uniquePlaylistName(name, taken));
    }
    if (!id) return false;

    q.prepare(QStringLiteral("UPDATE playlists SET import_key = ?, kind = ?, rules_json = ? WHERE id = ?"));
    q.addBindValue(key);
    q.addBindValue(rules ? 1 : 0);
    q.addBindValue(rules ? QString::fromUtf8(QJsonDocument(smartRulesToJson(*rules)).toJson(QJsonDocument::Compact))
                         : QString{});
    q.addBindValue(id);
    if (q.exec()) {
        q.prepare(QStringLiteral("DELETE FROM playlist_items WHERE playlist_id = ?"));
        q.addBindValue(id);
        if (q.exec()) {
            if (playlistId) *playlistId = id;
            return rules || addToPlaylist(id, trackIds, cancel);
        }
    }
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::mergeImportedStats(quint64 id, int rating, int plays, int skips, qint64 playedMs,
                                         qint64 addedMs, bool& changed, qint64 skippedMs) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "UPDATE tracks SET rating = CASE WHEN rating = 0 THEN :rating ELSE rating END,"
        " play_count = MAX(play_count, :plays), skip_count = MAX(skip_count, :skips),"
        " last_played = MAX(last_played, :played), last_skipped = MAX(last_skipped, :skipped),"
        " date_added = CASE WHEN :added > 0 AND (date_added = 0 OR date_added > :added)"
        "                   THEN :added ELSE date_added END"
        " WHERE id = :id AND ((rating = 0 AND :rating > 0) OR play_count < :plays OR skip_count < :skips"
        " OR last_played < :played OR last_skipped < :skipped OR (:added > 0 AND (date_added = 0 OR date_added > :added)))"));
    q.bindValue(QStringLiteral(":rating"), rating);
    q.bindValue(QStringLiteral(":plays"), plays);
    q.bindValue(QStringLiteral(":skips"), skips);
    q.bindValue(QStringLiteral(":played"), playedMs);
    q.bindValue(QStringLiteral(":skipped"), skippedMs);
    q.bindValue(QStringLiteral(":added"), addedMs);
    q.bindValue(QStringLiteral(":id"), id);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    changed = q.numRowsAffected() > 0;
    return true;
}

bool LibraryDatabase::removeFromPlaylist(quint64 id, const QList<quint64>& trackIds) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("DELETE FROM playlist_items WHERE playlist_id = ? AND track_id = ?"));
    for (quint64 track : trackIds) {
        q.addBindValue(id);
        q.addBindValue(track);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            return false;
        }
    }
    return true;
}

bool LibraryDatabase::removePlaylistEntries(quint64 id, const QSet<int>& trackPositions) {
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QList<qint64> entries;
    {
        // Stored positions can have gaps after deletions. Count rows in the same order as the snapshot.
        QSqlQuery q(db);
        q.setForwardOnly(true);
        q.prepare(QStringLiteral("SELECT rowid FROM playlist_items WHERE playlist_id = ? ORDER BY position, rowid"));
        q.addBindValue(id);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            return false;
        }
        for (int position = 0; q.next(); ++position) {
            if (trackPositions.contains(position)) entries.append(q.value(0).toLongLong());
        }
        if (q.lastError().isValid()) {
            m_lastError = q.lastError().text();
            return false;
        }
    }

    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM playlist_items WHERE rowid = ?"));
    for (qint64 entry : entries) {
        q.addBindValue(entry);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            return false;
        }
    }
    return true;
}

IpodSnapshot LibraryDatabase::snapshot() const {
    IpodSnapshot s;
    s.device.name = QStringLiteral("Library");
    s.device.isLibrary = true;
    s.device.canWrite = true;
    s.device.supportsArtwork = true;

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QHash<quint64, int> indexById;
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        if (q.exec(QStringLiteral("SELECT %1 FROM tracks ORDER BY id").arg(QLatin1String(kTrackColumns)))) {
            while (q.next()) {
                Track t = readTrack(q);
                indexById.insert(t.id, static_cast<int>(s.tracks.size()));
                s.device.totalBytes += t.sizeBytes;
                s.tracks.append(std::move(t));
            }
        } else {
            m_lastError = q.lastError().text();
        }
    }

    Playlist master;
    master.kind = Playlist::Kind::Master;
    master.name = QStringLiteral("Library");
    master.trackIndexes.resize(s.tracks.size());
    for (int i = 0; i < s.tracks.size(); ++i) master.trackIndexes[i] = i;
    s.playlists.append(std::move(master));

    if (QVector<int> duplicates = findDuplicateTracks(s.tracks); !duplicates.isEmpty()) {
        Playlist dup;
        dup.kind = Playlist::Kind::Duplicates;
        dup.name = QStringLiteral("Possible Duplicates");
        dup.trackIndexes = std::move(duplicates);
        s.playlists.append(std::move(dup));
    }

    QHash<quint64, int> playlistIndex;
    {
        QSqlQuery q(db);
        if (q.exec(QStringLiteral("SELECT id, name, kind, rules_json FROM playlists ORDER BY position, id"))) {
            while (q.next()) {
                Playlist p;
                p.id = q.value(0).toULongLong();
                p.name = q.value(1).toString();
                p.kind = q.value(2).toInt() == 1 ? Playlist::Kind::Smart : Playlist::Kind::Normal;
                if (p.kind == Playlist::Kind::Smart)
                    p.rules = smartRulesFromJson(QJsonDocument::fromJson(q.value(3).toByteArray()).object());
                playlistIndex.insert(p.id, static_cast<int>(s.playlists.size()));
                s.playlists.append(std::move(p));
            }
        }
    }
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        if (q.exec(QStringLiteral("SELECT playlist_id, track_id FROM playlist_items "
                                  "ORDER BY playlist_id, position, rowid"))) {
            while (q.next()) {
                const int p = playlistIndex.value(q.value(0).toULongLong(), -1);
                const int t = indexById.value(q.value(1).toULongLong(), -1);
                if (p >= 0 && t >= 0 && s.playlists[p].isEditable()) s.playlists[p].trackIndexes.append(t);
            }
        }
    }
    evaluateSmartPlaylists(s, QDateTime::currentDateTime());
    return s;
}

// --- Sync ------------------------------------------------------------------

namespace {

// iPod track ids (libgpod dbids) are random unsigned 64-bit numbers; SQLite
// integers are signed. Store the same bits as a signed number.
QVariant toSqlId(quint64 id) {
    return QVariant(static_cast<qint64>(id));
}

quint64 fromSqlId(const QVariant& value) {
    return static_cast<quint64>(value.toLongLong());
}

QByteArray selectionJson(const SyncSettings& settings) {
    QJsonArray playlists;
    for (quint64 id : settings.playlists) playlists.append(QString::number(id));
    QJsonObject o;
    o.insert(QStringLiteral("playlists"), playlists);
    o.insert(QStringLiteral("artists"), QJsonArray::fromStringList(settings.artists));
    o.insert(QStringLiteral("albums"), QJsonArray::fromStringList(settings.albums));
    o.insert(QStringLiteral("genres"), QJsonArray::fromStringList(settings.genres));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

void readSelection(const QByteArray& json, SyncSettings* settings) {
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    for (const QJsonValue& v : o.value(QStringLiteral("playlists")).toArray())
        settings->playlists.append(v.toString().toULongLong());
    auto strings = [&](const char* key) {
        QStringList list;
        for (const QJsonValue& v : o.value(QLatin1String(key)).toArray()) list.append(v.toString());
        return list;
    };
    settings->artists = strings("artists");
    settings->albums = strings("albums");
    settings->genres = strings("genres");
}

}  // namespace

qint64 LibraryDatabase::deviceId(const QString& deviceKey, bool create) {
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT id FROM devices WHERE device_key = ?"));
    q.addBindValue(deviceKey);
    if (q.exec() && q.next()) return q.value(0).toLongLong();
    if (!create || deviceKey.isEmpty()) return 0;
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT INTO devices (device_key) VALUES (?)"));
    insert.addBindValue(deviceKey);
    if (!insert.exec()) {
        m_lastError = insert.lastError().text();
        return 0;
    }
    return insert.lastInsertId().toLongLong();
}

bool LibraryDatabase::hasSynced(const QString& deviceKey) const {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT last_sync FROM devices WHERE device_key = ?"));
    q.addBindValue(deviceKey);
    // If reading the history fails, don't offer to take over existing playlists.
    return !q.exec() || (q.next() && q.value(0).toLongLong() != 0);
}

QList<SyncPlaylistLink> LibraryDatabase::syncPlaylistLinks(const QString& deviceKey) const {
    QList<SyncPlaylistLink> links;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "SELECT ipod_playlist_id, library_playlist_id FROM device_playlists "
        "WHERE device_id = (SELECT id FROM devices WHERE device_key = ?) ORDER BY rowid"));
    q.addBindValue(deviceKey);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return links;
    }
    while (q.next()) links.append({fromSqlId(q.value(0)), q.value(1).toULongLong()});
    return links;
}

bool LibraryDatabase::finishSync(const QString& deviceKey, const QList<SyncPlaylistLink>& playlistLinks) {
    const qint64 id = deviceId(deviceKey, true);
    if (!id) return false;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    auto run = [&] {
        if (q.exec()) return true;
        m_lastError = q.lastError().text();
        return false;
    };
    q.prepare(QStringLiteral("DELETE FROM device_playlists WHERE device_id = ?"));
    q.addBindValue(id);
    if (!run()) return false;

    q.prepare(QStringLiteral(
        "INSERT INTO device_playlists (device_id, ipod_playlist_id, library_playlist_id) "
        "VALUES (?, ?, (SELECT id FROM playlists WHERE id = ?))"));
    for (const auto& link : playlistLinks) {
        q.addBindValue(id);
        q.addBindValue(toSqlId(link.ipodPlaylistId));
        q.addBindValue(link.libraryPlaylistId);
        if (!run()) return false;
    }
    q.prepare(QStringLiteral("UPDATE devices SET last_sync = ? WHERE id = ?"));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(id);
    return run();
}

SyncSettings LibraryDatabase::syncSettings(const QString& deviceKey) const {
    SyncSettings settings;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("SELECT sync_mode, selection, remove_unknown, sync_on_connect, "
                             "convert_lossless_to_aac, lossless_aac_bitrate FROM devices WHERE device_key = ?"));
    q.addBindValue(deviceKey);
    if (q.exec() && q.next()) {
        const int mode = q.value(0).toInt();
        if (mode >= int(SyncMode::Manual) && mode <= int(SyncMode::Selected)) settings.mode = SyncMode(mode);
        readSelection(q.value(1).toByteArray(), &settings);
        settings.removeUnknown = q.value(2).toBool();
        settings.syncOnConnect = q.value(3).toBool();
        settings.convertLosslessToAac = q.value(4).toBool();
        settings.losslessAacBitrateKbps = q.value(5).toInt();
    }
    return settings;
}

bool LibraryDatabase::setSyncSettings(const QString& deviceKey, const QString& name, const SyncSettings& settings) {
    const qint64 id = deviceId(deviceKey, true);
    if (!id) return false;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "UPDATE devices SET name = ?, sync_mode = ?, selection = ?, remove_unknown = ?, sync_on_connect = ?, "
        "convert_lossless_to_aac = ?, lossless_aac_bitrate = ? WHERE id = ?"));
    q.addBindValue(name);
    q.addBindValue(int(settings.mode));
    q.addBindValue(QString::fromUtf8(selectionJson(settings)));
    q.addBindValue(settings.removeUnknown ? 1 : 0);
    q.addBindValue(settings.syncOnConnect ? 1 : 0);
    q.addBindValue(settings.convertLosslessToAac ? 1 : 0);
    q.addBindValue(settings.losslessAacBitrateKbps);
    q.addBindValue(id);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}

QList<SyncLink> LibraryDatabase::syncLinks(const QString& deviceKey, QString* error) const {
    QList<SyncLink> links;
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.setForwardOnly(true);
    q.prepare(QStringLiteral(
        "SELECT ipod_track_id, library_track_id, source_size, source_modified_ms, play_count, skip_count, rating, "
        "artwork_changed, lossless_aac_bitrate "
        "FROM device_tracks "
        "WHERE device_id = (SELECT id FROM devices WHERE device_key = ?) ORDER BY rowid"));
    q.addBindValue(deviceKey);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        if (error) *error = m_lastError;
        return links;
    }
    while (q.next()) {
        SyncLink link;
        link.ipodTrackId = fromSqlId(q.value(0));
        link.libraryTrackId = q.value(1).isNull() ? 0 : q.value(1).toULongLong();
        link.sourceSize = q.value(2).toLongLong();
        link.sourceModifiedMs = q.value(3).toLongLong();
        link.playCount = q.value(4).toInt();
        link.skipCount = q.value(5).toInt();
        link.rating = q.value(6).toInt();
        link.artworkChanged = q.value(7).toBool();
        link.losslessAacBitrateKbps = q.value(8).toInt();
        links.append(link);
    }
    return links;
}

bool LibraryDatabase::importDeviceStats(const IpodSnapshot& ipod, StatsImport& result) {
    result = {};
    if (!transaction()) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery read(db), update(db), baseline(db);
    auto fail = [this](const QSqlQuery& query) {
        m_lastError = query.lastError().text();
        rollback();
        return false;
    };
    if (!read.prepare(QStringLiteral(
            "SELECT t.id, t.last_played, t.rating, d.play_count, d.skip_count, d.rating, t.last_skipped "
            "FROM device_tracks d JOIN tracks t ON t.id = d.library_track_id "
            "JOIN devices ON devices.id = d.device_id WHERE devices.device_key = ? AND d.ipod_track_id = ?")))
        return fail(read);
    if (!update.prepare(QStringLiteral(
            "UPDATE tracks SET play_count = play_count + ?, skip_count = skip_count + ?, "
            "last_played = ?, last_skipped = ?, rating = ? WHERE id = ?"))) return fail(update);
    if (!baseline.prepare(QStringLiteral(
            "UPDATE device_tracks SET play_count = ?, skip_count = ?, rating = ? "
            "WHERE device_id = (SELECT id FROM devices WHERE device_key = ?) AND ipod_track_id = ?")))
        return fail(baseline);

    StatsImport imported;
    for (const Track& track : ipod.tracks) {
        const QVariant ipodId = toSqlId(track.id);
        read.addBindValue(ipod.device.backupKey);
        read.addBindValue(ipodId);
        if (!read.exec()) return fail(read);
        if (!read.next()) {
            if (read.lastError().isValid()) return fail(read);
            continue;
        }
        const QVariant libraryId = read.value(0);
        const qint64 lastPlayed = read.value(1).toLongLong();
        const int libraryRating = read.value(2).toInt();
        const int plays = read.value(3).toInt();
        const int skips = read.value(4).toInt();
        const int rating = read.value(5).toInt();
        const qint64 lastSkipped = read.value(6).toLongLong();
        read.finish();

        const qint64 newPlays = std::max<qint64>(0, static_cast<qint64>(track.playCount) - plays);
        const qint64 newSkips = std::max<qint64>(0, static_cast<qint64>(track.skipCount) - skips);
        const qint64 played = track.lastPlayed.isValid()
            ? std::max(lastPlayed, track.lastPlayed.toMSecsSinceEpoch()) : lastPlayed;
        const qint64 skipped = track.lastSkipped.isValid()
            ? std::max(lastSkipped, track.lastSkipped.toMSecsSinceEpoch()) : lastSkipped;
        const int mergedRating = track.rating != rating ? track.rating : libraryRating;
        const int newBaselineRating = track.rating == mergedRating ? mergedRating : rating;
        if (newPlays || newSkips || played != lastPlayed || skipped != lastSkipped || mergedRating != libraryRating) {
            update.addBindValue(newPlays);
            update.addBindValue(newSkips);
            update.addBindValue(played);
            update.addBindValue(skipped);
            update.addBindValue(mergedRating);
            update.addBindValue(libraryId);
            if (!update.exec()) return fail(update);
            imported.plays += newPlays;
            imported.skips += newSkips;
            imported.ratings += mergedRating != libraryRating;
            imported.libraryChanged = true;
        }
        if (track.playCount != plays || track.skipCount != skips || newBaselineRating != rating) {
            baseline.addBindValue(track.playCount);
            baseline.addBindValue(track.skipCount);
            baseline.addBindValue(newBaselineRating);
            baseline.addBindValue(ipod.device.backupKey);
            baseline.addBindValue(ipodId);
            if (!baseline.exec()) return fail(baseline);
            imported.baselineChanged = true;
        }
    }
    if (!commit()) {
        rollback();
        return false;
    }
    result = imported;
    return true;
}

bool LibraryDatabase::setSyncLinks(const QString& deviceKey, const QList<SyncLink>& links,
                                   const QList<quint64>& removeIpodTrackIds) {
    const qint64 id = deviceId(deviceKey, true);
    if (!id) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery remove(db);
    remove.prepare(QStringLiteral("DELETE FROM device_tracks WHERE device_id = ? AND ipod_track_id = ?"));
    for (quint64 ipodId : removeIpodTrackIds) {
        remove.addBindValue(id);
        remove.addBindValue(toSqlId(ipodId));
        if (!remove.exec()) {
            m_lastError = remove.lastError().text();
            return false;
        }
    }
    QSqlQuery upsert(db);
    upsert.prepare(QStringLiteral(
        "INSERT INTO device_tracks (device_id, ipod_track_id, library_track_id, source_size, source_modified_ms, "
        "play_count, skip_count, rating, artwork_changed, lossless_aac_bitrate) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(device_id, ipod_track_id) DO UPDATE SET "
        "library_track_id = excluded.library_track_id, source_size = excluded.source_size, "
        "source_modified_ms = excluded.source_modified_ms, play_count = excluded.play_count, "
        "skip_count = excluded.skip_count, rating = excluded.rating, artwork_changed = excluded.artwork_changed, "
        "lossless_aac_bitrate = excluded.lossless_aac_bitrate"));
    for (const SyncLink& link : links) {
        upsert.addBindValue(id);
        upsert.addBindValue(toSqlId(link.ipodTrackId));
        upsert.addBindValue(link.libraryTrackId ? QVariant(link.libraryTrackId)
                                                : QVariant(QMetaType::fromType<qulonglong>()));
        upsert.addBindValue(link.sourceSize);
        upsert.addBindValue(link.sourceModifiedMs);
        upsert.addBindValue(link.playCount);
        upsert.addBindValue(link.skipCount);
        upsert.addBindValue(link.rating);
        upsert.addBindValue(link.artworkChanged ? 1 : 0);
        upsert.addBindValue(link.losslessAacBitrateKbps);
        if (!upsert.exec()) {
            m_lastError = upsert.lastError().text();
            return false;
        }
    }
    return true;
}

}  // namespace mampod
