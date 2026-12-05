#include "app/CoverCache.h"
#include "device/DeviceSession.h"
#include "media/TagWriter.h"
#include "FakeIpod.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QWidget>

#include <algorithm>
#include <cmath>

using namespace mampod;

namespace {

bool closeColor(const QPixmap& pixmap, const QColor& expected) {
    if (pixmap.isNull()) return false;
    const QImage image = pixmap.toImage();
    const QColor color = image.pixelColor(image.width() / 2, image.height() / 2);
    return std::abs(color.red() - expected.red()) < 8 &&
           std::abs(color.green() - expected.green()) < 8 &&
           std::abs(color.blue() - expected.blue()) < 8;
}

bool saveCover(const QString& path, const QColor& color) {
    QImage image(180, 90, QImage::Format_RGB32);
    image.fill(color);
    return image.save(path);
}

double linear(int value) {
    const double c = value / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

}  // namespace

class CoverCacheTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void embedded_data();
    void embedded();
    void folderDiskAndInvalidation();
    void missingAndDestroyed();
    void deviceBatch();
    void staleDeviceReply();

private:
    QTemporaryDir m_data;
};

void CoverCacheTest::initTestCase() {
    QVERIFY(m_data.isValid());
    qputenv("MAMPOD_DATA_DIR", m_data.path().toUtf8());
}

void CoverCacheTest::embedded_data() {
    QTest::addColumn<QString>("extension");
    QTest::addColumn<QString>("codec");
    QTest::addColumn<QString>("imageExtension");
    for (const QString& picture : {QStringLiteral("png"), QStringLiteral("jpg")}) {
        const auto row = [&](const QString& extension, const QString& codec) {
            const QByteArray name = (extension + u'-' + picture).toLatin1();
            QTest::newRow(name.constData()) << extension << codec << picture;
        };
        row("mp3", "libmp3lame");
        row("m4a", "aac");
        row("flac", "flac");
    }
}

void CoverCacheTest::embedded() {
    if (test::ffmpeg().isEmpty()) {
        QVERIFY2(!qEnvironmentVariableIsSet("MAMPOD_REQUIRE_FFMPEG"), "ffmpeg is required but missing");
        QSKIP("ffmpeg not available");
    }
    QFETCH(QString, extension);
    QFETCH(QString, codec);
    QFETCH(QString, imageExtension);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString song = tmp.filePath("song." + extension);
    const QString artwork = tmp.filePath("art." + imageExtension);
    const QColor pale(244, 232, 179);
    QVERIFY(saveCover(artwork, pale));
    QVERIFY(saveCover(tmp.filePath("cover.jpg"), Qt::red));
    QString error;
    QVERIFY2(test::makeAudio(song, {"-f", "lavfi", "-i", "sine=frequency=440:duration=1", "-c:a", codec}, &error),
             qPrintable(error));
    QVERIFY2(TagWriter::write(song, {}, artwork, false, &error), qPrintable(error));
    const CoverRequest request{true, 9, song, QFileInfo(song).lastModified().toMSecsSinceEpoch()};

    QWidget widget;
    CoverCache cache(&widget);
    QSignalSpy ready(&cache, &CoverCache::coverReady);
    QVERIFY(cache.cover(request, 64).isNull());
    QVERIFY(cache.cover(request, 64).isNull());
    QTRY_COMPARE(ready.size(), 1);
    QCOMPARE(ready.at(0), (QVariantList{true, QVariant::fromValue(request.trackId)}));
    const QPixmap pixmap = cache.cover(request, 64);
    QVERIFY(closeColor(pixmap, pale));
    const qreal dpr = widget.devicePixelRatioF();
    QVERIFY(dpr > 1);
    QCOMPARE(pixmap.devicePixelRatio(), dpr);
    QCOMPARE(pixmap.size(), QSize(qRound(64 * dpr), qRound(32 * dpr)));
    QVERIFY(!cache.isMissing(request));
    bool light = false;
    const QColor tint = cache.tint(request, &light);
    QVERIFY(light);
    const double luminance = 0.2126 * linear(tint.red()) + 0.7152 * linear(tint.green()) + 0.0722 * linear(tint.blue());
    QVERIFY(1.05 / (0.05 + luminance) >= 4.5);
}

