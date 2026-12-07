#include "FakeIpod.h"
#include "library/AcoustIdLookup.h"
#include "library/LibraryDatabase.h"
#include "media/Transcoder.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSet>
#include <QThread>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>

using namespace mampod;

namespace {

struct HttpServer : QTcpServer {
    struct Request {
        QByteArray target;
        QByteArray headers;
        QByteArray body;
        qint64 time = 0;
    };
    QList<Request> requests;
    QElapsedTimer clock;
    std::function<void(const Request&, QTcpSocket*)> respond;

    HttpServer() {
        clock.start();
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, data = QByteArray()]() mutable {
                    data += socket->readAll();
                    const auto end = data.indexOf("\r\n\r\n");
                    if (end < 0) return;
                    const QByteArray headers = data.left(end);
                    const auto lines = headers.split('\n');
                    int length = 0;
                    for (const auto& line : lines) {
                        if (line.toLower().startsWith("content-length:"))
                            length = line.sliced(15).trimmed().toInt();
                    }
                    if (data.size() < end + 4 + length) return;
                    const QByteArray target = lines.first().split(' ').value(1);
                    requests.append({target, headers, data.mid(end + 4, length), clock.elapsed()});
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

constexpr auto noMatch = R"({"status":"ok","results":[]})";
constexpr auto match = R"({
    "status":"ok","results":[
      {"score":0.25,"recordings":[{"title":"Wrong song"}]},
      {"score":0.99,"recordings":[{"id":"a0000000-0000-0000-0000-000000000001","title":"Right song",
        "duration":173,"artists":[{"name":"Artist"}],"releasegroups":[
          {"type":"Album","id":"b0000000-0000-0000-0000-000000000001","title":"Album"}
        ]}]}
    ]
})";

AudioFingerprint fakeFingerprint(const QString& path, qint64 lengthMs, const std::atomic<bool>&) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {{}, 0, file.errorString()};
    return {file.readAll(), int(lengthMs / 1000), {}};
}

Track makeFile(const QString& path, const QByteArray& fingerprint, quint64 id) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(fingerprint) != fingerprint.size()) return {};
    file.close();
    const QFileInfo info(path);
    Track track;
    track.id = id;
    track.localPath = info.absoluteFilePath();
    track.lengthMs = 173000;
    track.sizeBytes = info.size();
    track.sourceModifiedMs = info.lastModified().toMSecsSinceEpoch();
    return track;
}

} // namespace

