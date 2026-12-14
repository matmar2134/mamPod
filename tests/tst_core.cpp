// Tests for mamPod's device layer: opening iPods, adding (with conversion),
// editing, deleting, playlists, artwork, backups and exports. Every test runs
// against fake iPods in a temporary folder; real devices are never touched.

#include "FakeIpod.h"

#include "device/BackupManager.h"
#include "device/DeviceSession.h"
#include "device/DeviceInfoCache.h"
#include "device/IpodDatabase.h"
#include "device/ShuffleDatabase.h"
#include "device/SpeechSynthesizer.h"
#include "device/SysInfoReader.h"
#include "library/Exporter.h"
#include "media/ConversionCache.h"
#include "media/CpuInfo.h"
#include "media/TagReader.h"
#include "media/Transcoder.h"

#include <QDataStream>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QThread>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <itdb.h>

#include <algorithm>
#include <filesystem>
#include <memory>

using namespace mampod;

namespace {

// Runs a DeviceSession on the calling thread and collects its results.
class Session {
public:
    explicit Session(const QString& mountPoint) {
        QObject::connect(&session, &DeviceSession::opened, [this](const SnapshotPtr& s) { snapshot = s; });
        QObject::connect(&session, &DeviceSession::openFailed,
                         [this](const QString&, const QString& e) { error = e; });
        QObject::connect(&session, &DeviceSession::changesApplied,
                         [this](const ChangeResult& r, const SnapshotPtr& s) {
                             result = r;
                             snapshot = s;
                         });
        QObject::connect(&session, &DeviceSession::artworkReady,
                         [this](quint64, const QImage& i) { artwork = i; });
        QObject::connect(&session, &DeviceSession::rebuildScanned, [this](const RebuildPlan& p) { plan = p; });
        session.open(mountPoint);
    }

    RebuildPlan scan(const QString& mountPoint) {
        plan = RebuildPlan();
        session.scanForRebuild(mountPoint);
        return plan;
    }

    ChangeResult rebuild(const RebuildPlan& p) {
        result = ChangeResult();
        session.rebuildDatabase(p);
        return result;
    }

    ChangeResult apply(const ChangeSet& set) {
        session.applyChanges(set, QStringLiteral("test"));
        return result;
    }

    QImage artworkOf(quint64 id) {
        artwork = QImage();
        session.requestArtwork(id, 100);
        return artwork;
    }

    const Track* find(const QString& title) const {
        for (const Track& t : snapshot->tracks) {
            if (t.title == title) return &t;
        }
        return nullptr;
    }

    const Playlist* playlist(const QString& name) const {
        for (const Playlist& p : snapshot->playlists) {
            if (p.name == name) return &p;
        }
        return nullptr;
    }

    DeviceSession session;
    SnapshotPtr snapshot;
    ChangeResult result;
    QString error;
    QImage artwork;
    RebuildPlan plan;
};

// A tagged MP3 at `path`.
bool makeTaggedMp3(const QString& path, const QString& title, QString* error,
                   const QString& artist = QStringLiteral("Rescue Band"), int seconds = 1,
                   const QString& album = QStringLiteral("Recovered")) {
    return test::makeAudio(path,
                           {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                            QStringLiteral("sine=frequency=440:duration=%1").arg(seconds), QStringLiteral("-c:a"),
                            QStringLiteral("libmp3lame"), QStringLiteral("-b:a"), QStringLiteral("32k"),
                            QStringLiteral("-metadata"), QStringLiteral("title=") + title, QStringLiteral("-metadata"),
                            QStringLiteral("artist=") + artist, QStringLiteral("-metadata"),
                            QStringLiteral("album=") + album},
                           error);
}

bool writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

QColor centerColor(const QImage& image) {
    return image.pixelColor(image.width() / 2, image.height() / 2);
}

bool closeTo(const QColor& a, const QColor& b) {
    // Artwork is stored as RGB565, so allow for rounding.
    return std::abs(a.red() - b.red()) <= 8 && std::abs(a.green() - b.green()) <= 8 &&
           std::abs(a.blue() - b.blue()) <= 8;
}

// A Play Counts file in the format the iPod writes: `plays[i]` plays for the
// i-th song, last played at `when`.
QByteArray playCountsFile(const QList<quint32>& plays, quint32 when) {
    QByteArray data;
    QDataStream s(&data, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("mhdp", 4);
    s << quint32(0x60) << quint32(0x0c) << quint32(plays.size());
    data.append(QByteArray(0x60 - 16, '\0'));
    QDataStream e(&data, QIODevice::Append);
    e.setByteOrder(QDataStream::LittleEndian);
    const quint32 macTime = when + 2082844800u;  // seconds since 1904
    for (quint32 p : plays) e << p << (p ? macTime : 0u) << quint32(0);
    return data;
}

QByteArray onTheGoFile(const QList<quint32>& trackIndexes) {
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("mhpo", 4);
    stream << quint32(0x14) << quint32(4) << quint32(trackIndexes.size()) << quint32(0);
    for (quint32 index : trackIndexes) stream << index;
    return data;
}

using TestDatabase = std::unique_ptr<Itdb_iTunesDB, decltype(&itdb_free)>;

// The parts of a 3rd/4th gen iPod shuffle's iTunesSD that the tests check.
struct ShuffleSd {
    quint32 version = 0;
    quint8 volumeLimit = 0;
    quint8 voiceOver = 0;
    quint32 tracks = 0;
    QList<quint32> fileTypes;
    QStringList paths;
    QList<quint64> ids;
    QList<quint32> playlistTypes;
    QList<QList<quint32>> playlists;  // track indexes
};

ShuffleSd readShuffleSd(const QString& dir) {
    ShuffleSd sd;
    QFile file(QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesSD")));
    if (!file.open(QIODevice::ReadOnly)) return sd;
    const QByteArray d = file.readAll();
    const auto u32 = [&d](qsizetype at) { return qFromLittleEndian<quint32>(d.constData() + at); };
    if (!d.startsWith("bdhs") || d.size() < 64) return sd;
    sd.version = u32(4);
    sd.tracks = u32(12);
    sd.volumeLimit = quint8(d[28]);
    sd.voiceOver = quint8(d[29]);
    const quint32 trackHeader = u32(36);
    for (quint32 i = 0; i < u32(trackHeader + 8); ++i) {
        const quint32 at = u32(trackHeader + 20 + 4 * i);
        sd.fileTypes << u32(at + 20);
        sd.paths << QString::fromUtf8(d.mid(at + 24, 256).constData());
        sd.ids << qFromLittleEndian<quint64>(d.constData() + at + 328);
    }
    const quint32 playlistHeader = u32(40);
    const quint16 playlists = qFromLittleEndian<quint16>(d.constData() + playlistHeader + 8);
    for (quint32 i = 0; i < playlists; ++i) {
        const quint32 at = u32(playlistHeader + 20 + 4 * i);
        sd.playlistTypes << u32(at + 24);
        QList<quint32> members;
        for (quint32 m = 0; m < u32(at + 8); ++m) members << u32(at + 44 + 4 * m);
        sd.playlists << members;
    }
    return sd;
}

// An iTunesStats file as the 3rd/4th gen shuffle writes it: `plays[i]`
// plays for the i-th song in iTunesSD.
QByteArray itunesStatsFile(const QList<quint32>& plays) {
    QByteArray data;
    QDataStream s(&data, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s << quint32(plays.size()) << quint32(0);
    for (quint32 p : plays) s << quint32(32) << quint32(0) << p << quint32(p ? 0xd7670daa : 0) << quint32(0)
                              << quint32(0) << quint32(0) << quint32(0);
    return data;
}

TestDatabase parseArtworkFixture(const QString& dir, const QByteArray& sysinfo) {
    return {itdb_parse_with_sysinfo_extended(dir.toUtf8().constData(), sysinfo.constData(), nullptr), itdb_free};
}

QMap<QString, QByteArray> thumbnailFiles(const QString& dir) {
    QDir art(QDir(dir).filePath(QStringLiteral("iPod_Control/Artwork")));
    QMap<QString, QByteArray> files;
    for (const QString& name : art.entryList({QStringLiteral("*.ithmb")}, QDir::Files)) {
        QFile file(art.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) return {};
        files.insert(name, file.readAll());
    }
    return files;
}

qsizetype thumbnailBytes(const QMap<QString, QByteArray>& files) {
    qsizetype size = 0;
    for (const auto& bytes : files) size += bytes.size();
    return size;
}

bool setArtwork(Itdb_Track* track, const QColor& color) {
    const QByteArray png = test::pngData(color);
    return itdb_track_set_thumbnails_from_data(track, reinterpret_cast<const guchar*>(png.constData()), png.size());
}

Itdb_Track* addArtworkTrack(Itdb_iTunesDB* db, const QByteArray& title, const char* album) {
    auto* track = itdb_track_new();
    track->title = g_strdup(title.constData());
    track->album = g_strdup(album);
    track->mediatype = ITDB_MEDIATYPE_AUDIO;
    itdb_track_add(db, track, -1);
    itdb_playlist_add_track(itdb_playlist_mpl(db), track, -1);
    return track;
}

QColor trackArtworkColor(Itdb_Track* track) {
    auto* pixbuf = static_cast<GdkPixbuf*>(itdb_track_get_thumbnail(track, 100, 100));
    if (!pixbuf) return {};
    const auto* pixel = gdk_pixbuf_get_pixels(pixbuf) +
        gdk_pixbuf_get_height(pixbuf) / 2 * gdk_pixbuf_get_rowstride(pixbuf) +
        gdk_pixbuf_get_width(pixbuf) / 2 * gdk_pixbuf_get_n_channels(pixbuf);
    QColor color(pixel[0], pixel[1], pixel[2]);
    g_object_unref(pixbuf);
    return color;
}

}  // namespace

class CoreTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanup();

    void opensVideoIpod();
    void browseIndexesMatchJumpTables();
    void renamesIpodAndRetainsBackups();
    void sysInfoValuesAreParsed();
    void transcoderKnowsFormats();
    void addsAndConvertsSongs();
    void mediaFilesSurviveFailedDatabaseWrite();
    void skipsDuplicates();
    void addsDifferentAlbumEditions();
    void editsPersist();
    void artworkSurvivesUnrelatedWrites();
    void artworkAppendsOneSet();
    void sparseArtworkCompactsAfterReplacement();
    void artworkWriteRejectsTruncatedThumbnail();
    void artworkWriteRejectsUnknownFormat();
    void playlistLifecycle();
    void onTheGoPlaylistsSurviveWrite();
    void deleteRemovesFileAndEntries();
    void playCountsAreMergedOnce();
    void classicArtworkSurvivesWrite();
    void writesBlockedWhenArtworkUnreadable();
    void writesBlockedWithoutChecksumVersion();
    void remembersIpodsOverRemoteDesktop();
    void backupsAreIncrementalAndRestorable();
    void exporterPathsAndFiles();
    void rebuildRepairsDatabase();
    void rebuildFromScratch();
    void rebuildRefusesWithoutMusicFiles();
    void conversionsAreCached();
    void convertsSeveralSongsAtOnce();
    void resolvesProcessingThreads();
    void songsAlreadyOnTheIpodGoIntoThePlaylist();
    void shuffleWritesItunesSd();
    void shuffleSpeakableFiles();
    void shuffleVoiceOver();

private:
    QString freshDir(const QString& name);
    bool requireFfmpeg();

    QTemporaryDir m_tmp;
};

void CoreTest::initTestCase() {
    QVERIFY(m_tmp.isValid());
    // Keep backups inside the temporary folder.
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("data")).toUtf8());
}