void CoverCacheTest::folderDiskAndInvalidation() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString song = tmp.filePath("song.mp3");
    const QString artwork = tmp.filePath("folder.jpg");
    QFile source(song);
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.close();
    QVERIFY(saveCover(artwork, Qt::red));
    const CoverRequest request{true, 1, song, QFileInfo(song).lastModified().toMSecsSinceEpoch()};
    {
        CoverCache cache;
        QSignalSpy ready(&cache, &CoverCache::coverReady);
        QVERIFY(cache.cover(request, 48).isNull());
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(closeColor(cache.cover(request, 48), Qt::red));
    }

    QVERIFY(source.remove());
    QVERIFY(QFile::remove(artwork));
    CoverCache cache;
    QSignalSpy ready(&cache, &CoverCache::coverReady);
    QVERIFY(cache.cover(request, 48).isNull());
    QTRY_COMPARE(ready.size(), 1);
    QVERIFY(closeColor(cache.cover(request, 48), Qt::red));

    QVERIFY(saveCover(artwork, Qt::blue));
    cache.invalidate(true, {request.trackId});
    QVERIFY(cache.cover(request, 48).isNull());
    QTRY_COMPARE(ready.size(), 2);
    QVERIFY(closeColor(cache.cover(request, 48), Qt::blue));

    QVERIFY(saveCover(artwork, Qt::green));
    auto modified = request;
    ++modified.modifiedMs;
    QVERIFY(cache.cover(modified, 48).isNull());
    QTRY_COMPARE(ready.size(), 3);
    QVERIFY(closeColor(cache.cover(modified, 48), Qt::green));
}

void CoverCacheTest::missingAndDestroyed() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const CoverRequest request{true, 1, tmp.filePath("song.mp3"), 1234};
    {
        CoverCache cache;
        QSignalSpy ready(&cache, &CoverCache::coverReady);
        QVERIFY(cache.cover(request, 48).isNull());
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(cache.isMissing(request));
        QVERIFY(saveCover(tmp.filePath("front.png"), Qt::green));
        QVERIFY(cache.cover(request, 72).isNull());
        QVERIFY(cache.isMissing(request));
        QCOMPARE(ready.size(), 1);
        cache.invalidate(true, {request.trackId});
        QVERIFY(!cache.isMissing(request));
        QVERIFY(cache.cover(request, 48).isNull());
        QTRY_COMPARE(ready.size(), 2);
        QVERIFY(closeColor(cache.cover(request, 48), Qt::green));
    }

    auto cache = std::make_unique<CoverCache>();
    for (int index = 1; index <= 16; ++index) QVERIFY(cache->cover(request, index * 20).isNull());
    cache.reset();

    CoverCache replacement;
    QSignalSpy ready(&replacement, &CoverCache::coverReady);
    QVERIFY(replacement.cover(request, 67).isNull());
    QTRY_COMPARE(ready.size(), 1);
    QVERIFY(closeColor(replacement.cover(request, 67), Qt::green));
}

