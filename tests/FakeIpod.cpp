#include "FakeIpod.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QStandardPaths>

#include <itdb.h>

namespace mampod::test {
namespace {

QString message(GError* error, const char* fallback) {
    QString text = error ? QString::fromUtf8(error->message) : QString::fromUtf8(fallback);
    if (error) g_error_free(error);
    return text;
}

Itdb_Track* newTrack(int i) {
    Itdb_Track* t = itdb_track_new();
    const int album = i / 10;
    t->title = g_strdup_printf("Song %d", i + 1);
    t->artist = g_strdup_printf("Artist %d", album % 4);
    t->album = g_strdup_printf("Album %d", album + 1);
    t->genre = g_strdup("Test");
    t->filetype = g_strdup("MPEG audio file");
    t->ipod_path = g_strdup_printf(":iPod_Control:Music:F%02d:TEST%04d.mp3", i % 20, i);
    t->track_nr = i % 10 + 1;
    t->tracklen = 120000 + i * 1000;
    t->size = 3000000;
    t->bitrate = 192;
    t->samplerate = 44100;
    t->mediatype = ITDB_MEDIATYPE_AUDIO;
    t->time_added = 1700000000 + i;
    return t;
}

bool createIpod(const QString& dir, const char* model, int count, QString* error) {
    QDir().mkpath(dir);
    GError* gerror = nullptr;
    const QByteArray mp = QDir::toNativeSeparators(dir).toUtf8();
    if (!itdb_init_ipod(mp.constData(), model, "Test iPod", &gerror)) {
        if (error) *error = message(gerror, "itdb_init_ipod failed");
        return false;
    }
    Itdb_iTunesDB* db = itdb_parse(mp.constData(), &gerror);
    if (!db) {
        if (error) *error = message(gerror, "itdb_parse failed");
        return false;
    }
    Itdb_Playlist* mpl = itdb_playlist_mpl(db);
    for (int i = 0; i < count; ++i) {
        Itdb_Track* t = newTrack(i);
        itdb_track_add(db, t, -1);
        itdb_playlist_add_track(mpl, t, -1);
    }
    const bool ok = itdb_write(db, &gerror);
    if (!ok && error) *error = message(gerror, "itdb_write failed");
    itdb_free(db);
    return ok;
}

}  // namespace

bool createVideoIpod(const QString& dir, int count, QString* error) {
    return createIpod(dir, "MA444", count, error);
}

bool createShuffleIpod(const QString& dir, int count, QString* error) {
    return createIpod(dir, "MC584", count, error);
}

QByteArray classicSysInfoXml() {
    auto format = [](int id, int size) {
        return QStringLiteral(
                   "<key>%1</key><dict>"
                   "<key>FormatId</key><integer>%1</integer>"
                   "<key>RenderWidth</key><integer>%2</integer>"
                   "<key>RenderHeight</key><integer>%2</integer>"
                   "<key>PixelFormat</key><string>4C353635</string>"
                   "<key>Interlaced</key><false/>"
                   "<key>Crop</key><true/>"
                   "<key>AlignRowBytes</key><true/>"
                   "<key>BackColor</key><string>00000000</string>"
                   "<key>AssociatedFormat</key><integer>0</integer>"
                   "</dict>")
            .arg(id)
            .arg(size);
    };
    const QString xml =
        QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE plist PUBLIC \"-//Apple Computer//DTD PLIST 1.0//EN\" "
            "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
            "<plist version=\"1.0\"><dict>"
            "<key>SerialNumber</key><string>TEST0000YMV</string>"
            "<key>FireWireGUID</key><string>000A270012345678</string>"
            "<key>VisibleBuildID</key><string>1.1.2</string>"
            "<key>FamilyID</key><integer>11</integer>"
            "<key>DBVersion</key><integer>3</integer>"
            "<key>AlbumArt</key><array>%1%2</array>"
            "</dict></plist>\n")
            .arg(format(1055, 128), format(1060, 320));
    return xml.toUtf8();
}

bool createClassicIpodWithArtwork(const QString& dir, int count, QString* error) {
    QDir().mkpath(dir);
    const QByteArray mp = QDir::toNativeSeparators(dir).toUtf8();
    GError* gerror = nullptr;
    // Lay out the folders (no model: no checksum needed for this first write).
    if (!itdb_init_ipod(mp.constData(), nullptr, "Classic Test", &gerror)) {
        if (error) *error = message(gerror, "itdb_init_ipod failed");
        return false;
    }
    // Like many real iPods: empty SysInfo, no SysInfoExtended.
    QFile sysinfo(QDir(dir).filePath(QStringLiteral("iPod_Control/Device/SysInfo")));
    if (sysinfo.open(QIODevice::WriteOnly | QIODevice::Truncate)) sysinfo.close();
    QFile::remove(QDir(dir).filePath(QStringLiteral("iPod_Control/Device/SysInfoExtended")));

    const QByteArray xml = classicSysInfoXml();
    Itdb_iTunesDB* db = itdb_parse_with_sysinfo_extended(mp.constData(), xml.constData(), &gerror);
    if (!db) {
        if (error) *error = message(gerror, "itdb_parse failed");
        return false;
    }
    Itdb_Playlist* mpl = itdb_playlist_mpl(db);
    const QColor colors[] = {QColor(0x30, 0x64, 0xc8), QColor(0xc8, 0x30, 0x20), QColor(0x30, 0xa0, 0x40)};
    for (int i = 0; i < count; ++i) {
        Itdb_Track* t = newTrack(i);
        itdb_track_add(db, t, -1);
        itdb_playlist_add_track(mpl, t, -1);
        const QByteArray png = pngData(colors[i % 3]);
        itdb_track_set_thumbnails_from_data(t, reinterpret_cast<const guchar*>(png.constData()),
                                            static_cast<gsize>(png.size()));
    }
    const bool ok = itdb_write(db, &gerror);
    if (!ok && error) *error = message(gerror, "itdb_write failed");
    itdb_free(db);
    return ok;
}

QByteArray pngData(const QColor& color, int size) {
    QImage image(size, size, QImage::Format_RGB32);
    image.fill(color);
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return data;
}

QString ffmpeg() {
    // Fixture generation uses encoders and sources outside the packaged build.
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

bool makeAudio(const QString& path, const QStringList& args, QString* error) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QStringList all{QStringLiteral("-nostdin"), QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-y")};
    all << args << path;
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(ffmpeg(), all);
    if (!process.waitForFinished(60000) || process.exitCode() != 0) {
        if (error) *error = QString::fromLocal8Bit(process.readAll());
        return false;
    }
    return true;
}

}  // namespace mampod::test
