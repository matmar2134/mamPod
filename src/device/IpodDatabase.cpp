#include "device/IpodDatabase.h"

#include "device/SysInfoReader.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStorageInfo>

#include <itdb.h>  // already wrapped in G_BEGIN_DECLS / extern "C"

#include <memory>

namespace mampod {
namespace {

QString fromUtf8(const gchar* s) {
    return s ? QString::fromUtf8(s) : QString();
}

// itdb_device_get_sysinfo returns a newly allocated string (or nullptr).
QString sysinfo(const Itdb_Device* device, const char* field) {
    if (!device) return {};
    gchar* value = itdb_device_get_sysinfo(device, field);
    QString result = fromUtf8(value);
    g_free(value);
    return result.trimmed();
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

struct ItdbDeleter {
    void operator()(Itdb_iTunesDB* db) const { itdb_free(db); }
};

DeviceInfo readDeviceInfo(Itdb_iTunesDB* db, const QString& mountPoint,
                          const QHash<QString, QString>& extended) {
    DeviceInfo info;
    info.mountPoint = mountPoint;

    if (Itdb_Playlist* mpl = itdb_playlist_mpl(db)) {
        info.name = fromUtf8(mpl->name);
    }

    const Itdb_Device* device = db->device;
    if (const Itdb_IpodInfo* ipod = itdb_device_get_ipod_info(device)) {
        info.model = fromUtf8(itdb_info_get_ipod_model_name_string(ipod->ipod_model));
        info.generation = friendlyGeneration(ipod->ipod_generation);
        info.modelNumber = fromUtf8(ipod->model_number);
        // libgpod drops the leading "M" from Apple model numbers ("B147").
        if (info.modelNumber.size() == 4 && info.modelNumber[0].isLetter()) info.modelNumber.prepend(u'M');
        info.nominalCapacityGb = ipod->capacity;
    }

    // Prefer the device's own SysInfoExtended values; fall back to SysInfo.
    info.firmware = extended.value(QStringLiteral("VisibleBuildID"));
    if (info.firmware.isEmpty()) info.firmware = prettyFirmware(sysinfo(device, "visibleBuildID"));
    info.serial = extended.value(QStringLiteral("SerialNumber"));
    if (info.serial.isEmpty()) info.serial = sysinfo(device, "pszSerialNumber");
    info.firewireGuid = sysinfo(device, "FirewireGuid");
    if (info.modelNumber == QLatin1String("Invalid")) info.modelNumber.clear();
    info.supportsArtwork = itdb_device_supports_artwork(device);
    info.supportsVideo = itdb_device_supports_video(device);
    info.supportsPodcasts = itdb_device_supports_podcast(device);

    const QStorageInfo storage(mountPoint);
    info.totalBytes = storage.bytesTotal();
    info.freeBytes = storage.bytesAvailable();
    info.fileSystem = QString::fromLatin1(storage.fileSystemType());
    return info;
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
    track.fileType = fromUtf8(t->filetype);
    track.ipodPath = fromUtf8(t->ipod_path);
    track.trackNumber = t->track_nr;
    track.year = t->year;
    track.bitrateKbps = t->bitrate;
    track.sampleRate = t->samplerate;
    track.lengthMs = t->tracklen;
    track.sizeBytes = t->size;
    track.playCount = static_cast<int>(t->playcount);
    track.rating = static_cast<int>(t->rating / ITDB_RATING_STEP);
    if (t->time_added > 0) {
        track.added = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(t->time_added));
    }
    return track;
}

}  // namespace

bool IpodDatabase::looksLikeIpod(const QString& mountPoint) {
    return QFileInfo::exists(QDir(mountPoint).filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB")));
}

LoadResult IpodDatabase::load(const QString& mountPoint) {
    LoadResult result;

    // GLib on Windows expects UTF-8 file names.
    const QByteArray mp = QDir::toNativeSeparators(mountPoint).toUtf8();

    GError* error = nullptr;
    std::unique_ptr<Itdb_iTunesDB, ItdbDeleter> db(itdb_parse(mp.constData(), &error));
    if (!db) {
        result.error = error ? fromUtf8(error->message) : QStringLiteral("Unknown error reading iTunesDB");
        if (error) g_error_free(error);
        return result;
    }
    if (error) g_error_free(error);

    // Many iPods have an empty SysInfo and no SysInfoExtended file, which
    // leaves libgpod unable to identify the model. Ask the device directly and
    // hand the result to libgpod in memory; nothing is written to the iPod.
    QHash<QString, QString> extended;
    const QByteArray sysInfoXml = SysInfoReader::readFromDevice(mountPoint);
    if (!sysInfoXml.isEmpty() && itdb_device_set_sysinfo_extended_xml(db->device, sysInfoXml.constData(), nullptr)) {
        extended = SysInfoReader::topLevelValues(sysInfoXml);
    }

    IpodSnapshot snapshot;
    snapshot.device = readDeviceInfo(db.get(), mountPoint, extended);

    QHash<const Itdb_Track*, int> indexOf;
    snapshot.tracks.reserve(static_cast<int>(g_list_length(db->tracks)));
    for (GList* it = db->tracks; it; it = it->next) {
        const auto* t = static_cast<const Itdb_Track*>(it->data);
        indexOf.insert(t, static_cast<int>(snapshot.tracks.size()));
        snapshot.tracks.push_back(readTrack(t));
    }

    for (GList* it = db->playlists; it; it = it->next) {
        auto* pl = static_cast<Itdb_Playlist*>(it->data);
        Playlist playlist;
        playlist.isMaster = itdb_playlist_is_mpl(pl);
        playlist.isPodcasts = itdb_playlist_is_podcasts(pl);
        playlist.isSmart = pl->is_spl;
        playlist.name = playlist.isMaster ? QStringLiteral("Library") : fromUtf8(pl->name);
        for (GList* m = pl->members; m; m = m->next) {
            const auto found = indexOf.constFind(static_cast<const Itdb_Track*>(m->data));
            if (found != indexOf.constEnd()) playlist.trackIndexes.push_back(found.value());
        }
        snapshot.playlists.push_back(std::move(playlist));
    }

    result.snapshot = std::move(snapshot);
    return result;
}

}  // namespace mampod