void CoverCacheTest::deviceBatch() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString mount = tmp.filePath("ipod");
    QString error;
    QVERIFY2(test::createClassicIpodWithArtwork(mount, 2, &error), qPrintable(error));
    QFile sysInfo(tmp.filePath("sysinfo.xml"));
    QVERIFY(sysInfo.open(QIODevice::WriteOnly));
    QVERIFY(sysInfo.write(test::classicSysInfoXml()) > 0);
    sysInfo.close();
    const QByteArray previous = qgetenv("MAMPOD_SYSINFO_XML");
    const auto restoreEnvironment = qScopeGuard([&] {
        if (previous.isNull()) qunsetenv("MAMPOD_SYSINFO_XML");
        else qputenv("MAMPOD_SYSINFO_XML", previous);
    });
    qputenv("MAMPOD_SYSINFO_XML", sysInfo.fileName().toUtf8());

    QThread deviceThread;
    auto* session = new DeviceSession;
    session->moveToThread(&deviceThread);
    connect(&deviceThread, &QThread::finished, session, &QObject::deleteLater);
    SnapshotPtr snapshot;
    connect(session, &DeviceSession::opened, this, [&](const SnapshotPtr& value) { snapshot = value; });
    deviceThread.start();
    const auto stopDevice = qScopeGuard([&] {
        deviceThread.quit();
        deviceThread.wait();
    });
    QVERIFY(QMetaObject::invokeMethod(session, &DeviceSession::open, Qt::QueuedConnection, mount));
    QTRY_VERIFY(snapshot);
    QCOMPARE(snapshot->tracks.size(), 2);
    const CoverRequest first{false, snapshot->tracks.at(0).id, {}, 0};
    const CoverRequest second{false, snapshot->tracks.at(1).id, {}, 0};
    const CoverRequest missing{false, std::max(first.trackId, second.trackId) + 1, {}, 0};
    CoverCache cache;
    connect(session, &DeviceSession::coversReady, &cache, &CoverCache::deviceCoversLoaded, Qt::QueuedConnection);
    int batches = 0;
    QList<quint64> requested;
    cache.setDeviceLoader([&](const QList<quint64>& ids, int pixels) {
        ++batches;
        requested = ids;
        QMetaObject::invokeMethod(session, &DeviceSession::requestCovers, Qt::QueuedConnection, ids, pixels);
    });

    QSignalSpy ready(&cache, &CoverCache::coverReady);
    for (const auto& request : {first, second, first, missing}) QVERIFY(cache.cover(request, 50).isNull());
    QTRY_COMPARE(ready.size(), 3);
    QCOMPARE(batches, 1);
    QCOMPARE(requested.size(), 3);
    QVERIFY(requested.contains(first.trackId));
    QVERIFY(requested.contains(second.trackId));
    QVERIFY(requested.contains(missing.trackId));
    QVERIFY(!cache.cover(first, 50).isNull());
    QVERIFY(!cache.cover(second, 50).isNull());
    QVERIFY(cache.isMissing(missing));
    cache.clearDevice();
    QVERIFY(!cache.isMissing(missing));
    QVERIFY(cache.cover(first, 50).isNull());
    QTRY_COMPARE(ready.size(), 4);
    QCOMPARE(batches, 2);
}

void CoverCacheTest::staleDeviceReply() {
    CoverCache cache;
    int batches = 0;
    int pixels = 0;
    const CoverRequest request{false, 5, {}, 0};
    cache.setDeviceLoader([&](const QList<quint64>&, int size) {
        ++batches;
        pixels = size;
    });
    QSignalSpy ready(&cache, &CoverCache::coverReady);
    QVERIFY(cache.cover(request, 40).isNull());
    QTRY_COMPARE(batches, 1);

    cache.clearDevice();
    QVERIFY(cache.cover(request, 40).isNull());
    QImage oldCover(pixels, pixels, QImage::Format_RGB32);
    oldCover.fill(Qt::red);
    cache.deviceCoversLoaded({{request.trackId, oldCover}}, pixels);
    QCOMPARE(ready.size(), 0);
    QTRY_COMPARE(batches, 2);

    QImage newCover(pixels, pixels, QImage::Format_RGB32);
    newCover.fill(Qt::blue);
    cache.deviceCoversLoaded({{request.trackId, newCover}}, pixels);
    QCOMPARE(ready.size(), 1);
    QVERIFY(closeColor(cache.cover(request, 40), Qt::blue));
}

QTEST_MAIN(CoverCacheTest)
#include "tst_covercache.moc"