class TestAcoustId : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void fingerprintsWithProcessingLimit_data() {
        QTest::addColumn<int>("threads");
        QTest::newRow("one") << 1;
        QTest::newRow("two") << 2;
    }

    void fingerprintsWithProcessingLimit() {
        QFETCH(int, threads);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(temp.filePath("library.sqlite"), &error), qPrintable(error));
        const auto first = makeFile(temp.filePath("one"), "a", 1);
        const auto second = makeFile(temp.filePath("two"), "b", 2);
        const auto third = makeFile(temp.filePath("three"), "c", 3);
        QVERIFY(first.id && second.id && third.id);

        QSemaphore firstStarted, thirdStarted;
        std::atomic<bool> stalled{false};
        QMutex mutex;
        QSet<QThread*> workers;
        int active = 0;
        int peak = 0;
        AcoustIdLookup lookup(QStringLiteral("test-key"), {},
            [&](const QString& path, qint64, const std::atomic<bool>&) {
                {
                    QMutexLocker lock(&mutex);
                    workers.insert(QThread::currentThread());
                    peak = std::max(peak, ++active);
                }
                const auto finished = qScopeGuard([&] {
                    QMutexLocker lock(&mutex);
                    --active;
                });
                if (threads > 1) {
                    if (path == first.localPath) {
                        firstStarted.release(2);
                        if (!thirdStarted.tryAcquire(1, 5000)) stalled = true;
                    } else {
                        if (!firstStarted.tryAcquire(1, 5000)) stalled = true;
                        if (path == third.localPath) thirdStarted.release();
                    }
                }
                // No fingerprint to send, so the pool can be tested without requests.
                return AudioFingerprint{};
            });
        std::atomic<bool> cancel{false};
        QList<int> found;
        lookup.lookUp(db, {first, second, third}, cancel,
                      [&](int index, const SoundSuggestion&) { found << index; }, threads);
        QVERIFY2(!stalled, "The third fingerprint waited for the first despite a free worker");
        QCOMPARE(peak, threads);
        QCOMPARE(workers.size(), threads);
        QCOMPARE(found, (QList<int>{0, 1, 2}));
    }

    void requestsMatchesAndCache() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto first = makeFile(temp.filePath("one"), "abc+def=", 1);
        const auto second = makeFile(temp.filePath("two"), "no-match", 2);
        const auto copy = makeFile(temp.filePath("copy"), "abc+def=", 3);
        QVERIFY(first.id && second.id && copy.id);
        const auto dbPath = temp.filePath("library.sqlite");
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.respond = [](const auto& request, auto* socket) {
            if (request.target == "/v2/lookup") {
                HttpServer::send(socket, "200 OK", request.body.contains("no-match") ? noMatch : match);
            } else if (request.target.startsWith("/ws/2/recording/")) {
                HttpServer::send(socket, "200 OK", R"({
                    "releases":[{"id":"c0000000-0000-0000-0000-000000000001","title":"Album","date":"2004",
                      "status":"Official","release-group":{"id":"b0000000-0000-0000-0000-000000000001",
                      "first-release-date":"2003-02","primary-type":"Album"}}]
                })");
            } else if (request.target.startsWith("/ws/2/release/")) {
                HttpServer::send(socket, "200 OK", R"({
                    "media":[{"tracks":[{"position":7,"recording":{"id":"a0000000-0000-0000-0000-000000000001"}}]}]
                })");
            } else {
                HttpServer::send(socket, "404 Not Found");
            }
        };
        AcoustIdLookup lookup(QStringLiteral("test-key"), QStringLiteral("test-user"), fakeFingerprint);
        lookup.setServiceUrls(server.url(), server.url());
        std::atomic<bool> cancel{false};
        QList<SoundSuggestion> found;
        const auto collect = [&](int, const SoundSuggestion& suggestion) { found.append(suggestion); };
        QString error;
        {
            LibraryDatabase db;
            QVERIFY2(db.open(dbPath, &error), qPrintable(error));
            lookup.lookUp(db, {first, second}, cancel, collect);
        }
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.at(0).title, QStringLiteral("Right song"));
        QCOMPARE(found.at(0).artist, QStringLiteral("Artist"));
        QCOMPARE(found.at(0).album, QStringLiteral("Album"));
        QCOMPARE(found.at(0).year, 2003);
        QCOMPARE(found.at(0).trackNumber, 7);
        const auto edit = found.at(0).editFor(first);
        QCOMPARE(edit.trackIds, QList<quint64>{1});
        QCOMPARE(edit.fields.size(), 5);
        QVERIFY(found.at(1).error.isEmpty());
        QVERIFY(found.at(1).editFor(second).fields.isEmpty());
        QCOMPARE(server.requests.size(), 4);
        const auto request = server.requests.first();
        QVERIFY(request.headers.startsWith("POST /v2/lookup "));
        QVERIFY(request.headers.toLower().contains("acoustid-app-key: test-key"));
        QVERIFY(request.headers.toLower().contains("acoustid-user-key: test-user"));
        const QUrlQuery query(QString::fromLatin1(request.body));
        QCOMPARE(query.queryItemValue("duration"), QStringLiteral("173"));
        QCOMPARE(query.queryItemValue("fingerprint", QUrl::FullyDecoded), QStringLiteral("abc+def="));
        QCOMPARE(query.queryItemValue("meta", QUrl::FullyDecoded), QStringLiteral("recordings releasegroups compress"));
        QVERIFY(server.requests.at(1).headers.toLower().contains("user-agent: mampod/"));
        QVERIFY(server.requests.at(2).time - server.requests.at(1).time >= 850);
        found.clear();

        LibraryDatabase db;
        QVERIFY2(db.open(dbPath, &error), qPrintable(error));
        lookup.lookUp(db, {first, second, copy}, cancel, collect);
        QCOMPARE(server.requests.size(), 4);
        QCOMPARE(found.size(), 3);
        QCOMPARE(found.at(0).title, QStringLiteral("Right song"));
        QVERIFY(found.at(1).title.isEmpty());
        QCOMPARE(found.at(2).trackNumber, 7);
    }

    void pacesRequestsAndDoesNotCacheErrors() {
        QTemporaryDir temp;
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(temp.filePath("library.sqlite"), &error), qPrintable(error));
        const auto first = makeFile(temp.filePath("one"), "unknown", 1);
        const auto second = makeFile(temp.filePath("two"), "bad", 2);
        QVERIFY(first.id && second.id);
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.respond = [](const auto& request, auto* socket) {
            if (request.body.contains("bad"))
                HttpServer::send(socket, "400 Bad Request", R"({"status":"error","error":{"code":4,"message":"Invalid fingerprint"}})");
            else
                HttpServer::send(socket, "200 OK", noMatch);
        };
        AcoustIdLookup lookup(QStringLiteral("test-key"), {}, fakeFingerprint);
        lookup.setServiceUrls(server.url(), server.url());
        std::atomic<bool> cancel{false};
        QList<SoundSuggestion> found;
        const auto collect = [&](int, const SoundSuggestion& suggestion) { found.append(suggestion); };
        lookup.lookUp(db, {first, second}, cancel, collect);
        QCOMPARE(server.requests.size(), 2);
        QVERIFY(server.requests.at(1).time - server.requests.at(0).time >= 320);
        QCOMPARE(found.size(), 2);
        QVERIFY(found.first().error.isEmpty());
        QVERIFY(found.last().error.contains("Invalid fingerprint"));
        lookup.lookUp(db, {first, second}, cancel, collect);
        QCOMPARE(server.requests.size(), 3);
    }

    void backsOff_data() {
        QTest::addColumn<QByteArray>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("503") << QByteArray("503 Service Unavailable") << QByteArray();
        QTest::newRow("429") << QByteArray("429 Too Many Requests") << QByteArray();
        QTest::newRow("json") << QByteArray("200 OK")
            << QByteArray(R"({"status":"error","error":{"code":14,"message":"rate limit exceeded"}})");
    }

    void backsOff() {
        QFETCH(QByteArray, status);
        QFETCH(QByteArray, body);
        QTemporaryDir temp;
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(temp.filePath("library.sqlite"), &error), qPrintable(error));
        const auto track = makeFile(temp.filePath("song"), "fingerprint", 1);
        QVERIFY(track.id);
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.respond = [&](const auto&, auto* socket) {
            if (server.requests.size() == 1)
                HttpServer::send(socket, status, body, "Retry-After: 1\r\n");
            else
                HttpServer::send(socket, "200 OK", noMatch);
        };
        AcoustIdLookup lookup(QStringLiteral("test-key"), {}, fakeFingerprint);
        lookup.setServiceUrls(server.url(), server.url());
        std::atomic<bool> cancel{false};
        int found = 0;
        lookup.lookUp(db, {track}, cancel, [&](int, const SoundSuggestion& suggestion) {
            QVERIFY(suggestion.error.isEmpty());
            ++found;
        });
        QCOMPARE(found, 1);
        QCOMPARE(server.requests.size(), 2);
        QVERIFY(server.requests.at(1).time - server.requests.at(0).time >= 900);
    }

    void cancelsAnInFlightRequest() {
        QTemporaryDir temp;
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(temp.filePath("library.sqlite"), &error), qPrintable(error));
        const auto track = makeFile(temp.filePath("song"), "fingerprint", 1);
        QVERIFY(track.id);
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        std::atomic<bool> cancel{false};
        server.respond = [&](const auto&, auto*) { cancel = true; };
        AcoustIdLookup lookup(QStringLiteral("test-key"), {}, fakeFingerprint);
        lookup.setServiceUrls(server.url(), server.url());
        lookup.lookUp(db, {track}, cancel, [](int, const SoundSuggestion&) { QFAIL("Cancelled lookup emitted a result"); });
        QCOMPARE(server.requests.size(), 1);
        QVERIFY(cancel);
        QVERIFY(db.soundLookup(track.localPath, track.sizeBytes, track.sourceModifiedMs).response.isEmpty());
    }

    void promptsForUserKey() {
        QTemporaryDir temp;
        LibraryDatabase db;
        QString error;
        QVERIFY2(db.open(temp.filePath("library.sqlite"), &error), qPrintable(error));
        const auto track = makeFile(temp.filePath("song"), "fingerprint", 1);
        QVERIFY(track.id);
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.respond = [](const auto&, auto* socket) {
            HttpServer::send(socket, "400 Bad Request", R"({"status":"error","error":{"code":21}})");
        };
        AcoustIdLookup lookup(QStringLiteral("test-key"), {}, fakeFingerprint);
        lookup.setServiceUrls(server.url(), server.url());
        std::atomic<bool> cancel{false};
        const auto result = lookup.lookUp(db, {track}, cancel,
            [](int, const SoundSuggestion&) { QFAIL("Lookup without a required user key emitted a result"); });
        QCOMPARE(result, AcoustIdLookup::Outcome::UserKeyNeeded);
        QCOMPARE(server.requests.size(), 1);
    }

    void fingerprintsGeneratedAudio() {
        if (test::ffmpeg().isEmpty() || Transcoder::ffmpegPath().isEmpty()) {
            QVERIFY2(!qEnvironmentVariableIsSet("MAMPOD_REQUIRE_FFMPEG"), "FFmpeg is required");
            QSKIP("FFmpeg is needed to generate and decode a test song");
        }
        QTemporaryDir temp;
        QString error;
        const auto path = temp.filePath("fixture.wav");
        QVERIFY2(test::makeAudio(path, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                        QStringLiteral("sine=frequency=440:duration=8")}, &error), qPrintable(error));
        std::atomic<bool> cancel{false};
        const auto fingerprint = fingerprintAudio(path, 0, cancel);
        QVERIFY2(fingerprint.error.isEmpty(), qPrintable(fingerprint.error));
        QVERIFY(!fingerprint.encoded.isEmpty());
        QCOMPARE(fingerprint.duration, 8);
        QCOMPARE(fingerprintAudio(path, 8000, cancel).encoded, fingerprint.encoded);
    }
};

QTEST_GUILESS_MAIN(TestAcoustId)
#include "tst_acoustid.moc"
