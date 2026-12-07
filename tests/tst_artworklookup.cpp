#include "app/ArtworkDialog.h"
#include "library/ArtworkLookup.h"

#include <QBuffer>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

#include <functional>

using namespace mampod;

namespace {

constexpr auto winningId = "a0000000-0000-0000-0000-000000000000";

struct HttpServer : QTcpServer {
    struct Request {
        QByteArray target;
        QByteArray headers;
        qint64 time;
    };
    QList<Request> requests;
    QElapsedTimer clock;
    std::function<void(const Request&, QTcpSocket*)> respond;

    HttpServer() {
        clock.start();
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this,
                        [this, socket, data = QByteArray()]() mutable {
                    data += socket->readAll();
                    if (!data.contains("\r\n\r\n"))
                        return;
                    const auto requestLine = data.left(data.indexOf("\r\n")).split(' ');
                    if (requestLine.size() < 2)
                        return;
                    requests.append({requestLine.at(1), data, clock.elapsed()});
                    respond(requests.constLast(), socket);
                });
            }
        });
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

    static void send(QTcpSocket* socket, const QByteArray& status, const QByteArray& body = {},
                     const QByteArray& headers = {}) {
        socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                      + QByteArray::number(body.size()) + "\r\n" + headers + "\r\n" + body);
        socket->disconnectFromHost();
    }
};

QImage solid(int side, const QColor& color) {
    QImage image(side, side, QImage::Format_RGB32);
    image.fill(color);
    return image;
}

QByteArray jpeg(int side, const QColor& color) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    solid(side, color).save(&buffer, "JPEG");
    return bytes;
}

} // namespace