void CoreTest::cleanup() {
    qunsetenv("MAMPOD_SYSINFO_XML");
    qunsetenv("MAMPOD_SYSINFO_DENIED");
    qunsetenv("MAMPOD_DEVICE_SERIAL");
}

QString CoreTest::freshDir(const QString& name) {
    const QString dir = m_tmp.filePath(name);
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    return dir;
}

bool CoreTest::requireFfmpeg() {
    const bool found = !test::ffmpeg().isEmpty();
    // CI sets MAMPOD_REQUIRE_FFMPEG so audio tests can never be skipped silently.
    if (!found && !qEnvironmentVariableIsEmpty("MAMPOD_REQUIRE_FFMPEG")) {
        qFatal("ffmpeg is required (MAMPOD_REQUIRE_FFMPEG is set) but was not found");
    }
    return found;
}

void CoreTest::opensVideoIpod() {
    const QString dir = freshDir(QStringLiteral("video"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 25, &error), qPrintable(error));
    QVERIFY(IpodDatabase::looksLikeIpod(dir));

    Session s(dir);
    QVERIFY2(s.snapshot, qPrintable(s.error));
    QCOMPARE(s.snapshot->tracks.size(), 25);
    QCOMPARE(s.snapshot->device.generation, QStringLiteral("iPod video (5.5th gen)"));
    QVERIFY2(s.snapshot->device.canWrite, qPrintable(s.snapshot->device.writeBlocker));
    QVERIFY(!s.snapshot->device.isDrive);
    QCOMPARE(s.snapshot->playlists.first().kind, Playlist::Kind::Master);
}

void CoreTest::browseIndexesMatchJumpTables() {
    const QString dir = freshDir(QStringLiteral("browse-indexes"));
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 0, &error), qPrintable(error));
    const QByteArray sysinfo = test::classicSysInfoXml();
    auto db = parseArtworkFixture(dir, sysinfo);
    QVERIFY(db);

    const QStringList names = {QStringLiteral("zebra"), QStringLiteral("  \"\U0001D468pricot"), QStringLiteral("9 Lives"),
                               QStringLiteral("tHe Banana"), QStringLiteral("apple"), QStringLiteral("\u00c9clair"),
                               QStringLiteral("early"), QStringLiteral("A Cherry"), QStringLiteral("An Avocado"),
                               QStringLiteral("Cedar"), QStringLiteral("A\u0301lpha"), QStringLiteral("!Comet"),
                               QStringLiteral("Fable")};
    for (qsizetype i = 0; i < names.size(); ++i) {
        const QByteArray name = names[i].toUtf8();
        auto* track = itdb_track_new();
        track->title = g_strdup(name.constData());
        track->album = g_strdup(i == 12 ? "tHe Banana" : name.constData());
        track->artist = g_strdup(name.constData());
        track->composer = g_strdup(name.constData());
        track->genre = g_strdup(i == 9 ? "The Delta" : name.constData());
        track->mediatype = ITDB_MEDIATYPE_AUDIO;
        if (i == 9) {
            track->sort_title = g_strdup("The Delta");
            track->sort_album = g_strdup("The Delta");
            track->sort_artist = g_strdup("The Delta");
            track->sort_composer = g_strdup("The Delta");
        } else if (i == 12) {
            track->sort_album = g_strdup("Banana");
            track->track_nr = 1;
        } else if (i == 3) {
            track->sort_album = g_strdup("");
            track->track_nr = 2;
        }
        itdb_track_add(db.get(), track, -1);
        itdb_playlist_add_track(itdb_playlist_mpl(db.get()), track, -1);
    }
    QVERIFY(itdb_write(db.get(), nullptr));

    // Read MHODs directly: libgpod's parser ignores the saved browse indexes.
    QFile file(QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    QVERIFY(bytes.size() >= 24);
    QCOMPARE(bytes.first(4), QByteArray("mhbd"));
    const auto read32 = [](QByteArrayView data, qsizetype offset) {
        return qFromLittleEndian<quint32>(data.data() + offset);
    };
    QByteArrayView playlists;
    for (qsizetype pos = read32(bytes, 4); pos + 16 <= bytes.size();) {
        QCOMPARE(bytes.sliced(pos, 4), QByteArray("mhsd"));
        const qsizetype header = read32(bytes, pos + 4);
        const qsizetype length = read32(bytes, pos + 8);
        QVERIFY(header >= 16 && length >= header && length <= bytes.size() - pos);
        if (read32(bytes, pos + 12) == 2) {
            playlists = QByteArrayView(bytes).sliced(pos + header, length - header);
            break;
        }
        pos += length;
    }
    QVERIFY(playlists.size() >= 12);
    QCOMPARE(playlists.first(4), QByteArrayView("mhlp"));
    const qsizetype master = read32(playlists, 4);
    QVERIFY(master >= 12 && master <= playlists.size() - 24);
    QCOMPARE(playlists.sliced(master, 4), QByteArrayView("mhyp"));
    QCOMPARE(playlists[master + 20], char(1));  // Master playlist.
    QMap<quint32, QByteArrayView> indexes, jumpTables;
    qsizetype pos = master + read32(playlists, master + 4);
    const quint32 mhodCount = read32(playlists, master + 12);
    for (quint32 i = 0; i < mhodCount; ++i) {
        QVERIFY(pos <= playlists.size() - 24);
        QCOMPARE(playlists.sliced(pos, 4), QByteArrayView("mhod"));
        const qsizetype length = read32(playlists, pos + 8);
        QVERIFY(length >= 24 && length <= playlists.size() - pos);
        const auto mhod = playlists.sliced(pos, length);
        const quint32 type = read32(mhod, 12);
        if (type == 52 || type == 53) {
            QVERIFY(length >= (type == 52 ? 72 : 40));
            auto& records = type == 52 ? indexes : jumpTables;
            const quint32 sortType = read32(mhod, 24);
            QVERIFY(!records.contains(sortType));
            records.insert(sortType, mhod);
        }
        pos += length;
    }

    struct BrowseOrder {
        quint32 sortType;
        QList<quint32> tracks;
        QByteArray initials;
    };
    const QList<quint32> namedOrder = {10, 4, 1, 8, 3, 7, 11, 6, 5, 12, 9, 0, 2};
    const BrowseOrder orders[] = {
        {4, {10, 4, 1, 8, 12, 3, 7, 11, 6, 5, 9, 0, 2}, "AAAABBCCEETZ0"}, // Album
        {3, namedOrder, "AAAABCCEEFTZ0"}, // Title
        {5, namedOrder, "AAAABCCEEFTZ0"}, // Artist
        {7, {7, 10, 8, 4, 1, 11, 6, 5, 12, 3, 9, 0, 2}, "AAAAACEEFTTZ0"}, // Genre
        {18, namedOrder, "AAAABCCEEFTZ0"}, // Composer
    };
    for (const auto& order : orders) {
        QVERIFY(indexes.contains(order.sortType) && jumpTables.contains(order.sortType));
        const auto index = indexes.value(order.sortType);
        QCOMPARE(index.size(), 72 + 4 * names.size());
        QCOMPARE(read32(index, 28), quint32(names.size()));
        QList<quint32> actual;
        for (qsizetype i = 0; i < names.size(); ++i)
            actual.append(read32(index, 72 + 4 * i));
        QCOMPARE(actual, order.tracks);

        const auto jump = jumpTables.value(order.sortType);
        quint32 section = 0;
        for (qsizetype start = 0; start < order.initials.size();) {
            qsizetype end = start + 1;
            while (end < order.initials.size() && order.initials[end] == order.initials[start])
                ++end;
            const qsizetype offset = 40 + 12 * section++;
            QVERIFY(offset + 12 <= jump.size());
            QCOMPARE(qFromLittleEndian<quint16>(jump.data() + offset), quint16(order.initials[start]));
            QCOMPARE(read32(jump, offset + 4), quint32(start));
            QCOMPARE(read32(jump, offset + 8), quint32(end - start));
            start = end;
        }
        QCOMPARE(read32(jump, 28), section);
        QCOMPARE(jump.size(), 40 + 12 * section);
    }
}

void CoreTest::renamesIpodAndRetainsBackups() {
    const QString dir = freshDir(QStringLiteral("rename"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 3, &error), qPrintable(error));
    Session session(dir);
    QVERIFY2(session.snapshot, qPrintable(session.error));
    QVERIFY(session.snapshot->device.serial.isEmpty());
    const QString oldName = session.snapshot->device.name;
    const quint64 masterId = session.snapshot->playlists.first().id;

    ChangeSet change;
    change.deviceName = QStringLiteral("  Matt's iPod  ");
    QVERIFY(!change.isEmpty());
    const ChangeResult result = session.apply(change);
    QVERIFY2(result.ok, qPrintable(result.message));
    QCOMPARE(session.snapshot->device.name, QStringLiteral("Matt's iPod"));
    QCOMPARE(session.snapshot->playlists.first().id, masterId);
    QCOMPARE(session.snapshot->playlists.first().trackIndexes.size(), 3);

    const Session reopened(dir);
    QVERIFY2(reopened.snapshot, qPrintable(reopened.error));
    QCOMPARE(reopened.snapshot->device.name, QStringLiteral("Matt's iPod"));
    QCOMPARE(reopened.snapshot->device.backupKey, oldName);
    const auto backups = BackupManager::list(reopened.snapshot->device.backupKey);
    QVERIFY(std::any_of(backups.cbegin(), backups.cend(), [&](const BackupInfo& backup) {
        return backup.path == result.backupPath;
    }));

    const Session beforeRename(result.backupPath);
    QVERIFY2(beforeRename.snapshot, qPrintable(beforeRename.error));
    QCOMPARE(beforeRename.snapshot->device.name, oldName);
}

void CoreTest::sysInfoValuesAreParsed() {
    const auto values = SysInfoReader::topLevelValues(test::classicSysInfoXml());
    QCOMPARE(values.value(QStringLiteral("SerialNumber")), QStringLiteral("TEST0000YMV"));
    QCOMPARE(values.value(QStringLiteral("FireWireGUID")), QStringLiteral("000A270012345678"));
    QCOMPARE(values.value(QStringLiteral("VisibleBuildID")), QStringLiteral("1.1.2"));
    QVERIFY(!values.contains(QStringLiteral("FormatId")));  // nested values are skipped
}

