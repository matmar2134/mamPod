#include "device/IpodDatabase.h"
#include "device/SmartGpod.h"

#include "device/DeviceInfoCache.h"
#include "device/ShuffleDatabase.h"
#include "device/SysInfoReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStorageInfo>

#include <itdb.h>  // already wrapped in G_BEGIN_DECLS / extern "C"
#include <glib-object.h>

#include <algorithm>

namespace mampod {
namespace {

// Set in the extended values when Windows refused to let mamPod read the
// device (see sysInfoXml()). Not a real SysInfoExtended key.
constexpr char kAccessDeniedKey[] = "mamPod.AccessDenied";

QString fromUtf8(const gchar* s) {
    return s ? QString::fromUtf8(s).trimmed() : QString();
}

// itdb_device_get_sysinfo returns a newly allocated string (or nullptr).
QString sysinfo(const Itdb_Device* device, const char* field) {
    if (!device) return {};
    gchar* value = itdb_device_get_sysinfo(device, field);
    QString result = fromUtf8(value);
    g_free(value);
    return result;
}

// SysInfo stores firmware as e.g. "0x01128000 (1.1.2)". Prefer the
// human-readable part when present.
QString prettyFirmware(const QString& raw) {
    static const QRegularExpression paren(QStringLiteral("\\(([^)]+)\\)"));
    const auto match = paren.match(raw);
    return match.hasMatch() ? match.captured(1) : raw;
}

// libgpod's generation strings are terse ("Classic"); use the names people
// know these models by.
QString friendlyGeneration(Itdb_IpodGeneration generation) {
    switch (generation) {
        case ITDB_IPOD_GENERATION_VIDEO_1: return QStringLiteral("iPod video (5th gen)");
        case ITDB_IPOD_GENERATION_VIDEO_2: return QStringLiteral("iPod video (5.5th gen)");
        case ITDB_IPOD_GENERATION_CLASSIC_1: return QStringLiteral("iPod classic (6th gen)");
        case ITDB_IPOD_GENERATION_CLASSIC_2: return QStringLiteral("iPod classic (6.5th gen)");
        case ITDB_IPOD_GENERATION_CLASSIC_3: return QStringLiteral("iPod classic (7th gen)");
        case ITDB_IPOD_GENERATION_UNKNOWN: return {};
        default: return QStringLiteral("iPod %1").arg(fromUtf8(itdb_info_get_ipod_generation_string(generation)));
    }
}

// Newer iPods only accept a database signed with a device-specific checksum.
// Returns an empty string if mamPod can write this device's database.
QString writeBlocker(const Itdb_IpodInfo* ipod, const DeviceInfo& info, const QString& mountPoint,
                     const QHash<QString, QString>& extended) {
    if (!ipod || ipod->ipod_generation == ITDB_IPOD_GENERATION_UNKNOWN) {
        if (extended.contains(QString::fromLatin1(kAccessDeniedKey))) {
            return QStringLiteral(
                "Windows did not let mamPod read this iPod's details. This happens when you use the computer "
                "through Remote Desktop. Open mamPod once while signed in at the computer itself (or run it as "
                "administrator); after that, mamPod remembers this iPod and can change it from anywhere.");
        }
        return QStringLiteral("The iPod model could not be identified, so mamPod cannot safely write to it.");
    }
    switch (ipod->ipod_generation) {
        case ITDB_IPOD_GENERATION_CLASSIC_1:
        case ITDB_IPOD_GENERATION_CLASSIC_2:
        case ITDB_IPOD_GENERATION_CLASSIC_3:
        case ITDB_IPOD_GENERATION_NANO_3:
        case ITDB_IPOD_GENERATION_NANO_4:
            if (info.firewireGuid.isEmpty()) {
                return QStringLiteral("This iPod needs its FireWire ID to sign the database, and it could not be read.");
            }
            // With device information present, libgpod picks the checksum
            // from its DBVersion (3 = hash58). Without it the database would
            // be written unsigned and the iPod would show "No Music".
            if (!extended.isEmpty() && extended.value(QStringLiteral("DBVersion")).toInt() < 3) {
                return QStringLiteral("The iPod's device information does not say how to sign its database.");
            }
            return {};
        case ITDB_IPOD_GENERATION_NANO_5:
            if (!QFileInfo::exists(QDir(mountPoint).filePath(QStringLiteral("iPod_Control/Device/HashInfo")))) {
                return QStringLiteral("The iPod nano (5th gen) needs a HashInfo file, which is not present.");
            }
            return {};
        case ITDB_IPOD_GENERATION_NANO_6:
            return QStringLiteral("Writing to the iPod nano (6th gen) is not supported yet.");
        case ITDB_IPOD_GENERATION_TOUCH_1:
        case ITDB_IPOD_GENERATION_TOUCH_2:
        case ITDB_IPOD_GENERATION_TOUCH_3:
        case ITDB_IPOD_GENERATION_TOUCH_4:
        case ITDB_IPOD_GENERATION_IPHONE_1:
        case ITDB_IPOD_GENERATION_IPHONE_2:
        case ITDB_IPOD_GENERATION_IPHONE_3:
        case ITDB_IPOD_GENERATION_IPHONE_4:
        case ITDB_IPOD_GENERATION_IPAD_1:
            return QStringLiteral("iOS devices are not supported.");
        default:
            return {};
    }
}

DeviceInfo readDeviceInfo(Itdb_iTunesDB* db, const QString& mountPoint, const QHash<QString, QString>& extended) {
    DeviceInfo info;
    info.mountPoint = mountPoint;

    if (Itdb_Playlist* mpl = itdb_playlist_mpl(db)) info.name = fromUtf8(mpl->name);

    const Itdb_Device* device = db->device;
    const Itdb_IpodInfo* ipod = itdb_device_get_ipod_info(device);
    if (ipod) {
        info.model = fromUtf8(itdb_info_get_ipod_model_name_string(ipod->ipod_model));
        if (info.model == QLatin1String("Invalid")) info.model.clear();
        info.generation = friendlyGeneration(ipod->ipod_generation);
        info.modelNumber = fromUtf8(ipod->model_number);
        if (info.modelNumber == QLatin1String("Invalid")) info.modelNumber.clear();
        // libgpod drops the leading "M" from Apple model numbers ("B147").
        if (info.modelNumber.size() == 4 && info.modelNumber[0].isLetter()) info.modelNumber.prepend(u'M');
        info.nominalCapacityGb = ipod->capacity;
        switch (ipod->ipod_generation) {
            case ITDB_IPOD_GENERATION_SHUFFLE_1: info.shuffleGeneration = 1; break;
            case ITDB_IPOD_GENERATION_SHUFFLE_2: info.shuffleGeneration = 2; break;
            case ITDB_IPOD_GENERATION_SHUFFLE_3: info.shuffleGeneration = 3; break;
            case ITDB_IPOD_GENERATION_SHUFFLE_4: info.shuffleGeneration = 4; break;
            default: break;
        }
    }
    if (info.shuffleGeneration >= 3) {
        info.voiceOver = ShuffleDatabase::voiceOver(mountPoint).value_or(false);
    }
    // Shuffles before the 3rd gen can't play Apple Lossless. iTunesSD has no
    // type for AIFF (only MP3, AAC and WAV), so shuffles get it converted.
    info.supportsAlac = info.shuffleGeneration == 0 || info.shuffleGeneration >= 3;
    info.supportsAiff = info.shuffleGeneration == 0;

    // Prefer the device's own SysInfoExtended values; fall back to SysInfo.
    info.firmware = extended.value(QStringLiteral("VisibleBuildID"));
    if (info.firmware.isEmpty()) info.firmware = prettyFirmware(sysinfo(device, "visibleBuildID"));
    info.serial = extended.value(QStringLiteral("SerialNumber"));
    if (info.serial.isEmpty()) info.serial = sysinfo(device, "pszSerialNumber");
    info.firewireGuid = sysinfo(device, "FirewireGuid");
    info.supportsArtwork = itdb_device_supports_artwork(device);
    info.supportsVideo = itdb_device_supports_video(device);
    info.supportsPodcasts = itdb_device_supports_podcast(device);

    const QStorageInfo storage(mountPoint);
    info.totalBytes = storage.bytesTotal();
    info.freeBytes = storage.bytesAvailable();
    info.fileSystem = QString::fromLatin1(storage.fileSystemType());
    info.isDrive = QDir(storage.rootPath()) == QDir(mountPoint);

    info.writeBlocker = writeBlocker(ipod, info, mountPoint, extended);
    info.canWrite = info.writeBlocker.isEmpty();
    return info;
}

QDateTime fromTime(time_t t) {
    return t > 0 ? QDateTime::fromSecsSinceEpoch(static_cast<qint64>(t)) : QDateTime();
}

Track readTrack(const Itdb_Track* t) {
    Track track;
    track.id = t->dbid;
    track.title = fromUtf8(t->title);
    track.artist = fromUtf8(t->artist);
    track.album = fromUtf8(t->album);
    track.albumArtist = fromUtf8(t->albumartist);
    track.genre = fromUtf8(t->genre);
    track.composer = fromUtf8(t->composer);
    track.comment = fromUtf8(t->comment);
    track.fileType = fromUtf8(t->filetype);
    track.ipodPath = fromUtf8(t->ipod_path);
    track.trackNumber = t->track_nr;
    track.trackCount = t->tracks;
    track.discNumber = t->cd_nr;
    track.discCount = t->cds;
    track.year = t->year;
    track.bitrateKbps = t->bitrate;
    track.sampleRate = t->samplerate;
    track.lengthMs = t->tracklen;
    track.sizeBytes = t->size;
    track.playCount = static_cast<int>(t->playcount);
    track.recentPlayCount = static_cast<int>(t->recent_playcount);
    track.skipCount = static_cast<int>(t->skipcount);
    track.soundCheck = t->soundcheck;
    track.rating = static_cast<int>(t->rating / ITDB_RATING_STEP);
    track.compilation = t->compilation;
    track.hasArtwork = t->has_artwork == 0x01;
    track.mediaType = t->mediatype;
    track.added = fromTime(t->time_added);
    track.lastPlayed = fromTime(t->time_played);
    track.lastSkipped = fromTime(t->last_skipped);
    return track;
}

// Tries to decode the artwork of a few songs that have some. False only if
// songs have artwork and none of the samples can be decoded.
bool artworkReadable(Itdb_iTunesDB* db) {
    int tried = 0;
    for (GList* it = db->tracks; it && tried < 5; it = it->next) {
        auto* t = static_cast<Itdb_Track*>(it->data);
        if (t->has_artwork != 0x01) continue;
        ++tried;
        if (gpointer pixbuf = itdb_track_get_thumbnail(t, -1, -1)) {
            g_object_unref(pixbuf);
            return true;
        }
    }
    return tried == 0;
}

}  // namespace

bool IpodDatabase::looksLikeIpod(const QString& mountPoint) {
    const QDir root(mountPoint);
    return QFileInfo::exists(root.filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB"))) ||
           QFileInfo(root.filePath(QStringLiteral("iPod_Control/Music"))).isDir();
}

namespace {

// Many iPods have an empty SysInfo and no SysInfoExtended file, which leaves
// libgpod unable to identify the model or its artwork formats. Ask the device
// directly (read-only). Nothing is written to the iPod.
//
// Each successful read is remembered on this computer (DeviceInfoCache), by
// the drive's serial number, so the iPod is still recognized when Windows
// refuses the direct read later (Remote Desktop). accessDenied is set when the
// read was refused and nothing was remembered.
QByteArray sysInfoXml(const QString& mountPoint, bool* accessDenied) {
    bool denied = false;
    QByteArray xml = SysInfoReader::readFromDevice(mountPoint, nullptr, &denied);
    // For tests: a device that refuses access, and one without a
    // SysInfoExtended file.
    if (!qEnvironmentVariableIsEmpty("MAMPOD_SYSINFO_DENIED")) {
        xml.clear();
        denied = true;
    }
    if (const QString overrideFile = qEnvironmentVariable("MAMPOD_SYSINFO_XML"); xml.isEmpty() && !overrideFile.isEmpty()) {
        QFile file(overrideFile);
        if (file.open(QIODevice::ReadOnly)) xml = file.readAll();
    }

    QString serial = qEnvironmentVariable("MAMPOD_DEVICE_SERIAL");  // for tests
    if (serial.isEmpty()) serial = SysInfoReader::storageSerial(mountPoint);
    if (!xml.isEmpty()) {
        if (!serial.isEmpty()) DeviceInfoCache::save(serial, xml);
    } else if (!serial.isEmpty()) {
        xml = DeviceInfoCache::load(serial);
    }
    if (accessDenied) *accessDenied = xml.isEmpty() && denied;
    return xml;
}

QHash<QString, QString> extendedValues(const QString& mountPoint, const QByteArray& xml, bool accessDenied) {
    if (!xml.isEmpty()) return SysInfoReader::topLevelValues(xml);
    // A copied folder (or an iPod set up on Linux) may have the file; libgpod
    // reads it itself, this only fills in firmware and serial.
    QFile file(QDir(mountPoint).filePath(QStringLiteral("iPod_Control/Device/SysInfoExtended")));
    QHash<QString, QString> values =
        file.open(QIODevice::ReadOnly) ? SysInfoReader::topLevelValues(file.readAll()) : QHash<QString, QString>();
    if (accessDenied) values.insert(QString::fromLatin1(kAccessDeniedKey), QStringLiteral("true"));
    return values;
}

}  // namespace

Itdb_iTunesDB* IpodDatabase::open(const QString& mountPoint, QHash<QString, QString>* extended, QString* error) {
    // GLib on Windows expects UTF-8 file names.
    const QByteArray mp = QDir::toNativeSeparators(mountPoint).toUtf8();

    // The device information must be given to libgpod *before* parsing:
    // artwork parsed without the device's formats is treated as unused and
    // deleted by the next write.
    bool accessDenied = false;
    const QByteArray xml = sysInfoXml(mountPoint, &accessDenied);

    GError* gerror = nullptr;
    Itdb_iTunesDB* db =
        itdb_parse_with_sysinfo_extended(mp.constData(), xml.isEmpty() ? nullptr : xml.constData(), &gerror);
    if (!db) {
        if (error) *error = gerror ? fromUtf8(gerror->message) : QStringLiteral("Unknown error reading iTunesDB");
        if (gerror) g_error_free(gerror);
        return nullptr;
    }
    if (gerror) g_error_free(gerror);
    if (extended) *extended = extendedValues(mountPoint, xml, accessDenied);
    return db;
}

Itdb_iTunesDB* IpodDatabase::createEmpty(const QString& mountPoint, const QString& name,
                                         QHash<QString, QString>* extended, QString* error) {
    const QByteArray mp = QDir::toNativeSeparators(mountPoint).toUtf8();
    bool accessDenied = false;
    const QByteArray xml = sysInfoXml(mountPoint, &accessDenied);

    Itdb_iTunesDB* db = itdb_new();
    itdb_set_mountpoint(db, mp.constData());
    if (!xml.isEmpty()) {
        GError* gerror = nullptr;
        if (!itdb_device_set_sysinfo_extended_xml(db->device, xml.constData(), &gerror)) {
            if (error) *error = gerror ? fromUtf8(gerror->message) : QStringLiteral("Unreadable device information");
            if (gerror) g_error_free(gerror);
            itdb_free(db);
            return nullptr;
        }
    }
    Itdb_Playlist* mpl = itdb_playlist_new(name.toUtf8().constData(), FALSE);
    itdb_playlist_set_mpl(mpl);
    itdb_playlist_add(db, mpl, -1);
    if (extended) *extended = extendedValues(mountPoint, xml, accessDenied);
    return db;
}

void IpodDatabase::close(Itdb_iTunesDB* db) {
    if (db) itdb_free(db);
}

IpodSnapshot IpodDatabase::buildSnapshot(Itdb_iTunesDB* db, const QString& mountPoint,
                                         const QHash<QString, QString>& extended) {
    IpodSnapshot snapshot;
    snapshot.device = readDeviceInfo(db, mountPoint, extended);

    QHash<const Itdb_Track*, int> indexOf;
    snapshot.tracks.reserve(static_cast<int>(g_list_length(db->tracks)));
    for (GList* it = db->tracks; it; it = it->next) {
        const auto* t = static_cast<const Itdb_Track*>(it->data);
        indexOf.insert(t, static_cast<int>(snapshot.tracks.size()));
        Track track = readTrack(t);
        track.missing = !QFileInfo(track.filePath(mountPoint)).isFile();
        snapshot.tracks.push_back(std::move(track));
    }

    for (GList* it = db->playlists; it; it = it->next) {
        auto* pl = static_cast<Itdb_Playlist*>(it->data);
        Playlist playlist;
        playlist.id = pl->id;
        if (itdb_playlist_is_mpl(pl)) {
            playlist.kind = Playlist::Kind::Master;
            playlist.name = QStringLiteral("Library");
        } else {
            playlist.kind = itdb_playlist_is_podcasts(pl) ? Playlist::Kind::Podcasts
                            : pl->is_spl                  ? Playlist::Kind::Smart
                                                          : Playlist::Kind::Normal;
            playlist.name = fromUtf8(pl->name);
            if (playlist.kind == Playlist::Kind::Smart) playlist.rules = readSmartPlaylist(*pl);
        }
        for (GList* m = pl->members; m; m = m->next) {
            const auto found = indexOf.constFind(static_cast<const Itdb_Track*>(m->data));
            if (found != indexOf.constEnd()) playlist.trackIndexes.push_back(found.value());
        }
        snapshot.playlists.push_back(std::move(playlist));
    }

    // Safety net: if songs are marked as having artwork but none of it can be
    // read, libgpod does not understand this iPod's artwork, and a write
    // would delete all of it. Refuse to write instead.
    if (snapshot.device.canWrite && !artworkReadable(db)) {
        snapshot.device.canWrite = false;
        snapshot.device.writeBlocker =
            QStringLiteral("The album art on this iPod could not be read, so saving changes could remove it. "
                           "If it went missing, restore a backup from Device → Backups.");
    }

    if (QVector<int> duplicates = findDuplicateTracks(snapshot.tracks); !duplicates.isEmpty()) {
        Playlist dup;
        dup.kind = Playlist::Kind::Duplicates;
        dup.name = QStringLiteral("Possible Duplicates");
        dup.trackIndexes = std::move(duplicates);
        // Directly after the library.
        snapshot.playlists.insert(snapshot.playlists.isEmpty() ? 0 : 1, std::move(dup));
    }
    return snapshot;
}

}  // namespace mampod
