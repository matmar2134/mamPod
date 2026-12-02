#include "library/LibraryDatabase.h"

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

constexpr int kSchemaVersion = 1;
constexpr int kBackupsKept = 5;

QAtomicInt g_connectionCounter;

// Columns read into a Track, in this order (see readTrack()).
const char* const kTrackColumns =
    "id, path, title, artist, album_artist, album, genre, composer, comment, year, track_number, "
    "track_count, disc_number, disc_count, compilation, length_ms, bitrate, sample_rate, file_type, "
    "size, has_artwork, rating, play_count, skip_count, last_played, date_added, missing";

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
    t.mediaType = 0x01;  // audio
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
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == u"mp3") return QStringLiteral("MPEG audio file");
    if (suffix == u"m4a" || suffix == u"mp4" || suffix == u"m4b" || suffix == u"aac") {
        // M4A holds either AAC or Apple Lossless; lossless has a high bitrate.
        return tags.bitrateKbps > 400 ? QStringLiteral("Apple Lossless audio file")
                                      : QStringLiteral("AAC audio file");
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
        if (existed && version > 0) backupIfDue(true);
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
    if (ok) ok = exec(QStringLiteral("PRAGMA user_version=%1").arg(kSchemaVersion));
    if (!ok) {
        rollback();
        return false;
    }
    return commit();
}

void LibraryDatabase::backupIfDue(bool force) {
    const QDir dir(QFileInfo(m_path).absolutePath() + QStringLiteral("/library-backups"));
    const QString name = QStringLiteral("library-%1.sqlite").arg(QDate::currentDate().toString(u"yyyyMMdd"));
    if (!force && dir.exists(name)) return;
    // Nothing to back up in a library that has never had a song.
    {
        QSqlQuery q(QSqlDatabase::database(m_connection));
        if (!force && (!q.exec(QStringLiteral("SELECT EXISTS(SELECT 1 FROM tracks)")) || !q.next() ||
                       !q.value(0).toBool()))
            return;
    }
    if (!QDir().mkpath(dir.path())) return;
    const QString target = dir.filePath(name);
    QFile::remove(target);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("VACUUM INTO ?"));
    q.addBindValue(QDir::toNativeSeparators(target));
    if (!q.exec()) {
        qWarning("Library backup failed: %s", qPrintable(q.lastError().text()));
        return;
    }
    QStringList backups = dir.entryList({QStringLiteral("library-*.sqlite")}, QDir::Files, QDir::Name);
    while (backups.size() > kBackupsKept) QFile::remove(dir.filePath(backups.takeFirst()));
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
    q.prepare(QStringLiteral("INSERT OR IGNORE INTO folders (path, path_key) VALUES (?, ?)"));
    q.addBindValue(path);
    q.addBindValue(pathKey(path));
    if (q.exec()) return true;
    if (error) *error = q.lastError().text();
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
    if (!q.exec() || !removeTracks(remove) || !commit()) {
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
    if (!q.exec(QStringLiteral("SELECT id, path, path_key, size, modified_ms, missing FROM tracks"))) {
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
        result.insert(q.value(2).toString(), s);
    }
    return result;
}

quint64 LibraryDatabase::insertTrack(const QString& path, qint64 size, qint64 modifiedMs, const AudioTags& tags) {
    const QString clean = normalizePath(path);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "INSERT INTO tracks (path, path_key, size, modified_ms, title, artist, album_artist, album, genre, "
        "composer, comment, year, track_number, track_count, disc_number, disc_count, compilation, length_ms, "
        "bitrate, sample_rate, file_type, has_artwork, date_added) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    for (const QVariant& v :
         {QVariant(clean), QVariant(pathKey(clean)), QVariant(size), QVariant(modifiedMs), QVariant(tags.title),
          QVariant(tags.artist), QVariant(tags.albumArtist), QVariant(tags.album), QVariant(tags.genre),
          QVariant(tags.composer), QVariant(tags.comment), QVariant(tags.year), QVariant(tags.trackNumber),
          QVariant(tags.trackCount), QVariant(tags.discNumber), QVariant(tags.discCount),
          QVariant(tags.compilation ? 1 : 0), QVariant(tags.lengthMs), QVariant(tags.bitrateKbps),
          QVariant(tags.sampleRate), QVariant(fileTypeFor(clean, tags)), QVariant(tags.artwork.isEmpty() ? 0 : 1),
          QVariant(QDateTime::currentMSecsSinceEpoch())})
        q.addBindValue(v);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toULongLong();
}