void CoreTest::transcoderKnowsFormats() {
    QVERIFY(Transcoder::isNativeFormat(QStringLiteral("a.MP3")));
    QVERIFY(Transcoder::isNativeFormat(QStringLiteral("a.m4a")));
    QVERIFY(!Transcoder::isNativeFormat(QStringLiteral("a.flac")));
    QVERIFY(Transcoder::isSupportedInput(QStringLiteral("a.opus")));
    QVERIFY(!Transcoder::isSupportedInput(QStringLiteral("a.txt")));
    QVERIFY(Transcoder::isLossless(QStringLiteral("a.flac")));
    QVERIFY(!Transcoder::isLossless(QStringLiteral("a.ogg")));

    AddOptions options;
    const QString alac = QStringLiteral("Apple Lossless audio file");
    const QString aac = QStringLiteral("AAC audio file");
    auto decision = [&](const QString& path, const QString& audioType = {}) {
        return Transcoder::conversionFor(path, audioType, 44100, options);
    };
    QCOMPARE(decision(QStringLiteral("a.m4a"), alac).target, AudioTarget::Copy);
    QCOMPARE(decision(QStringLiteral("a.wav")).target, AudioTarget::Copy);
    QCOMPARE(decision(QStringLiteral("a.flac")).target, AudioTarget::Alac);
    options.losslessTarget = LosslessTarget::Aac;
    QCOMPARE(decision(QStringLiteral("a.flac")).bitrateKbps, 256);
    QCOMPARE(decision(QStringLiteral("a.m4a"), alac).target, AudioTarget::Copy);
    options.losslessTarget = LosslessTarget::Alac;
    options.losslessAacBitrateKbps = 192;
    QCOMPARE(decision(QStringLiteral("a.m4a"), alac).bitrateKbps, 192);
    for (const QString& path : {QStringLiteral("a.wav"), QStringLiteral("a.aiff"), QStringLiteral("a.flac")}) {
        const auto conversion = decision(path);
        QCOMPARE(conversion.target, AudioTarget::Aac);
        QCOMPARE(conversion.bitrateKbps, 192);
        QCOMPARE(conversion.losslessAacBitrateKbps, 192);
    }
    QCOMPARE(decision(QStringLiteral("a.m4a"), aac).target, AudioTarget::Copy);
    QCOMPARE(decision(QStringLiteral("a.m4b"), aac).target, AudioTarget::Copy);
    QCOMPARE(decision(QStringLiteral("a.mp3")).target, AudioTarget::Copy);
    // Unsupported lossy formats still use the ordinary compatibility conversion.
    QCOMPARE(decision(QStringLiteral("a.ogg")).target, AudioTarget::Aac);
    QCOMPARE(decision(QStringLiteral("a.ogg")).bitrateKbps, 256);
    QCOMPARE(decision(QStringLiteral("a.ogg")).losslessAacBitrateKbps, 0);

    // iPod shuffle: AIFF has no iTunesSD type, and the 1st/2nd gen can't
    // play Apple Lossless.
    options = AddOptions();
    options.aiffSupported = false;
    QCOMPARE(decision(QStringLiteral("a.aiff")).target, AudioTarget::Alac);
    QCOMPARE(decision(QStringLiteral("a.wav")).target, AudioTarget::Copy);
    options.alacSupported = false;
    QCOMPARE(decision(QStringLiteral("a.m4a"), alac).target, AudioTarget::Aac);
    QCOMPARE(decision(QStringLiteral("a.flac")).target, AudioTarget::Aac);
    QCOMPARE(decision(QStringLiteral("a.aiff")).target, AudioTarget::Aac);
    QCOMPARE(decision(QStringLiteral("a.m4a"), aac).target, AudioTarget::Copy);
}

void CoreTest::mediaFilesSurviveFailedDatabaseWrite() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = freshDir(QStringLiteral("failed-db-write"));
    const QString source = m_tmp.filePath(QStringLiteral("failed-db-write.mp3"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));
    QVERIFY2(test::makeAudio(source,
                             {QStringLiteral("-f"), QStringLiteral("lavfi"),
                              QStringLiteral("-i"), QStringLiteral("sine=duration=1"),
                              QStringLiteral("-c:a"), QStringLiteral("libmp3lame")},
                             &error), qPrintable(error));

    Session s(dir);
    ChangeSet seed;
    seed.addFiles << source;
    QVERIFY2(s.apply(seed).ok, qPrintable(s.result.message));
    QCOMPARE(s.snapshot->tracks.size(), 1);
    const Track original = s.snapshot->tracks.front();
    const QString oldFile = original.filePath(dir);
    const QString music = QDir(dir).filePath(QStringLiteral("iPod_Control/Music"));
    auto countMedia = [&] {
        QDirIterator it(music, {QStringLiteral("*.mp3")}, QDir::Files, QDirIterator::Subdirectories);
        int count = 0;
        while (it.hasNext()) {
            it.next();
            ++count;
        }
        return count;
    };
    QCOMPARE(countMedia(), 1);
    QDir control(QDir(dir).filePath(QStringLiteral("iPod_Control")));
    bool blockedWrite = false;
    int filesAtWrite = 0;
    connect(&s.session, &DeviceSession::progress, this, [&](const QString& message, int, int) {
        if (!message.startsWith(QStringLiteral("Writing the iPod database"))) return;
        filesAtWrite = countMedia();
        blockedWrite = control.rename(QStringLiteral("iTunes"), QStringLiteral("iTunes-hidden"));
    });

    ChangeSet change;
    change.deleteTracks << original.id;
    change.addFiles << source;
    change.addOptions.skipDuplicates = false;
    QVERIFY(!s.apply(change).ok);
    QVERIFY(blockedWrite);
    QVERIFY(control.rename(QStringLiteral("iTunes-hidden"), QStringLiteral("iTunes")));
    QCOMPARE(filesAtWrite, 2);
    QVERIFY(QFileInfo::exists(oldFile));
    QCOMPARE(countMedia(), 1);

    Session reopened(dir);
    QVERIFY2(reopened.snapshot, qPrintable(reopened.error));
    QCOMPARE(reopened.snapshot->tracks.size(), 1);
    QCOMPARE(reopened.snapshot->tracks.front().id, original.id);
}

void CoreTest::addsAndConvertsSongs() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = freshDir(QStringLiteral("add"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 3, &error), qPrintable(error));

    // Non-ASCII folder and file names, with spaces.
    const QString media = m_tmp.filePath(QStringLiteral("Músic Fïles/Ålbum"));
    const QString cover = m_tmp.filePath(QStringLiteral("cover.png"));
    {
        QFile f(cover);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(test::pngData(QColor(0x30, 0x64, 0xc8)));
    }
    auto sine = [](int hz, int seconds, int rate = 44100) {
        return QStringList{QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                           QStringLiteral("sine=frequency=%1:duration=%2:sample_rate=%3").arg(hz).arg(seconds).arg(rate)};
    };
    auto meta = [](const QString& title, int track) {
        return QStringList{QStringLiteral("-metadata"), QStringLiteral("title=") + title,
                           QStringLiteral("-metadata"), QStringLiteral("artist=Tëst Ärtist"),
                           QStringLiteral("-metadata"), QStringLiteral("album=Tëst Album"),
                           QStringLiteral("-metadata"), QStringLiteral("track=%1").arg(track)};
    };
    QVERIFY2(test::makeAudio(media + QStringLiteral("/01 MP3 ü.mp3"),
                             sine(440, 3) + QStringList{QStringLiteral("-c:a"), QStringLiteral("libmp3lame")} +
                                 meta(QStringLiteral("MP3 Song"), 1),
                             &error),
             qPrintable(error));
    QVERIFY2(test::makeAudio(media + QStringLiteral("/02 FLAC.flac"),
                             sine(523, 3) + QStringList{QStringLiteral("-i"), cover, QStringLiteral("-map"),
                                                        QStringLiteral("0"), QStringLiteral("-map"), QStringLiteral("1"),
                                                        QStringLiteral("-c:a"), QStringLiteral("flac"),
                                                        QStringLiteral("-disposition:v"), QStringLiteral("attached_pic")} +
                                 meta(QStringLiteral("FLAC Song"), 2),
                             &error),
             qPrintable(error));
    QVERIFY2(test::makeAudio(media + QStringLiteral("/03 Ogg.ogg"),
                             sine(659, 3) + QStringList{QStringLiteral("-c:a"), QStringLiteral("libvorbis")} +
                                 meta(QStringLiteral("Ogg Song"), 3),
                             &error),
             qPrintable(error));
    QVERIFY2(test::makeAudio(media + QStringLiteral("/04 HiRes.flac"),
                             sine(784, 3, 96000) + QStringList{QStringLiteral("-c:a"), QStringLiteral("flac"),
                                                               QStringLiteral("-sample_fmt"), QStringLiteral("s32")} +
                                 meta(QStringLiteral("HiRes Song"), 4),
                             &error),
             qPrintable(error));
    QVERIFY2(test::makeAudio(media + QStringLiteral("/05 Opus.opus"),
                             sine(587, 3) + QStringList{QStringLiteral("-c:a"), QStringLiteral("libopus")} +
                                 meta(QStringLiteral("Opus Song"), 5),
                             &error),
             qPrintable(error));
    QVERIFY2(test::makeAudio(media + QStringLiteral("/06 WMA.wma"),
                             sine(698, 3) + QStringList{QStringLiteral("-c:a"), QStringLiteral("wmav2")} +
                                 meta(QStringLiteral("WMA Song"), 6),
                             &error),
             qPrintable(error));

    AudioTags tags;
    QVERIFY(TagReader::read(media + QStringLiteral("/02 FLAC.flac"), &tags));
    QCOMPARE(tags.artist, QStringLiteral("Tëst Ärtist"));
    QVERIFY(!tags.artwork.isEmpty());

    Session s(dir);
    ChangeSet set;
    for (const QString& f : QDir(media).entryList(QDir::Files, QDir::Name)) set.addFiles << QDir(media).filePath(f);
    const ChangeResult r = s.apply(set);
    QVERIFY2(r.ok, qPrintable(r.message + u'\n' + r.warnings.join(u'\n')));
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(u'\n')));
    QCOMPARE(s.snapshot->tracks.size(), 9);

    const Track* mp3 = s.find(QStringLiteral("MP3 Song"));
    const Track* flac = s.find(QStringLiteral("FLAC Song"));
    const Track* ogg = s.find(QStringLiteral("Ogg Song"));
    const Track* hires = s.find(QStringLiteral("HiRes Song"));
    const Track* opus = s.find(QStringLiteral("Opus Song"));
    const Track* wma = s.find(QStringLiteral("WMA Song"));
    QVERIFY(mp3 && flac && ogg && hires && opus && wma);
    QCOMPARE(mp3->fileType, QStringLiteral("MPEG audio file"));
    QCOMPARE(flac->fileType, QStringLiteral("Apple Lossless audio file"));
    QCOMPARE(ogg->fileType, QStringLiteral("AAC audio file"));
    QCOMPARE(opus->fileType, QStringLiteral("AAC audio file"));
    QCOMPARE(wma->fileType, QStringLiteral("AAC audio file"));
    QCOMPARE(hires->sampleRate, 44100);
    QCOMPARE(mp3->artist, QStringLiteral("Tëst Ärtist"));
    for (const Track* t : {mp3, flac, ogg, hires, opus, wma}) {
        QVERIFY2(QFileInfo::exists(t->filePath(dir)), qPrintable(t->title));
        QVERIFY(t->lengthMs > 2500);
    }
    QVERIFY(flac->hasArtwork);
    QVERIFY(closeTo(centerColor(s.artworkOf(flac->id)), QColor(0x30, 0x64, 0xc8)));
}

void CoreTest::skipsDuplicates() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = m_tmp.filePath(QStringLiteral("add"));  // from addsAndConvertsSongs
    if (!IpodDatabase::looksLikeIpod(dir)) QSKIP("depends on addsAndConvertsSongs");
    Session s(dir);
    const auto trackCount = s.snapshot->tracks.size();
    ChangeSet set;
    set.addFiles << m_tmp.filePath(QStringLiteral("Músic Fïles/Ålbum/01 MP3 ü.mp3"));
    const ChangeResult r = s.apply(set);
    QVERIFY(r.ok);
    QCOMPARE(r.message, QStringLiteral("No changes were needed"));
    QCOMPARE(s.snapshot->tracks.size(), trackCount);
}