class TestArtworkLookup : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void preparesAndSavesImages() {
        QImage transparent(1200, 600, QImage::Format_ARGB32);
        transparent.fill(Qt::transparent);
        const auto image = prepareArtwork(transparent);
        QCOMPARE(image.size(), QSize(1000, 500));
        QCOMPARE(image.format(), QImage::Format_RGB888);
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(prepareArtwork(solid(40, Qt::red)).size(), QSize(40, 40));
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString path = folder.filePath("art.jpg");
        QVERIFY(saveArtworkJpeg(image, path));
        QCOMPARE(QImage(path).size(), image.size());
    }

    void findsFolderAndOnlineArtwork() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QVERIFY(solid(120, Qt::red).save(folder.filePath("COVER.PNG")));
        QVERIFY(solid(120, Qt::red).save(folder.filePath("folder.png")));
        QVERIFY(solid(49, Qt::cyan).save(folder.filePath("front.png")));
        QFile broken(folder.filePath("album.jpg"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("broken");
        broken.close();
        QCOMPARE(folderArtworkFiles(folder.path()),
                 QStringList({folder.filePath("COVER.PNG"), folder.filePath("folder.png")}));

        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray results = R"({"release-groups":[
            {"id":"b0000000-0000-0000-0000-000000000000","title":"Another Album","score":100},
            {"id":"a0000000-0000-0000-0000-000000000000","title":"Album","score":95,
             "primary-type":"Album","first-release-date":"1998-01-01",
             "artist-credit":[{"name":"Artist A","joinphrase":" & "},{"name":"Artist B"}]},
            {"id":"c0000000-0000-0000-0000-000000000000","title":"Unrelated","score":50}
        ]})";
        server.respond = [&](const auto& request, auto* socket) {
            if (request.target.startsWith("/ws/"))
                HttpServer::send(socket, "200 OK", results);
            else if (request.target.endsWith(QByteArray(winningId) + "/front-500"))
                HttpServer::send(socket, "302 Found", {}, "Location: /image\r\n");
            else if (request.target == "/image")
                HttpServer::send(socket, "200 OK", jpeg(400, Qt::blue));
            else
                HttpServer::send(socket, "404 Not Found");
        };

        ArtworkLookup lookup;
        lookup.setServiceUrls(server.url(), server.url());
        QSignalSpy found(&lookup, &ArtworkLookup::albumFound);
        QSignalSpy progress(&lookup, &ArtworkLookup::progress);
        QSignalSpy finished(&lookup, &ArtworkLookup::finished);
        const AlbumQuery album{QStringLiteral("A+\"B%20"), "Album", 1998, 1, {folder.path()}};
        lookup.lookUp({album, {"Artist", "Second", 0, 1, {}}}, true);
        QCOMPARE(found.size(), 2);
        QCOMPARE(progress.size(), 2);
        QCOMPARE(finished.size(), 1);
        const auto candidates = found.at(0).at(1).value<QList<ArtworkCandidate>>();
        QCOMPARE(found.at(0).at(2).toString(), QString());
        // "Second" has no exact title match, and the other titles are by
        // other artists: nothing is offered rather than a wrong cover.
        QVERIFY(found.at(1).at(1).value<QList<ArtworkCandidate>>().isEmpty());
        QCOMPARE(candidates.size(), 2);
        QCOMPARE(candidates.at(0).source, ArtworkCandidate::Source::Folder);
        QCOMPARE(candidates.at(0).description, QString("COVER.PNG"));
        QCOMPARE(candidates.at(1).source, ArtworkCandidate::Source::Online);
        QCOMPARE(candidates.at(1).detailUrl, QString("https://musicbrainz.org/release-group/") + winningId);
        QCOMPARE(candidates.at(1).description, QStringLiteral("Album \u2014 Artist A & Artist B (1998)"));
        QCOMPARE(candidates.at(1).originalSize, QSize(400, 400));
        QVERIFY(candidates.at(1).lowResolution());
        QVERIFY(server.requests.size() >= 5);
        QVERIFY(server.requests.at(1).target.endsWith(QByteArray(winningId) + "/front-1200"));
        QVERIFY(server.requests.at(2).target.endsWith(QByteArray(winningId) + "/front-500"));

        QList<HttpServer::Request> searches;
        for (const auto& request : server.requests) {
            QVERIFY(request.headers.toLower().contains(
                QByteArray("user-agent: mampod/") + MAMPOD_VERSION
                + " ( https://github.com/matmar2134/mampod )"));
            if (request.target.startsWith("/ws/"))
                searches.append(request);
            QVERIFY(!request.target.contains("c0000000"));
        }
        QCOMPARE(searches.size(), 2);
        // Sent at least 1 s apart, but timed on arrival: allow for a late
        // arrival when tests run in parallel.
        QVERIFY(searches.at(1).time - searches.at(0).time >= 750);
        const QUrlQuery query(QUrl::fromEncoded(searches.at(0).target));
        QCOMPARE(query.queryItemValue("query", QUrl::FullyDecoded),
                 QStringLiteral("releasegroup:\"Album\" AND artist:\"A\\+\\\"B%20\""));

        server.requests.clear();
        lookup.lookUp({album}, true);
        for (const auto& request : server.requests)
            QVERIFY(!request.target.startsWith("/ws/"));
        QCOMPARE(found.size(), 3);
    }

    void cancelsBetweenRequests() {
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        ArtworkLookup lookup;
        lookup.setServiceUrls(server.url(), server.url());
        server.respond = [&](const auto&, auto* socket) {
            lookup.cancel();
            HttpServer::send(socket, "200 OK", R"({"release-groups":[
                {"id":"a0000000-0000-0000-0000-000000000000","title":"Album","score":100}
            ]})");
        };
        QSignalSpy found(&lookup, &ArtworkLookup::albumFound);
        QSignalSpy finished(&lookup, &ArtworkLookup::finished);
        lookup.lookUp({{"", "Album"}, {"", "Second"}}, true);
        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(found.size(), 1);
        QVERIFY(found.first().at(1).value<QList<ArtworkCandidate>>().isEmpty());
        QCOMPARE(finished.size(), 1);
    }

    void searchesSinglesOnly() {
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.respond = [&](const auto& request, auto* socket) {
            if (request.target.startsWith("/ws/") && request.target.contains("Blue")) {
                HttpServer::send(socket, "200 OK", R"({"release-groups":[
                    {"id":"b0000000-0000-0000-0000-000000000000","title":"Blue","score":100,
                     "primary-type":"EP","artist-credit":[{"name":"Band","joinphrase":" & "},{"name":"Other Band"}]},
                    {"id":"c0000000-0000-0000-0000-000000000000","title":"Blue","score":100,
                     "primary-type":"Album","artist-credit":[{"name":"Band"}]},
                    {"id":"a0000000-0000-0000-0000-000000000000","title":"Blue","score":60,
                     "primary-type":"Single","artist-credit":[{"name":"Band"}]}
                ]})");
            } else if (request.target.startsWith("/ws/")) {
                HttpServer::send(socket, "200 OK", R"({"release-groups":[]})");
            } else if (request.target.contains(winningId)) {
                HttpServer::send(socket, "200 OK", jpeg(600, Qt::blue));
            } else {
                HttpServer::send(socket, "200 OK", jpeg(600, Qt::red));
            }
        };

        auto source = std::make_shared<IpodSnapshot>();
        source->device.isLibrary = true;
        const auto song = [](quint64 id, const QString& title, const QString& album) {
            Track t;
            t.id = id;
            t.title = title;
            t.album = album;
            t.artist = QStringLiteral("Band");
            return t;
        };
        source->tracks = {song(1, QStringLiteral("Blue"), {}), song(2, QStringLiteral("Gold"), QStringLiteral(" gold ")),
                          song(3, QStringLiteral("Album Track"), QStringLiteral("Album Name"))};
        ArtworkDialog dialog(source, {});
        dialog.setServiceUrls(server.url(), server.url());
        dialog.setOnline(true);
        auto* type = dialog.findChild<QComboBox*>(QStringLiteral("artworkType"));
        QVERIFY(type);
        QCOMPARE(type->currentText(), QStringLiteral("All"));
        QCOMPARE(dialog.visibleAlbums(), 3);
        type->setCurrentText(QStringLiteral("Singles"));
        QCOMPARE(dialog.visibleAlbums(), 2);
        QTRY_VERIFY(!dialog.searching());
        QVERIFY(server.requests.isEmpty());
        dialog.startSearch();
        QTRY_VERIFY(!dialog.searching());
        QCOMPARE(dialog.candidateCount(QStringLiteral("Blue")), 2);
        QCOMPARE(dialog.candidateCount(QStringLiteral("Gold")), 0);
        QCOMPARE(dialog.candidateCount(QStringLiteral("Album Name")), 0);
        QCOMPARE(dialog.choices().size(), 1);
        QCOMPARE(dialog.choices().front().trackIds, QList<quint64>{1});
        QVERIFY(dialog.choices().front().image.pixelColor(0, 0).blue() > 240);

        QList<QString> searches;
        QList<QByteArray> covers;
        for (const auto& request : server.requests) {
            if (request.target.startsWith("/ws/")) {
                searches.append(QUrlQuery(QUrl::fromEncoded(request.target)).queryItemValue("query", QUrl::FullyDecoded));
            } else {
                covers.append(request.target);
            }
        }
        QCOMPARE(searches, QStringList({
            QStringLiteral("releasegroup:\"Blue\" AND artist:\"Band\" AND primarytype:(Single OR EP)"),
            QStringLiteral("releasegroup:\"Gold\" AND artist:\"Band\" AND primarytype:(Single OR EP)")
        }));
        QCOMPARE(covers.size(), 2);
        QVERIFY(covers[0].contains(winningId));
        QVERIFY(covers[1].contains("b0000000"));
        dialog.setOnline(false);
        type->setCurrentText(QStringLiteral("Albums"));
        QCOMPARE(dialog.visibleAlbums(), 1);
        QTRY_VERIFY(!dialog.searching());
    }
};

QTEST_MAIN(TestArtworkLookup)
#include "tst_artworklookup.moc"