bool LibraryDatabase::updateFromFile(quint64 id, qint64 size, qint64 modifiedMs, const AudioTags& tags) {
    const QString path = trackPath(id);
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "UPDATE tracks SET size = ?, modified_ms = ?, missing = 0, title = ?, artist = ?, album_artist = ?, "
        "album = ?, genre = ?, composer = ?, comment = ?, year = ?, track_number = ?, track_count = ?, "
        "disc_number = ?, disc_count = ?, compilation = ?, length_ms = ?, bitrate = ?, sample_rate = ?, "
        "file_type = ?, has_artwork = ? WHERE id = ?"));
    for (const QVariant& v :
         {QVariant(size), QVariant(modifiedMs), QVariant(tags.title), QVariant(tags.artist),
          QVariant(tags.albumArtist), QVariant(tags.album), QVariant(tags.genre), QVariant(tags.composer),
          QVariant(tags.comment), QVariant(tags.year), QVariant(tags.trackNumber), QVariant(tags.trackCount),
          QVariant(tags.discNumber), QVariant(tags.discCount), QVariant(tags.compilation ? 1 : 0),
          QVariant(tags.lengthMs), QVariant(tags.bitrateKbps), QVariant(tags.sampleRate),
          QVariant(fileTypeFor(path, tags)), QVariant(tags.artwork.isEmpty() ? 0 : 1), QVariant(id)})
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

bool LibraryDatabase::setMissing(quint64 id, bool missing) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET missing = ? WHERE id = ?"));
    q.addBindValue(missing ? 1 : 0);
    q.addBindValue(id);
    if (q.exec()) return true;
    m_lastError = q.lastError().text();
    return false;
}

bool LibraryDatabase::removeTracks(const QList<quint64>& ids) {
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

bool LibraryDatabase::setHasArtwork(quint64 id, bool hasArtwork) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral("UPDATE tracks SET has_artwork = ? WHERE id = ?"));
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

quint64 LibraryDatabase::createPlaylist(const QString& name) {
    QSqlQuery q(QSqlDatabase::database(m_connection));
    q.prepare(QStringLiteral(
        "INSERT INTO playlists (name, position) VALUES (?, (SELECT COALESCE(MAX(position), 0) + 1 FROM playlists))"));
    q.addBindValue(name.trimmed());
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return 0;
    }
    return q.lastInsertId().toULongLong();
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

bool LibraryDatabase::addToPlaylist(quint64 id, const QList<quint64>& trackIds) {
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
        if (q.exec(QStringLiteral("SELECT id, name FROM playlists ORDER BY position, id"))) {
            while (q.next()) {
                Playlist p;
                p.id = q.value(0).toULongLong();
                p.name = q.value(1).toString();
                p.kind = Playlist::Kind::Normal;
                playlistIndex.insert(p.id, static_cast<int>(s.playlists.size()));
                s.playlists.append(std::move(p));
            }
        }
    }
    {
        QSqlQuery q(db);
        q.setForwardOnly(true);
        if (q.exec(QStringLiteral("SELECT playlist_id, track_id FROM playlist_items ORDER BY playlist_id, position"))) {
            while (q.next()) {
                const int p = playlistIndex.value(q.value(0).toULongLong(), -1);
                const int t = indexById.value(q.value(1).toULongLong(), -1);
                if (p >= 0 && t >= 0) s.playlists[p].trackIndexes.append(t);
            }
        }
    }
    return s;
}

}  // namespace mampod