void CoreTest::addsDifferentAlbumEditions() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = freshDir(QStringLiteral("editions"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));
    const QString remaster = m_tmp.filePath(QStringLiteral("Jail remaster.mp3"));
    const QString deluxe = m_tmp.filePath(QStringLiteral("Jail deluxe.mp3"));
    const QString artist = QStringLiteral("Kanye West");
    const QString title = QStringLiteral("Jail");
    QVERIFY2(makeTaggedMp3(remaster, title, &error, artist, 4, QStringLiteral("Donda (Audiophile Fan Remaster)")),
             qPrintable(error));
    QVERIFY2(makeTaggedMp3(deluxe, title, &error, artist, 4, QStringLiteral("Donda (Deluxe)")), qPrintable(error));
    Session session(dir);
    ChangeSet add;
    add.addFiles = {remaster, deluxe, remaster};
    auto result = session.apply(add);
    QVERIFY2(result.ok, qPrintable(result.message));
    QCOMPARE(result.warnings.size(), 1);
    QCOMPARE(session.snapshot->tracks.size(), 2);
    QVERIFY(!session.playlist(QStringLiteral("Possible Duplicates")));
    add.addFiles = {remaster, deluxe};
    result = session.apply(add);
    QVERIFY2(result.ok, qPrintable(result.message));
    QCOMPARE(result.warnings.size(), 2);
    QCOMPARE(session.snapshot->tracks.size(), 2);
}

void CoreTest::editsPersist() {
    const QString dir = freshDir(QStringLiteral("edit"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 5, &error), qPrintable(error));
    quint64 id = 0;
    {
        Session s(dir);
        const Track* t = s.find(QStringLiteral("Song 1"));
        QVERIFY(t);
        id = t->id;
        TrackEdit edit;
        edit.trackIds << id;
        edit.fields.insert(TrackField::Title, QStringLiteral("Renamed — ✓"));
        edit.fields.insert(TrackField::Year, 1999);
        edit.fields.insert(TrackField::Rating, 4);
        edit.fields.insert(TrackField::Compilation, true);
        ChangeSet set;
        set.edits << edit;
        QVERIFY(s.apply(set).ok);
    }
    Session reopened(dir);
    const Track* t = reopened.find(QStringLiteral("Renamed — ✓"));
    QVERIFY(t);
    QCOMPARE(t->id, id);
    QCOMPARE(t->year, 1999);
    QCOMPARE(t->rating, 4);
    QVERIFY(t->compilation);
}

void CoreTest::artworkSurvivesUnrelatedWrites() {
    // Regression for libgpod patches 0003-0005.
    const QString dir = freshDir(QStringLiteral("art"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 4, &error), qPrintable(error));
    const QString blue = m_tmp.filePath(QStringLiteral("blue.png"));
    const QString red = m_tmp.filePath(QStringLiteral("red.png"));
    for (const auto& [path, color] : {std::pair{blue, QColor(0x30, 0x64, 0xc8)}, std::pair{red, QColor(0xc8, 0x30, 0x20)}}) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(test::pngData(color));
    }

    Session s(dir);
    const quint64 a = s.find(QStringLiteral("Song 1"))->id;
    const quint64 b = s.find(QStringLiteral("Song 2"))->id;
    auto setArt = [&](quint64 id, const QString& file) {
        TrackEdit e;
        e.trackIds << id;
        e.artworkFile = file;
        ChangeSet set;
        set.edits << e;
        return s.apply(set).ok;
    };
    QVERIFY(setArt(a, blue));
    QVERIFY(setArt(b, red));

    // Unrelated change: rename a third song.
    TrackEdit rename;
    rename.trackIds << s.find(QStringLiteral("Song 3"))->id;
    rename.fields.insert(TrackField::Title, QStringLiteral("Song 3b"));
    ChangeSet set;
    set.edits << rename;
    QVERIFY(s.apply(set).ok);

    Session reopened(dir);
    QVERIFY(closeTo(centerColor(reopened.artworkOf(a)), QColor(0x30, 0x64, 0xc8)));
    QVERIFY(closeTo(centerColor(reopened.artworkOf(b)), QColor(0xc8, 0x30, 0x20)));

    // Deleting one song keeps the other's artwork.
    ChangeSet del;
    del.deleteTracks << a;
    QVERIFY(reopened.apply(del).ok);
    QVERIFY(closeTo(centerColor(reopened.artworkOf(b)), QColor(0xc8, 0x30, 0x20)));
}

void CoreTest::artworkAppendsOneSet() {
    const QString dir = freshDir(QStringLiteral("artwork-append"));
    const QByteArray xml = test::classicSysInfoXml();
    const QColor colors[] = {QColor(0x30, 0x64, 0xc8), QColor(0xc8, 0x30, 0x20), QColor(0x30, 0xa0, 0x40)};
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 300, &error), qPrintable(error));
    const auto before = thumbnailFiles(dir);
    QVERIFY(!before.isEmpty());

    auto db = parseArtworkFixture(dir, xml);
    QVERIFY(db);
    QVERIFY(setArtwork(addArtworkTrack(db.get(), "New song", "New album"), colors[0]));
    QVERIFY(itdb_write(db.get(), nullptr));

    const auto after = thumbnailFiles(dir);
    QCOMPARE(after.keys(), before.keys());
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        const auto& previous = it.value();
        const auto& current = after[it.key()];
        QVERIFY(current.startsWith(previous));
        QVERIFY(current.size() > previous.size());
    }
    constexpr qsizetype thumbSet = 2 * (128 * 128 + 320 * 320);
    const qsizetype growth = thumbnailBytes(after) - thumbnailBytes(before);
    qInfo() << "Existing .ithmb bytes:" << thumbnailBytes(before) << "appended bytes:" << growth;
    QCOMPARE(growth, thumbSet);

    db = parseArtworkFixture(dir, xml);
    QVERIFY(db);
    int count = 0;
    for (GList* link = db->tracks; link; link = link->next, ++count) {
        auto* track = static_cast<Itdb_Track*>(link->data);
        QVERIFY2(closeTo(trackArtworkColor(track), colors[count % 3]), track->title);
    }
    QCOMPARE(count, 301);

    // A replacement below the threshold also leaves the old bytes in place.
    QVERIFY(setArtwork(static_cast<Itdb_Track*>(g_list_last(db->tracks)->data), colors[2]));
    QVERIFY(itdb_write(db.get(), nullptr));
    const auto replaced = thumbnailFiles(dir);
    QCOMPARE(replaced.keys(), after.keys());
    for (auto it = after.cbegin(); it != after.cend(); ++it)
        QVERIFY(replaced[it.key()].startsWith(it.value()));
    QCOMPARE(thumbnailBytes(replaced) - thumbnailBytes(after), thumbSet);
    db = parseArtworkFixture(dir, xml);
    QVERIFY(db);
    QVERIFY(closeTo(trackArtworkColor(static_cast<Itdb_Track*>(g_list_last(db->tracks)->data)), colors[2]));
}

void CoreTest::sparseArtworkCompactsAfterReplacement() {
    const QString dir = freshDir(QStringLiteral("artwork-compact"));
    const QByteArray xml = test::classicSysInfoXml();
    const QColor blue(0x30, 0x64, 0xc8), red(0xc8, 0x30, 0x20), green(0x30, 0xa0, 0x40);
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 0, &error), qPrintable(error));
    auto db = parseArtworkFixture(dir, xml);
    QVERIFY(db);
    auto* owner = addArtworkTrack(db.get(), "Owner", "Shared");
    auto* alias = addArtworkTrack(db.get(), "Alias", "Shared");
    auto* edited = addArtworkTrack(db.get(), "Edited", "Separate");
    auto* survivor = addArtworkTrack(db.get(), "Survivor", "Separate");
    QVERIFY(setArtwork(owner, blue));
    QVERIFY(setArtwork(alias, blue));
    QVERIFY(setArtwork(edited, red));
    QVERIFY(setArtwork(survivor, green));
    QVERIFY(itdb_write(db.get(), nullptr));
    QCOMPARE(owner->mhii_link, alias->mhii_link);
    QVERIFY(owner->mhii_link != edited->mhii_link);
    const qsizetype initialSize = thumbnailBytes(thumbnailFiles(dir));
    constexpr qsizetype thumbSet = 2 * (128 * 128 + 320 * 320);
    QCOMPARE(initialSize, 3 * thumbSet);

    // Drop the original owner before reparsing. The alias must retain its
    // stored thumbnail and become the new owner without another append.
    itdb_playlist_remove_track(itdb_playlist_mpl(db.get()), owner);
    itdb_track_remove(owner);
    QVERIFY(itdb_write(db.get(), nullptr));
    QCOMPARE(thumbnailBytes(thumbnailFiles(dir)), initialSize);

    for (int pass = 0; pass < 3; ++pass) {
        const QColor replacement = pass % 2 == 0 ? blue : red;
        QVERIFY(setArtwork(edited, replacement));
        QVERIFY(itdb_write(db.get(), nullptr));
        QCOMPARE(thumbnailBytes(thumbnailFiles(dir)), initialSize);
        db = parseArtworkFixture(dir, xml);
        QVERIFY(db);
        QCOMPARE(g_list_length(db->tracks), 3u);
        alias = static_cast<Itdb_Track*>(db->tracks->data);
        edited = static_cast<Itdb_Track*>(db->tracks->next->data);
        survivor = static_cast<Itdb_Track*>(db->tracks->next->next->data);
        QVERIFY(closeTo(trackArtworkColor(alias), blue));
        QVERIFY(closeTo(trackArtworkColor(edited), replacement));
        QVERIFY(closeTo(trackArtworkColor(survivor), green));
    }
}

void CoreTest::artworkWriteRejectsTruncatedThumbnail() {
    const QString dir = freshDir(QStringLiteral("artwork-truncate"));
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 2, &error), qPrintable(error));
    auto db = parseArtworkFixture(dir, test::classicSysInfoXml());
    QVERIFY(db);

    const QDir art(QDir(dir).filePath(QStringLiteral("iPod_Control/Artwork")));
    const QStringList names = art.entryList({QStringLiteral("*.ithmb")}, QDir::Files);
    QVERIFY(!names.isEmpty());
    QFile thumbnail(art.filePath(names.first()));
    QVERIFY(thumbnail.open(QIODevice::ReadWrite));
    QVERIFY(thumbnail.resize(thumbnail.size() - 1));
    thumbnail.close();

    QFile artworkDb(art.filePath(QStringLiteral("ArtworkDB")));
    QVERIFY(artworkDb.open(QIODevice::ReadOnly));
    const QByteArray before = artworkDb.readAll();
    artworkDb.close();
    QVERIFY(!itdb_write(db.get(), nullptr));
    QVERIFY(artworkDb.open(QIODevice::ReadOnly));
    QCOMPARE(artworkDb.readAll(), before);
}

void CoreTest::artworkWriteRejectsUnknownFormat() {
    const QString dir = freshDir(QStringLiteral("artwork-unknown"));
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 2, &error), qPrintable(error));
    const auto before = thumbnailFiles(dir);
    QVERIFY(!before.isEmpty());

    QByteArray xml = test::classicSysInfoXml();
    xml.replace("1060", "1999");
    auto db = parseArtworkFixture(dir, xml);
    QVERIFY(db);
    QVERIFY(!itdb_write(db.get(), nullptr));
    QVERIFY(thumbnailFiles(dir) == before);

    db = parseArtworkFixture(dir, test::classicSysInfoXml());
    QVERIFY(db);
    QVERIFY(closeTo(trackArtworkColor(static_cast<Itdb_Track*>(db->tracks->data)), QColor(0x30, 0x64, 0xc8)));
}

void CoreTest::playlistLifecycle() {
    const QString dir = freshDir(QStringLiteral("playlists"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 6, &error), qPrintable(error));
    Session s(dir);
    const quint64 one = s.find(QStringLiteral("Song 1"))->id;
    const quint64 two = s.find(QStringLiteral("Song 2"))->id;
    const quint64 three = s.find(QStringLiteral("Song 3"))->id;

    PlaylistChange create;
    create.kind = PlaylistChange::Kind::Create;
    create.name = QStringLiteral("Road Trip");
    create.trackIds = {one, two, one};
    ChangeSet set;
    set.playlists << create;
    QVERIFY(s.apply(set).ok);
    const Playlist* pl = s.playlist(QStringLiteral("Road Trip"));
    QVERIFY(pl);
    QCOMPARE(pl->trackIndexes.size(), 3);
    const quint64 id = pl->id;

    auto change = [&](PlaylistChange::Kind kind, QList<quint64> ids = {}, const QString& name = {}) {
        PlaylistChange c;
        c.kind = kind;
        c.playlistId = id;
        c.trackIds = ids;
        c.name = name;
        ChangeSet cs;
        cs.playlists << c;
        return s.apply(cs).ok;
    };
    QVERIFY(change(PlaylistChange::Kind::AddTracks, {three}));

    PlaylistChange remove;
    remove.kind = PlaylistChange::Kind::RemoveTracks;
    remove.playlistId = id;
    remove.trackPositions = {2};
    set.playlists = {remove};
    QVERIFY(s.apply(set).ok);
    pl = s.playlist(QStringLiteral("Road Trip"));
    QVERIFY(pl);
    QList<quint64> remaining;
    for (int index : pl->trackIndexes) remaining.append(s.snapshot->tracks[index].id);
    QCOMPARE(remaining, (QList<quint64>{one, two, three}));

    QVERIFY(change(PlaylistChange::Kind::RemoveTracks, {one}));
    QVERIFY(change(PlaylistChange::Kind::Rename, {}, QStringLiteral("Road Trip 2")));

    Session reopened(dir);
    pl = reopened.playlist(QStringLiteral("Road Trip 2"));
    QVERIFY(pl);
    QCOMPARE(pl->trackIndexes.size(), 2);
    QCOMPARE(reopened.snapshot->tracks[pl->trackIndexes[0]].id, two);
    QCOMPARE(reopened.snapshot->tracks[pl->trackIndexes[1]].id, three);

    PlaylistChange del;
    del.kind = PlaylistChange::Kind::Delete;
    del.playlistId = id;
    ChangeSet ds;
    ds.playlists << del;
    QVERIFY(reopened.apply(ds).ok);
    QVERIFY(!reopened.playlist(QStringLiteral("Road Trip 2")));
    QCOMPARE(reopened.snapshot->tracks.size(), 6);  // songs stay
}

void CoreTest::onTheGoPlaylistsSurviveWrite() {
    const QString dir = freshDir(QStringLiteral("on-the-go"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 4, &error), qPrintable(error));
    {
        Session session(dir);
        QVERIFY2(session.snapshot, qPrintable(session.error));
        ChangeSet change;
        PlaylistChange playlist;
        playlist.name = QStringLiteral("On-The-Go 1");
        playlist.trackIds << session.snapshot->tracks[1].id;
        change.playlists << playlist;
        const ChangeResult result = session.apply(change);
        QVERIFY2(result.ok, qPrintable(result.message));
    }

    const QString otgPath = QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/OTGPlaylistInfo"));
    const auto writeFile = [](const QString& path, const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    QVERIFY(writeFile(otgPath, onTheGoFile({2, 0, 2})));
    QVERIFY(writeFile(otgPath + QStringLiteral("_1"), onTheGoFile({3})));

    const auto checkPlaylists = [](const Session& session) {
        QVERIFY2(session.snapshot, qPrintable(session.error));
        const QList<QVector<int>> expected{{1}, {2, 0, 2}, {3}};
        for (int i = 0; i < expected.size(); ++i) {
            const Playlist* playlist = session.playlist(QStringLiteral("On-The-Go %1").arg(i + 1));
            QVERIFY(playlist);
            QCOMPARE(playlist->kind, Playlist::Kind::Normal);
            QCOMPARE(playlist->trackIndexes, expected[i]);
        }
        QCOMPARE(session.snapshot->playlists.size(), 4);  // master and three playlists
    };
    Session session(dir);
    checkPlaylists(session);
    QVERIFY(QFile::exists(otgPath));  // Opening only reads the pending list.
    QVERIFY(session.snapshot);
    ChangeSet change;
    TrackEdit edit;
    edit.trackIds << session.snapshot->tracks.first().id;
    edit.fields.insert(TrackField::Genre, QStringLiteral("Jazz"));
    change.edits << edit;
    const ChangeResult result = session.apply(change);
    QVERIFY2(result.ok, qPrintable(result.message));
    QVERIFY(!QFile::exists(otgPath));
    checkPlaylists(Session(dir));
}

void CoreTest::deleteRemovesFileAndEntries() {
    const QString dir = freshDir(QStringLiteral("delete"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 4, &error), qPrintable(error));
    Session s(dir);
    const Track victim = *s.find(QStringLiteral("Song 2"));
    // Give the song a real file and put it in a playlist.
    const QString file = victim.filePath(dir);
    QDir().mkpath(QFileInfo(file).absolutePath());
    {
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("x");
    }
    PlaylistChange create;
    create.kind = PlaylistChange::Kind::Create;
    create.name = QStringLiteral("Mix");
    create.trackIds = {victim.id};
    ChangeSet cs;
    cs.playlists << create;
    QVERIFY(s.apply(cs).ok);

    ChangeSet del;
    del.deleteTracks << victim.id;
    QVERIFY(s.apply(del).ok);
    QVERIFY(!QFileInfo::exists(file));
    QCOMPARE(s.snapshot->tracks.size(), 3);
    QCOMPARE(s.playlist(QStringLiteral("Mix"))->trackIndexes.size(), 0);
}

void CoreTest::playCountsAreMergedOnce() {
    // Regression for libgpod patch 0007: a stale "Play Counts.bak" made the
    // save fail on Windows, leaving merged plays to be counted again.
    const QString dir = freshDir(QStringLiteral("plays"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 3, &error), qPrintable(error));
    const QString itunes = QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes"));
    const QByteArray counts = playCountsFile({2, 0, 1}, 1750000000u);
    for (const QString& name : {QStringLiteral("Play Counts"), QStringLiteral("Play Counts.bak")}) {
        QFile f(QDir(itunes).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(counts);
    }

    {
        Session s(dir);
        QVERIFY2(s.snapshot, qPrintable(s.error));
        int recent = 0;
        for (const Track& t : s.snapshot->tracks) recent += t.recentPlayCount;
        QCOMPARE(recent, 3);

        // The plays can be exported for scrobbling.
        const QString log = m_tmp.filePath(QStringLiteral("scrobbler.log"));
        QCOMPARE(Exporter::writeScrobblerLog(s.snapshot->tracks, log, nullptr), 3);

        TrackEdit e;
        e.trackIds << s.snapshot->tracks[1].id;
        e.fields.insert(TrackField::Genre, QStringLiteral("Changed"));
        ChangeSet set;
        set.edits << e;
        const ChangeResult r = s.apply(set);
        QVERIFY2(r.ok, qPrintable(r.message));
    }
    QVERIFY(!QFileInfo::exists(QDir(itunes).filePath(QStringLiteral("Play Counts"))));

    Session reopened(dir);
    int total = 0, recent = 0;
    for (const Track& t : reopened.snapshot->tracks) {
        total += t.playCount;
        recent += t.recentPlayCount;
    }
    QCOMPARE(total, 3);  // merged once, not twice
    QCOMPARE(recent, 0);
}

void CoreTest::classicArtworkSurvivesWrite() {
    // Regression for libgpod patch 0006: on an iPod whose device information
    // is only available over USB, a write deleted all album art.
    const QString dir = freshDir(QStringLiteral("classic"));
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 6, &error), qPrintable(error));
    const QString xmlFile = m_tmp.filePath(QStringLiteral("classic-sysinfo.xml"));
    {
        QFile f(xmlFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(test::classicSysInfoXml());
    }
    qputenv("MAMPOD_SYSINFO_XML", xmlFile.toUtf8());

    auto schemeOf = [&] {
        QFile db(QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB")));
        return db.open(QIODevice::ReadOnly) ? int(uchar(db.read(0x32)[0x30])) : -1;
    };
    QCOMPARE(schemeOf(), 1);  // the fixture itself is signed with hash58

    const QDir artwork(QDir(dir).filePath(QStringLiteral("iPod_Control/Artwork")));
    const QStringList before = artwork.entryList({QStringLiteral("*.ithmb")}, QDir::Files);
    QVERIFY(!before.isEmpty());

    {
        Session s(dir);
        QVERIFY2(s.snapshot, qPrintable(s.error));
        QCOMPARE(s.snapshot->device.generation, QStringLiteral("iPod classic (6th gen)"));
        QVERIFY2(s.snapshot->device.canWrite, qPrintable(s.snapshot->device.writeBlocker));
        PlaylistChange create;
        create.kind = PlaylistChange::Kind::Create;
        create.name = QStringLiteral("After");
        ChangeSet set;
        set.playlists << create;
        QVERIFY(s.apply(set).ok);
    }

    QCOMPARE(artwork.entryList({QStringLiteral("*.ithmb")}, QDir::Files), before);
    Session reopened(dir);
    QVERIFY(reopened.playlist(QStringLiteral("After")));
    QVERIFY(closeTo(centerColor(reopened.artworkOf(reopened.snapshot->tracks[0].id)), QColor(0x30, 0x64, 0xc8)));
    QVERIFY(closeTo(centerColor(reopened.artworkOf(reopened.snapshot->tracks[1].id)), QColor(0xc8, 0x30, 0x20)));

    // The database is signed with the hash58 checksum.
    QFile db(QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB")));
    QVERIFY(db.open(QIODevice::ReadOnly));
    const QByteArray header = db.read(0x6c);
    QCOMPARE(int(uchar(header[0x30])), 1);  // hashing scheme: hash58
    QVERIFY(header.mid(0x58, 20) != QByteArray(20, '\0'));
}

void CoreTest::writesBlockedWhenArtworkUnreadable() {
    const QString dir = m_tmp.filePath(QStringLiteral("classic"));
    if (!IpodDatabase::looksLikeIpod(dir)) QSKIP("depends on classicArtworkSurvivesWrite");
    // Device information without any album-art formats: libgpod cannot read
    // the artwork, so writing must be refused instead of deleting it.
    QByteArray xml = test::classicSysInfoXml();
    xml.replace(xml.indexOf("<key>AlbumArt</key>"), xml.indexOf("</array>") + 8 - xml.indexOf("<key>AlbumArt</key>"),
                QByteArray());
    const QString xmlFile = m_tmp.filePath(QStringLiteral("no-art-sysinfo.xml"));
    {
        QFile f(xmlFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(xml);
    }
    qputenv("MAMPOD_SYSINFO_XML", xmlFile.toUtf8());
    Session s(dir);
    QVERIFY(s.snapshot);
    QVERIFY(!s.snapshot->device.canWrite);
    QVERIFY(s.snapshot->device.writeBlocker.contains(QStringLiteral("album art")));
    ChangeSet set;
    PlaylistChange c;
    c.name = QStringLiteral("Should not be written");
    set.playlists << c;
    QVERIFY(!s.apply(set).ok);
}

void CoreTest::remembersIpodsOverRemoteDesktop() {
    // Over Remote Desktop, Windows refuses the direct read of the device
    // information. mamPod then uses what it remembered from an earlier read.
    const QString dir = freshDir(QStringLiteral("remembered"));
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(dir, 2, &error), qPrintable(error));
    const QString remembered = QDir(DeviceInfoCache::directory()).filePath(QStringLiteral("TEST0000YMV.xml"));
    QFile::remove(remembered);
    qputenv("MAMPOD_DEVICE_SERIAL", "test0000ymv");

    {  // Refused, nothing remembered yet: read-only, with an explanation.
        qputenv("MAMPOD_SYSINFO_DENIED", "1");
        Session s(dir);
        QVERIFY2(s.snapshot, qPrintable(s.error));
        QVERIFY(!s.snapshot->device.canWrite);
        QVERIFY2(s.snapshot->device.writeBlocker.contains(QStringLiteral("Remote Desktop")),
                 qPrintable(s.snapshot->device.writeBlocker));
        QVERIFY(!QFileInfo::exists(remembered));
        qunsetenv("MAMPOD_SYSINFO_DENIED");
    }

    const QString xmlFile = m_tmp.filePath(QStringLiteral("remembered-sysinfo.xml"));
    {
        QFile f(xmlFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(test::classicSysInfoXml());
    }
    {  // A successful read (at the computer) is remembered.
        qputenv("MAMPOD_SYSINFO_XML", xmlFile.toUtf8());
        Session s(dir);
        QVERIFY2(s.snapshot, qPrintable(s.error));
        QVERIFY2(s.snapshot->device.canWrite, qPrintable(s.snapshot->device.writeBlocker));
        QVERIFY(QFileInfo::exists(remembered));
        qunsetenv("MAMPOD_SYSINFO_XML");
    }
    {  // Refused again: the remembered information is used.
        qputenv("MAMPOD_SYSINFO_DENIED", "1");
        Session s(dir);
        QVERIFY2(s.snapshot, qPrintable(s.error));
        QCOMPARE(s.snapshot->device.generation, QStringLiteral("iPod classic (6th gen)"));
        QVERIFY2(s.snapshot->device.canWrite, qPrintable(s.snapshot->device.writeBlocker));
        QCOMPARE(s.snapshot->device.serial, QStringLiteral("TEST0000YMV"));
        PlaylistChange create;
        create.kind = PlaylistChange::Kind::Create;
        create.name = QStringLiteral("Over Remote Desktop");
        ChangeSet set;
        set.playlists << create;
        QVERIFY(s.apply(set).ok);
    }
    {  // Another iPod's information is never used.
        qputenv("MAMPOD_DEVICE_SERIAL", "OTHER000ABC");
        Session s(dir);
        QVERIFY(s.snapshot);
        QVERIFY(!s.snapshot->device.canWrite);
    }
    QVERIFY(DeviceInfoCache::load(QStringLiteral("OTHER000ABC")).isEmpty());
    // Information that names a different serial number is not saved.
    DeviceInfoCache::save(QStringLiteral("OTHER000ABC"), test::classicSysInfoXml());
    QVERIFY(DeviceInfoCache::load(QStringLiteral("OTHER000ABC")).isEmpty());
    QVERIFY(!DeviceInfoCache::load(QStringLiteral("TEST0000YMV")).isEmpty());
}

void CoreTest::backupsAreIncrementalAndRestorable() {
    // A separate backup folder: other tests' writes share the device name.
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("backup-test-data")).toUtf8());
    const QString dir = freshDir(QStringLiteral("backups"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 5, &error), qPrintable(error));
    Session s(dir);
    const QString key = s.snapshot->device.name;
    const int before = static_cast<int>(BackupManager::list(key).size());

    ChangeSet del;
    del.deleteTracks << s.find(QStringLiteral("Song 1"))->id;
    QVERIFY(s.apply(del).ok);
    PlaylistChange c;
    c.name = QStringLiteral("P");
    ChangeSet pl;
    pl.playlists << c;
    QVERIFY(s.apply(pl).ok);

    const QList<BackupInfo> backups = BackupManager::list(key);
    QCOMPARE(backups.size(), before + 2);
    QCOMPARE(backups.first().trackCount, 4);  // newest first: taken after the delete

    // Unchanged files are hard-linked, not copied (Device/ never changes).
    const QString shared = QDir(backups.first().path).filePath(QStringLiteral("iPod_Control/Device/SysInfo"));
    if (QFileInfo::exists(shared)) {
        QVERIFY(std::filesystem::hard_link_count(std::filesystem::path(shared.toStdU16String())) > 1);
    }

    // Restore the backup taken before the delete: the song comes back.
    BackupInfo first;
    for (const BackupInfo& b : backups) {
        if (b.trackCount == 5) first = b;
    }
    QVERIFY(!first.path.isEmpty());
    QVERIFY2(BackupManager::restore(first, dir, &error), qPrintable(error));
    Session reopened(dir);
    QCOMPARE(reopened.snapshot->tracks.size(), 5);

    // A missing payload file must leave the live database and SysInfo alone.
    const QString sysInfo = QStringLiteral("iPod_Control/Device/SysInfo");
    QVERIFY(QFile::remove(QDir(first.path).filePath(sysInfo)));
    QVERIFY(reopened.apply(del).ok);
    QVERIFY(!BackupManager::restore(first, dir, &error));
    QVERIFY(QFileInfo::exists(QDir(dir).filePath(sysInfo)));
    Session afterFailure(dir);
    QVERIFY2(afterFailure.snapshot, qPrintable(afterFailure.error));
    QCOMPARE(afterFailure.snapshot->tracks.size(), 4);
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("data")).toUtf8());
}

void CoreTest::writesBlockedWithoutChecksumVersion() {
    const QString dir = m_tmp.filePath(QStringLiteral("classic"));
    if (!IpodDatabase::looksLikeIpod(dir)) QSKIP("depends on classicArtworkSurvivesWrite");
    // Device information that does not declare the database version: libgpod
    // would write an unsigned database, which the iPod rejects.
    QByteArray xml = test::classicSysInfoXml();
    xml.replace("<key>DBVersion</key><integer>3</integer>", "");
    const QString xmlFile = m_tmp.filePath(QStringLiteral("no-dbversion-sysinfo.xml"));
    {
        QFile f(xmlFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(xml);
    }
    qputenv("MAMPOD_SYSINFO_XML", xmlFile.toUtf8());
    Session s(dir);
    QVERIFY(s.snapshot);
    QVERIFY(!s.snapshot->device.canWrite);
    QVERIFY(s.snapshot->device.writeBlocker.contains(QStringLiteral("sign")));
}

void CoreTest::exporterPathsAndFiles() {
    Track t;
    t.artist = QStringLiteral("AC/DC");
    t.album = QStringLiteral("Back: In Black?");
    t.title = QStringLiteral("Hells Bells*");
    t.trackNumber = 1;
    t.ipodPath = QStringLiteral(":iPod_Control:Music:F01:ABCD.m4a");
    QCOMPARE(Exporter::relativePathFor(t), QStringLiteral("AC_DC/Back_ In Black_/01 Hells Bells_.m4a"));
    t.compilation = true;
    QVERIFY(Exporter::relativePathFor(t).startsWith(QStringLiteral("Compilations/")));

    Track empty;
    empty.ipodPath = QStringLiteral(":iPod_Control:Music:F01:X.mp3");
    QCOMPARE(Exporter::relativePathFor(empty), QStringLiteral("Unknown Artist/Unknown Album/Track.mp3"));

    const QString folder = freshDir(QStringLiteral("export"));
    QVERIFY(Exporter::writeM3u(QStringLiteral("My: List"), {t}, folder, nullptr));
    QFile m3u(QDir(folder).filePath(QStringLiteral("My_ List.m3u8")));
    QVERIFY(m3u.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(m3u.readAll());
    QVERIFY(text.startsWith(QStringLiteral("#EXTM3U")));
    QVERIFY(text.contains(QStringLiteral("Hells Bells_.m4a")));
}

QTEST_MAIN(CoreTest)
void CoreTest::rebuildRepairsDatabase() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = freshDir(QStringLiteral("rebuild-repair"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 3, &error), qPrintable(error));
    const QString music = QDir(dir).filePath(QStringLiteral("iPod_Control/Music"));
    {
        Session s(dir);
        QVERIFY(s.snapshot);
        // Songs 1 and 2 have files; song 3's file is gone.
        for (const QString& title : {QStringLiteral("Song 1"), QStringLiteral("Song 2")}) {
            QVERIFY(writeFile(s.find(title)->filePath(dir), "x"));
        }
        PlaylistChange create;
        create.name = QStringLiteral("Keep Me");
        create.trackIds = {s.find(QStringLiteral("Song 1"))->id};
        ChangeSet cs;
        cs.playlists << create;
        QVERIFY(s.apply(cs).ok);
    }
    // Files the database doesn't list: one tagged, one without tags, plus
    // files that must be ignored.
    QVERIFY2(makeTaggedMp3(music + QStringLiteral("/F05/ORPH.mp3"), QStringLiteral("Lost Song"), &error),
             qPrintable(error));
    QVERIFY(writeFile(music + QStringLiteral("/F07/NOTAGS.mp3"), QByteArray(4096, '\0')));
    // Leftover copies: of the new song, and of Song 1 (Artist 0, 120 s).
    QVERIFY(QFile::copy(music + QStringLiteral("/F05/ORPH.mp3"), music + QStringLiteral("/F06/ORPH.mp3")));
    QVERIFY2(makeTaggedMp3(music + QStringLiteral("/F09/SONG1.mp3"), QStringLiteral("Song 1"), &error,
                           QStringLiteral("Artist 0"), 120, QStringLiteral("Album 1")),
             qPrintable(error));
    QVERIFY(writeFile(music + QStringLiteral("/F05/._ORPH.mp3"), "mac metadata"));
    QVERIFY(writeFile(music + QStringLiteral("/F05/readme.txt"), "not music"));

    Session s(dir);
    const RebuildPlan plan = s.scan(dir);
    QVERIFY2(plan.blocker.isEmpty(), qPrintable(plan.blocker));
    QVERIFY(!plan.fromScratch);
    QCOMPARE(plan.tracksInDatabase, 3);
    QCOMPARE(plan.missingFiles, 1);
    QCOMPARE(plan.filesOnIpod, 6);
    QCOMPARE(plan.filesToAdd.size(), 2);
    QCOMPARE(plan.copies.size(), 2);
    QVERIFY(plan.copiesBytes > 0);

    RebuildPlan chosen = plan;
    chosen.deleteCopies = true;
    const ChangeResult r = s.rebuild(chosen);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(!r.backupPath.isEmpty());
    QCOMPARE(r.warnings.size(), 1);  // the untagged file
    QCOMPARE(s.snapshot->tracks.size(), 4);
    QVERIFY(!s.find(QStringLiteral("Song 3")));
    const Track* lost = s.find(QStringLiteral("Lost Song"));
    QVERIFY(lost);
    QCOMPARE(lost->artist, QStringLiteral("Rescue Band"));
    QVERIFY(lost->lengthMs > 500);
    QCOMPARE(QFileInfo(lost->filePath(dir)).fileName(), QStringLiteral("ORPH.mp3"));
    QVERIFY(s.find(QStringLiteral("NOTAGS")));
    QCOMPARE(s.playlist(QStringLiteral("Keep Me"))->trackIndexes.size(), 1);
    for (const QString& copy : plan.copies) QVERIFY2(!QFileInfo::exists(copy), qPrintable(copy));
    QVERIFY(QFileInfo::exists(lost->filePath(dir)));

    // Written to the iPod, and nothing left to do.
    Session again(dir);
    QVERIFY(again.snapshot);
    QCOMPARE(again.snapshot->tracks.size(), 4);
    const RebuildPlan second = again.scan(dir);
    QVERIFY(second.blocker.isEmpty());
    QVERIFY(!second.hasWork());
}

void CoreTest::rebuildFromScratch() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = freshDir(QStringLiteral("rebuild-scratch"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));
    const QString music = QDir(dir).filePath(QStringLiteral("iPod_Control/Music"));
    QVERIFY2(makeTaggedMp3(music + QStringLiteral("/F01/AAAA.mp3"), QStringLiteral("First"), &error), qPrintable(error));
    QVERIFY2(makeTaggedMp3(music + QStringLiteral("/F02/BBBB.mp3"), QStringLiteral("Second"), &error), qPrintable(error));
    // A damaged database.
    QVERIFY(writeFile(QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB")), QByteArray(512, 'Z')));
    QVERIFY(IpodDatabase::looksLikeIpod(dir));

    Session s(dir);
    QVERIFY(!s.snapshot);
    QVERIFY(!s.error.isEmpty());
    const RebuildPlan plan = s.scan(dir);
    QVERIFY2(plan.blocker.isEmpty(), qPrintable(plan.blocker));
    QVERIFY(plan.fromScratch);
    QVERIFY(!plan.readError.isEmpty());
    QCOMPARE(plan.filesToAdd.size(), 2);

    const ChangeResult r = s.rebuild(plan);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(!r.backupPath.isEmpty());
    // The damaged database is kept in the backup.
    QCOMPARE(QFileInfo(QDir(r.backupPath).filePath(QStringLiteral("iPod_Control/iTunes/iTunesDB"))).size(), 512);
    QVERIFY(s.snapshot);
    QCOMPARE(s.snapshot->tracks.size(), 2);

    Session again(dir);
    QVERIFY2(again.snapshot, qPrintable(again.error));
    QCOMPARE(again.snapshot->tracks.size(), 2);
    QVERIFY(again.find(QStringLiteral("First")));
    QVERIFY(again.find(QStringLiteral("Second")));
}

void CoreTest::rebuildRefusesWithoutMusicFiles() {
    const QString dir = freshDir(QStringLiteral("rebuild-empty"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 3, &error), qPrintable(error));
    Session s(dir);
    const RebuildPlan plan = s.scan(dir);
    // The songs' files are missing, but so is every other file: more likely
    // an unreadable folder than a reason to empty the database.
    QVERIFY(!plan.blocker.isEmpty());
}

void CoreTest::songsAlreadyOnTheIpodGoIntoThePlaylist() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = m_tmp.filePath(QStringLiteral("into-playlist"));
    const QString media = m_tmp.filePath(QStringLiteral("into-playlist-src"));
    freshDir(QStringLiteral("into-playlist"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));
    QStringList files;
    for (int i = 1; i <= 3; ++i) {
        const QString path = media + QStringLiteral("/%1.mp3").arg(i);
        QVERIFY2(test::makeAudio(path,
                                 {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                  QStringLiteral("sine=frequency=%1:duration=5").arg(300 + i * 50),
                                  QStringLiteral("-c:a"), QStringLiteral("libmp3lame"), QStringLiteral("-metadata"),
                                  QStringLiteral("title=Song %1").arg(i), QStringLiteral("-metadata"),
                                  QStringLiteral("artist=Already")},
                                 &error),
                 qPrintable(error));
        files << path;
    }
    Session s(dir);
    QVERIFY(s.snapshot);
    ChangeSet first;
    first.addFiles = {files[0], files[1]};
    first.playlists << PlaylistChange{PlaylistChange::Kind::Create, 0, QStringLiteral("Mix"), {}};
    QVERIFY2(s.apply(first).ok, qPrintable(s.result.message));
    QCOMPARE(s.snapshot->tracks.size(), 2);
    quint64 mix = 0;
    for (const Playlist& p : s.snapshot->playlists) {
        if (p.name == QStringLiteral("Mix")) mix = p.id;
    }
    QVERIFY(mix);

    // Song 2 and 1 are on the iPod already; song 3 isn't.
    ChangeSet set;
    set.addFiles = {files[1], files[2], files[0]};
    set.addToPlaylist = mix;
    const ChangeResult r = s.apply(set);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(QStringLiteral(" | "))));
    QVERIFY2(r.message.contains(QStringLiteral("already on the iPod")), qPrintable(r.message));
    QCOMPARE(s.snapshot->tracks.size(), 3);
    QStringList titles;
    for (const Playlist& p : s.snapshot->playlists) {
        if (p.id != mix) continue;
        for (int index : p.trackIndexes) titles << s.snapshot->tracks[index].title;
    }
    QCOMPARE(titles, (QStringList{QStringLiteral("Song 2"), QStringLiteral("Song 3"), QStringLiteral("Song 1")}));

    // Without a playlist, a song already there is still just skipped.
    ChangeSet again;
    again.addFiles = {files[2]};
    const ChangeResult skipped = s.apply(again);
    QVERIFY(skipped.ok);
    QCOMPARE(skipped.warnings.size(), 1);
    QVERIFY(skipped.warnings.first().contains(QStringLiteral("already on the iPod")));
    QCOMPARE(s.snapshot->tracks.size(), 3);
}

void CoreTest::convertsSeveralSongsAtOnce() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    const QString dir = m_tmp.filePath(QStringLiteral("parallel"));
    QString error;

    // 12 FLACs that all need converting, plus a second copy of one of them.
    const QString media = m_tmp.filePath(QStringLiteral("parallel-src"));
    QStringList files;
    for (int i = 1; i <= 12; ++i) {
        const QString path = media + QStringLiteral("/%1 Song.flac").arg(i, 2, 10, QLatin1Char('0'));
        QVERIFY2(test::makeAudio(path,
                                 {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                  QStringLiteral("sine=frequency=%1:duration=20").arg(200 + i * 40),
                                  QStringLiteral("-c:a"), QStringLiteral("flac"), QStringLiteral("-metadata"),
                                  QStringLiteral("title=Parallel %1").arg(i), QStringLiteral("-metadata"),
                                  QStringLiteral("artist=Many Cores")},
                                 &error),
                 qPrintable(error));
        files << path;
    }
    const QString copy = media + QStringLiteral("/copy of 03.flac");
    QVERIFY(QFile::copy(files[2], copy));
    files << copy;

    auto addWith = [&](int threads, qint64* ms) {
        freshDir(QStringLiteral("parallel"));
        QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));
        Session s(dir);
        QVERIFY(s.snapshot);
        ChangeSet set;
        set.addFiles = files;
        set.addOptions.processingThreads = threads;
        set.addOptions.conversionCacheBytes = 0;  // convert every time
        QElapsedTimer timer;
        timer.start();
        const ChangeResult r = s.apply(set);
        *ms = timer.elapsed();
        QVERIFY2(r.ok, qPrintable(r.message));
        // The copy of song 3 is a duplicate within the same batch.
        QVERIFY2(r.warnings.size() == 1, qPrintable(r.warnings.join(QStringLiteral(" | "))));
        QVERIFY(r.warnings.first().contains(QStringLiteral("already on the iPod")));
        QCOMPARE(s.snapshot->tracks.size(), 12);
        // Songs are added in the order given, whatever order conversions finish in.
        const Playlist& master = s.snapshot->playlists.first();
        QCOMPARE(master.trackIndexes.size(), 12);
        for (int i = 0; i < 12; ++i) {
            const Track& t = s.snapshot->tracks[master.trackIndexes[i]];
            QCOMPARE(t.title, QStringLiteral("Parallel %1").arg(i + 1));
            QCOMPARE(t.fileType, QStringLiteral("Apple Lossless audio file"));
            QVERIFY(QFileInfo::exists(t.filePath(dir)));
        }
    };
    qint64 one = 0;
    qint64 four = 0;
    addWith(1, &one);
    if (QTest::currentTestFailed()) return;
    addWith(4, &four);
    if (QTest::currentTestFailed()) return;
    qInfo("12 songs: %lld ms one at a time, %lld ms four at a time", one, four);
    if (QThread::idealThreadCount() >= 4) QVERIFY2(four < one, "converting in parallel should be faster");
}

void CoreTest::resolvesProcessingThreads() {
    const int automatic = CpuInfo::effectiveProcessingThreads(0);
    QVERIFY(automatic >= 1);
    QCOMPARE(automatic, CpuInfo::detect().cores);
    QCOMPARE(CpuInfo::effectiveProcessingThreads(-1), automatic);
    QCOMPARE(CpuInfo::effectiveProcessingThreads(1), 1);
    QCOMPARE(CpuInfo::effectiveProcessingThreads(3), 3);
}

void CoreTest::conversionsAreCached() {
    if (!requireFfmpeg()) QSKIP("ffmpeg not available");
    // A separate data folder, so the cache starts empty.
    const QByteArray dataDir = m_tmp.filePath(QStringLiteral("cache-data")).toUtf8();
    const QByteArray previous = qgetenv("MAMPOD_DATA_DIR");
    qputenv("MAMPOD_DATA_DIR", dataDir);
    auto restore = qScopeGuard([&] { qputenv("MAMPOD_DATA_DIR", previous); });

    const QString source = m_tmp.filePath(QStringLiteral("cache-src/Song.flac"));
    QString error;
    QVERIFY2(test::makeAudio(source,
                             {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                              QStringLiteral("sine=frequency=440:duration=2"), QStringLiteral("-c:a"),
                              QStringLiteral("flac"), QStringLiteral("-metadata"), QStringLiteral("title=Cached")},
                             &error),
             qPrintable(error));
    QTemporaryDir work;
    AddOptions options;
    options.conversionCacheBytes = 1024LL * 1024 * 1024;

    bool temporary = true;
    bool fromCache = true;
    const auto convert = [&](const AddOptions& settings) {
        const auto conversion = Transcoder::conversionFor(source, {}, 44100, settings);
        return ConversionCache::convert(source, conversion, 44100, settings.conversionCacheBytes,
                                        work.path(), &temporary, &fromCache, &error);
    };
    const std::atomic<bool> cancelled{true};
    const auto target = Transcoder::conversionFor(source, {}, 44100, options);
    QVERIFY(ConversionCache::convert(source, target, 44100, options.conversionCacheBytes,
                                     work.path(), &temporary, &fromCache, &error, &cancelled).isEmpty());
    QVERIFY(error.isEmpty());
    const QString first = convert(options);
    QVERIFY2(!first.isEmpty(), qPrintable(error));
    QVERIFY(!temporary);
    QVERIFY(!fromCache);
    QVERIFY(first.startsWith(ConversionCache::directory()));

    // The same file again: reused.
    const QString second = convert(options);
    QCOMPARE(second, first);
    QVERIFY(fromCache);

    // Other settings, or a changed source file: converted anew.
    AddOptions aac = options;
    aac.losslessAacBitrateKbps = 192;
    const QString third = convert(aac);
    QVERIFY2(!third.isEmpty(), qPrintable(error));
    QVERIFY(!fromCache);
    QVERIFY(third != first);
    QCOMPARE(TagReader::mp4AudioType(first), QStringLiteral("Apple Lossless audio file"));
    QCOMPARE(TagReader::mp4AudioType(third), QStringLiteral("AAC audio file"));
    QCOMPARE(convert(aac), third);
    QVERIFY(fromCache);
    aac.losslessAacBitrateKbps = 320;
    const QString fourth = convert(aac);
    QVERIFY2(!fourth.isEmpty(), qPrintable(error));
    QVERIFY(fourth != third);
    QVERIFY(!fromCache);
    {
        QFile f(source);
        QVERIFY(f.open(QIODevice::ReadWrite));
        QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(60), QFileDevice::FileModificationTime));
    }
    convert(options);
    QVERIFY(!fromCache);
    const qint64 used = ConversionCache::sizeBytes();
    QVERIFY(used > 0);

    // Trimming removes the least recently used files first.
    ConversionCache::trim(used - 1);
    QVERIFY(ConversionCache::sizeBytes() < used);

    // Turned off: the converted file is temporary and goes to the work folder.
    AddOptions off = options;
    off.conversionCacheBytes = 0;
    const QString uncached = convert(off);
    QVERIFY(temporary);
    QVERIFY(uncached.startsWith(work.path()));

    // Adding to an iPod keeps the cached file (it is not deleted after copying).
    ConversionCache::clear();
    QCOMPARE(ConversionCache::sizeBytes(), 0);
    const QString dir = freshDir(QStringLiteral("cache-ipod"));
    QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));
    Session s(dir);
    ChangeSet add;
    add.addFiles << source;
    add.addOptions = options;
    add.addOptions.skipDuplicates = false;
    QVERIFY2(s.apply(add).ok, qPrintable(s.result.message));
    QVERIFY(ConversionCache::sizeBytes() > 0);
    QVERIFY2(s.apply(add).ok, qPrintable(s.result.message));  // added again, from the cache
    QCOMPARE(s.snapshot->tracks.size(), 2);
    QCOMPARE(QDir(ConversionCache::directory()).entryList(QDir::Files).size(), 1);
}

void CoreTest::shuffleWritesItunesSd() {
    const QString dir = freshDir(QStringLiteral("shuffle"));
    QString error;
    QVERIFY2(test::createShuffleIpod(dir, 3, &error), qPrintable(error));
    QVERIFY(readShuffleSd(dir).tracks == 3);
    {
        // One song in Apple Lossless.
        TestDatabase db(itdb_parse(dir.toUtf8().constData(), nullptr), itdb_free);
        QVERIFY(db);
        auto* first = static_cast<Itdb_Track*>(db->tracks->data);
        g_free(first->filetype);
        first->filetype = g_strdup("Apple Lossless audio file");
        QVERIFY(itdb_write(db.get(), nullptr));
    }
    // As iTunes leaves it: its own format version, a volume limit and
    // VoiceOver off. Plays recorded on the shuffle are in iTunesStats.
    const QString sdPath = QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesSD"));
    {
        QFile sd(sdPath);
        QVERIFY(sd.open(QIODevice::ReadWrite));
        QVERIFY(sd.seek(4));
        sd.write(QByteArray::fromHex("01000102"));
        QVERIFY(sd.seek(28));
        sd.write(QByteArray::fromHex("2000"));
    }
    const QString stats = QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesStats"));
    QVERIFY(writeFile(stats, itunesStatsFile({2, 0, 1})));

    Session s(dir);
    QVERIFY2(s.snapshot, qPrintable(s.error));
    const DeviceInfo& info = s.snapshot->device;
    QVERIFY2(info.canWrite, qPrintable(info.writeBlocker));
    QCOMPARE(info.shuffleGeneration, 4);
    QVERIFY(!info.voiceOver);
    QVERIFY(info.supportsAlac);
    QVERIFY(!info.supportsAiff);
    QCOMPARE(s.snapshot->tracks[0].recentPlayCount, 2);
    QCOMPARE(s.snapshot->tracks[2].recentPlayCount, 1);

    PlaylistChange create;
    create.kind = PlaylistChange::Kind::Create;
    create.name = QStringLiteral("Run");
    create.trackIds = {s.snapshot->tracks[2].id, s.snapshot->tracks[0].id};
    ChangeSet set;
    set.playlists << create;
    const ChangeResult r = s.apply(set);
    QVERIFY2(r.ok, qPrintable(r.message));

    const ShuffleSd sd = readShuffleSd(dir);
    QCOMPARE(sd.version, 0x02010001u);
    QCOMPARE(sd.volumeLimit, quint8(0x20));
    QCOMPARE(sd.voiceOver, quint8(0));
    QCOMPARE(sd.tracks, 3u);
    QCOMPARE(sd.fileTypes, (QList<quint32>{2, 1, 1}));  // AAC/ALAC, MP3, MP3
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(sd.ids[i], s.snapshot->tracks[i].id);
        QVERIFY2(sd.paths[i].startsWith(QStringLiteral("/iPod_Control/Music/F")), qPrintable(sd.paths[i]));
    }
    QCOMPARE(sd.playlistTypes, (QList<quint32>{1, 2}));
    QCOMPARE(sd.playlists[0], (QList<quint32>{0, 1, 2}));
    QCOMPARE(sd.playlists[1], (QList<quint32>{2, 0}));

    // The plays were merged once.
    QVERIFY(!QFileInfo::exists(stats));
    Session reopened(dir);
    QCOMPARE(reopened.snapshot->tracks[0].playCount, 2);
    QCOMPARE(reopened.snapshot->tracks[0].recentPlayCount, 0);
    QCOMPARE(reopened.snapshot->tracks[2].playCount, 1);
}

void CoreTest::shuffleSpeakableFiles() {
    const QString dir = freshDir(QStringLiteral("speakable"));
    QStringList said;
    const auto synthesize = [&said](const QString& text, const QString& path, QString*) {
        said << text;
        return writeFile(path, text.toUtf8());
    };
    const auto file = [&dir](const QString& relative) {
        return QDir(dir).filePath(QStringLiteral("iPod_Control/Speakable/") + relative);
    };
    QCOMPARE(ShuffleDatabase::speakableFileName(0x0123456789abcdefull), QStringLiteral("0123456789ABCDEF.wav"));
    QCOMPARE(ShuffleDatabase::trackAnnouncement(QStringLiteral("Song"), QStringLiteral("Band"), QStringLiteral("?")),
             QStringLiteral("Song by Band"));
    QCOMPARE(ShuffleDatabase::trackAnnouncement({}, {}, QStringLiteral("Unknown song")), QStringLiteral("Unknown song"));

    QList<ShuffleDatabase::Spoken> tracks{{0x0123456789abcdefull, QStringLiteral("One by Band")},
                                          {2, QStringLiteral("Two")}};
    QList<ShuffleDatabase::Spoken> playlists{{7, QStringLiteral("Road Trip")}};
    auto r = ShuffleDatabase::updateSpeakable(dir, tracks, playlists, synthesize);
    QVERIFY(r.errors.isEmpty());
    QCOMPARE(r.created, 3);
    QVERIFY(QFileInfo::exists(file(QStringLiteral("Tracks/0123456789ABCDEF.wav"))));
    QVERIFY(QFileInfo::exists(file(QStringLiteral("Playlists/0000000000000007.wav"))));

    // Nothing to redo.
    said.clear();
    r = ShuffleDatabase::updateSpeakable(dir, tracks, playlists, synthesize);
    QCOMPARE(r.created, 0);
    QCOMPARE(r.removed, 0);

    // A renamed song is spoken again. A file iTunes made is kept, one of a
    // song that's gone is removed, and other files are left alone.
    tracks[1].text = QStringLiteral("Two by Band");
    tracks.append({0xaa, QStringLiteral("From iTunes")});
    QVERIFY(writeFile(file(QStringLiteral("Tracks/00000000000000aa.wav")), "itunes"));
    QVERIFY(writeFile(file(QStringLiteral("Tracks/FFFFFFFFFFFFFFFF.wav")), "gone"));
    QVERIFY(writeFile(file(QStringLiteral("Tracks/notes.wav")), "other"));
    playlists.clear();
    said.clear();
    r = ShuffleDatabase::updateSpeakable(dir, tracks, playlists, synthesize);
    QCOMPARE(said, QStringList{QStringLiteral("Two by Band")});
    QCOMPARE(r.removed, 2);  // the old song and the playlist
    QFile two(file(QStringLiteral("Tracks/0000000000000002.wav")));
    QVERIFY(two.open(QIODevice::ReadOnly));
    QCOMPARE(two.readAll(), QByteArray("Two by Band"));
    QFile itunes(file(QStringLiteral("Tracks/00000000000000aa.wav")));
    QVERIFY(itunes.open(QIODevice::ReadOnly));
    QCOMPARE(itunes.readAll(), QByteArray("itunes"));
    QVERIFY(!QFileInfo::exists(file(QStringLiteral("Tracks/FFFFFFFFFFFFFFFF.wav"))));
    QVERIFY(QFileInfo::exists(file(QStringLiteral("Tracks/notes.wav"))));
    QVERIFY(!QFileInfo::exists(file(QStringLiteral("Playlists/0000000000000007.wav"))));
}

void CoreTest::shuffleVoiceOver() {
    const QString dir = freshDir(QStringLiteral("voiceover"));
    QString error;
    QVERIFY2(test::createShuffleIpod(dir, 2, &error), qPrintable(error));
    {
        QFile sd(QDir(dir).filePath(QStringLiteral("iPod_Control/iTunes/iTunesSD")));
        QVERIFY(sd.open(QIODevice::ReadWrite));
        QVERIFY(sd.seek(29));
        sd.write(QByteArray(1, '\0'));
    }
    Session s(dir);
    QVERIFY2(s.snapshot, qPrintable(s.error));
    QVERIFY(!s.snapshot->device.voiceOver);
    const QDir tracks(QDir(dir).filePath(QStringLiteral("iPod_Control/Speakable/Tracks")));

    ChangeSet on;
    on.voiceOver = true;
    ChangeResult r = s.apply(on);
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(s.snapshot->device.voiceOver);
    QCOMPARE(readShuffleSd(dir).voiceOver, quint8(1));

    if (!SpeechSynthesizer().isAvailable()) {
        QVERIFY(!r.warnings.isEmpty());
        QSKIP("This computer has no text-to-speech voice");
    }
    QVERIFY2(r.warnings.isEmpty(), qPrintable(r.warnings.join(u'\n')));
    const QString first = tracks.filePath(ShuffleDatabase::speakableFileName(s.snapshot->tracks[0].id));
    QStringList wavs = tracks.entryList({QStringLiteral("*.wav")}, QDir::Files);
    QCOMPARE(wavs.size(), 2);
    {
        QFile wav(first);
        QVERIFY(wav.open(QIODevice::ReadOnly));
        const QByteArray header = wav.read(44);
        QVERIFY(header.startsWith("RIFF") && header.mid(8, 4) == "WAVE");
        QCOMPARE(qFromLittleEndian<quint16>(header.constData() + 22), quint16(1));       // mono
        QCOMPARE(qFromLittleEndian<quint32>(header.constData() + 24), quint32(22050));  // Hz
        QVERIFY(wav.size() > 2000);
    }

    // Renaming a song records it again; deleting one removes its name.
    const QDateTime recorded = QFileInfo(first).lastModified();
    QThread::msleep(1100);
    TrackEdit edit;
    edit.trackIds << s.snapshot->tracks[0].id;
    edit.fields.insert(TrackField::Title, QStringLiteral("Renamed"));
    ChangeSet rename;
    rename.edits << edit;
    QVERIFY(s.apply(rename).ok);
    QVERIFY(QFileInfo(first).lastModified() > recorded);

    ChangeSet remove;
    remove.deleteTracks << s.snapshot->tracks[1].id;
    QVERIFY(s.apply(remove).ok);
    wavs = tracks.entryList({QStringLiteral("*.wav")}, QDir::Files);
    QCOMPARE(wavs, QStringList{QFileInfo(first).fileName()});

    ChangeSet off;
    off.voiceOver = false;
    QVERIFY(s.apply(off).ok);
    QVERIFY(!s.snapshot->device.voiceOver);
    QCOMPARE(readShuffleSd(dir).voiceOver, quint8(0));
}

#include "tst_core.moc"
