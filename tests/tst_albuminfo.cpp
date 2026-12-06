#include "library/AlbumInfoLookup.h"
#include "library/ArtworkLookup.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUrlQuery>

#include <functional>

using namespace mampod;

namespace {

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

constexpr auto cdDvdId = "a0000000-0000-0000-0000-000000000001";
constexpr auto twoCdId = "a0000000-0000-0000-0000-000000000002";

constexpr auto searchResults = R"({
    "created":"2026-05-01T01:02:03.000Z","count":2,"offset":0,"releases":[
        {"id":"a0000000-0000-0000-0000-000000000002","title":"Album!",
         "score":100,"status":"Official","date":"2001","track-count":3,
         "media":[{"position":1,"format":"CD","track-count":1},
                  {"position":2,"format":"CD","track-count":2}]},
        {"id":"a0000000-0000-0000-0000-000000000001","title":"Album!",
         "score":70,"status":"Official","date":"2013-09-09","track-count":3,
         "release-group":{"id":"b0000000-0000-0000-0000-000000000001","first-release-date":"2001"},
         "media":[{"position":1,"format":"DVD-Video","track-count":1},
                  {"position":2,"format":"CD","track-count":2}]}
    ]
})";

constexpr auto cdDvd = R"json({
    "id":"a0000000-0000-0000-0000-000000000001","title":"Album!","status":"Official",
    "country":"GB","date":"2013-09-09","disambiguation":"deluxe edition",
    "artist-credit":[{"name":"A+","joinphrase":" & ","artist":{"name":"A Plus"}},
                     {"name":"B","joinphrase":"","artist":{"name":"B"}}],
    "release-group":{"id":"b0000000-0000-0000-0000-000000000001","first-release-date":"2001-02",
                     "primary-type":"Album","secondary-types":["Compilation"]},
    "genres":[{"name":"hip hop","count":2},{"name":"indie rock","count":6}],
    "media":[
        {"position":1,"format":"DVD-Video","track-count":1,"tracks":[
            {"position":1,"number":"1","title":"The Video","length":1000,
             "recording":{"title":"The Video","video":true}}]},
        {"position":2,"format":"CD","track-count":2,"tracks":[
            {"position":1,"number":"01","title":"First","length":181000,
             "artist-credit":[{"name":"A+","joinphrase":" feat. ","artist":{"name":"A Plus"}},
                              {"name":"Guest","joinphrase":"","artist":{"name":"Guest"}}],
             "recording":{"title":"First (Original)","length":180000,"video":false}},
            {"position":2,"number":"02","title":"Second","length":null,
             "recording":{"title":"Second","length":200000,"video":false}}]}
    ]
})json";

constexpr auto twoCd = R"({
    "id":"a0000000-0000-0000-0000-000000000002","title":"Album!","status":"Official","date":"2001",
    "artist-credit":[{"name":"Various Artists","joinphrase":"","artist":{"name":"Various Artists"}}],
    "release-group":{"id":"b0000000-0000-0000-0000-000000000002","first-release-date":"",
                     "primary-type":"Album","secondary-types":[]},
    "genres":[],
    "media":[
        {"position":1,"format":"CD","track-count":1,"tracks":[
            {"position":1,"number":"1","title":"First","length":181000,
             "recording":{"title":"First","video":false}}]},
        {"position":2,"format":"CD","track-count":2,"tracks":[
            {"position":1,"number":"1","title":"Second","length":200000,
             "recording":{"title":"Second","video":false}},
            {"position":2,"number":"2","title":"Third","length":230000,
             "recording":{"title":"Third","video":false}}]}
    ]
})";

} // namespace

class TestAlbumInfo : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void ranksAndParsesReleases() {
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        server.respond = [](const auto& request, auto* socket) {
            if (request.target.startsWith("/ws/2/release-group/?"))
                HttpServer::send(socket, "200 OK", R"({"count":0,"offset":0,"release-groups":[]})");
            else if (request.target.startsWith("/ws/2/release/?"))
                HttpServer::send(socket, "200 OK", searchResults);
            else if (request.target.contains(cdDvdId))
                HttpServer::send(socket, "200 OK", cdDvd);
            else if (request.target.contains(twoCdId))
                HttpServer::send(socket, "200 OK", twoCd);
            else
                HttpServer::send(socket, "200 OK", R"({
                    "id":"b0000000-0000-0000-0000-000000000002","title":"Album!",
                    "first-release-date":"","secondary-types":[],"genres":[
                        {"name":"hip hop","count":1},{"name":"r&b","count":8}]
                })");
        };

        ArtworkLookup artwork;
        artwork.setServiceUrls(server.url(), server.url());
        artwork.lookUp({{"A+", "Album!"}}, true);

        AlbumInfoLookup lookup;
        lookup.setServiceUrl(server.url());
        QSignalSpy found(&lookup, &AlbumInfoLookup::albumFound);
        QSignalSpy progress(&lookup, &AlbumInfoLookup::progress);
        QSignalSpy finished(&lookup, &AlbumInfoLookup::finished);
        const AlbumInfoQuery album{"A+;B", "Album", 2001, {{}, {}}};
        lookup.lookUp({album});
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().at(0).toInt(), 0);
        QCOMPARE(found.first().at(2).toString(), QString());
        QCOMPARE(progress.first(), (QList<QVariant>{1, 1}));
        QCOMPARE(finished.size(), 1);

        const auto releases = found.first().at(1).value<QList<ReleaseInfo>>();
        QCOMPARE(releases.size(), 2);
        const auto& deluxe = releases.first();
        QCOMPARE(deluxe.id, QString(cdDvdId));
        QCOMPARE(deluxe.artist, QString("A+ & B"));
        QCOMPARE(deluxe.year, 2001);
        QCOMPARE(deluxe.date, QString("2013-09-09"));
        QCOMPARE(deluxe.country, QString("GB"));
        QCOMPARE(deluxe.disambiguation, QString("deluxe edition"));
        QCOMPARE(deluxe.format, QString("DVD-Video + CD"));
        QCOMPARE(deluxe.discCount, 1);
        QCOMPARE(deluxe.tracks.size(), 2);
        QCOMPARE(deluxe.tracks.first().disc, 1);
        QCOMPARE(deluxe.tracks.first().number, 1);
        QCOMPARE(deluxe.tracks.first().title, QString("First"));
        QCOMPARE(deluxe.tracks.first().artist, QString("A+ feat. Guest"));
        QCOMPARE(deluxe.tracks.first().lengthMs, 181000);
        QCOMPARE(deluxe.tracks.last().lengthMs, 200000);
        QCOMPARE(deluxe.genre, QString("Indie Rock"));
        QVERIFY(deluxe.compilation);

        const auto& doubleAlbum = releases.last();
        QCOMPARE(doubleAlbum.id, QString(twoCdId));
        QCOMPARE(doubleAlbum.format, QStringLiteral("2\u00d7CD"));
        QCOMPARE(doubleAlbum.year, 2001);
        QCOMPARE(doubleAlbum.discCount, 2);
        QCOMPARE(doubleAlbum.tracks.size(), 3);
        QCOMPARE(doubleAlbum.tracks.last().disc, 2);
        QCOMPARE(doubleAlbum.tracks.last().number, 2);
        QCOMPARE(doubleAlbum.genre, QString("R&B"));
        QVERIFY(doubleAlbum.compilation);

        QCOMPARE(server.requests.size(), 5);
        // Requests are sent at least 1 s apart. They're timed on arrival, and
        // under load (tests run in parallel) one can arrive late and shorten
        // the next gap, so allow some slack. Without pacing, gaps are ~0 ms.
        for (int i = 1; i < server.requests.size(); ++i)
            QVERIFY(server.requests.at(i).time - server.requests.at(i - 1).time >= 750);
        const QUrlQuery query(QUrl::fromEncoded(server.requests.at(1).target));
        QCOMPARE(query.queryItemValue("query", QUrl::FullyDecoded), QString("release:\"Album\" AND artist:\"A\\+\""));
        QCOMPARE(query.queryItemValue("limit"), QString("15"));
        QVERIFY(server.requests.at(2).target.contains(cdDvdId));
        QVERIFY(server.requests.at(2).target.contains("inc=recordings+artist-credits+release-groups+genres+media"));
        lookup.lookUp({album});
        QCOMPARE(found.size(), 2);
        QCOMPARE(server.requests.size(), 5);
    }

    void matchesPartialAlbumsAndRejectsBonusTracks() {
        ReleaseInfo release;
        release.discCount = 2;
        release.tracks = {
            {1, 1, "First Song", {}, 180000},
            {1, 2, QStringLiteral("Don\u2019t Stop"), {}, 200000},
            {1, 3, "Unused Track", {}, 300000},
            {2, 1, "First Song", {}, 250000},
            {2, 2, "Finale", {}, 160000},
            {2, 3, "Another Unused Track", {}, 400000}
        };
        QList<Track> songs{
            {.id = 11, .title = "Don't Stop feat. Guest (Album Version)", .lengthMs = 202000},
            {.id = 12, .title = QStringLiteral("FIRST SONG \u2013 2011 Remaster"), .lengthMs = 249000},
            {.id = 13, .title = "Finale (Remastered 2009)", .trackNumber = 1, .discNumber = 2},
            {.id = 14, .title = "Local Bonus", .trackNumber = 3, .discNumber = 1, .lengthMs = 300000},
            {.id = 15, .title = "First Song [Album Version]", .trackNumber = 1, .discNumber = 1}
        };
        const auto matches = matchSongs(songs, release);
        QCOMPARE(matches.size(), 5);
        QCOMPARE(matchedCount(matches), 4);
        QCOMPARE(matches.at(0).songId, quint64(11));
        QCOMPARE(matches.at(0).trackIndex, 1);
        QCOMPARE(matches.at(1).trackIndex, 3);
        QCOMPARE(matches.at(2).trackIndex, 4);
        QCOMPARE(matches.at(3).trackIndex, -1);
        QCOMPARE(matches.at(4).trackIndex, 0);
    }

    void proposesTypedEditsInBothModes() {
        ReleaseInfo release;
        release.title = QStringLiteral("The \u201cAlbum\u201d \u2014 Today");
        release.artist = "A";
        release.year = 2001;
        release.genre = "Hip Hop";
        release.compilation = true;
        release.discCount = 2;
        release.tracks = {{1, 1, "Intro"}, {2, 1, "Second"},
                          {2, 2, QStringLiteral("Don't Stop"), "New Artist"}};
        const QList<Track> songs{
            {.id = 1, .title = QStringLiteral("don\u2019t  STOP"), .artist = "Old Artist",
             .album = "The \"album\"- Today", .albumArtist = "A;A", .genre = "Existing",
             .trackNumber = 8, .discNumber = 1, .year = 2013},
            {.id = 2, .title = "Bonus", .artist = "Local Artist"}
        };
        const QList<SongMatch> matches{{1, 2}, {2, -1}};
        const auto missing = toEdits(proposeChanges(songs, release, matches, FillMode::MissingOnly));
        QCOMPARE(missing.size(), 2);
        QCOMPARE(missing.first().trackIds, QList<quint64>{1});
        const auto& missingFields = missing.first().fields;
        QCOMPARE(missingFields.size(), 3);
        QCOMPARE(missingFields.value(TrackField::TrackCount), QVariant(2));
        QCOMPARE(missingFields.value(TrackField::DiscCount), QVariant(2));
        QCOMPARE(missingFields.value(TrackField::Compilation), QVariant(true));
        QCOMPARE(missingFields.value(TrackField::Compilation).typeId(), QMetaType::Bool);

        const auto everything = toEdits(proposeChanges(songs, release, matches, FillMode::Everything));
        QCOMPARE(everything.size(), 2);
        const auto& corrected = everything.first().fields;
        QCOMPARE(corrected.size(), 8);
        QCOMPARE(corrected.value(TrackField::Artist), QVariant("New Artist"));
        QCOMPARE(corrected.value(TrackField::AlbumArtist), QVariant("A"));
        QCOMPARE(corrected.value(TrackField::Year), QVariant(2001));
        QCOMPARE(corrected.value(TrackField::Year).typeId(), QMetaType::Int);
        QCOMPARE(corrected.value(TrackField::TrackNumber), QVariant(2));
        QCOMPARE(corrected.value(TrackField::DiscNumber), QVariant(2));
        const auto& unmatched = everything.last().fields;
        QCOMPARE(unmatched.size(), 5);
        QCOMPARE(unmatched.value(TrackField::Genre), QVariant("Hip Hop"));
        QVERIFY(!unmatched.contains(TrackField::Compilation));
        QVERIFY(!unmatched.contains(TrackField::DiscNumber));
    }

    void leavesUnsetSingleDiscFieldsAndNeverClearsCompilation() {
        ReleaseInfo release;
        release.discCount = 1;
        release.tracks = {{1, 1, "Song"}};
        QList<Track> songs{{.id = 1, .title = "Song", .trackNumber = 1, .trackCount = 1,
                            .compilation = true}};
        const QList<SongMatch> matches{{1, 0}};
        QVERIFY(proposeChanges(songs, release, matches, FillMode::Everything).isEmpty());
        songs.first().discNumber = 2;
        songs.first().discCount = 2;
        QVERIFY(proposeChanges(songs, release, matches, FillMode::MissingOnly).isEmpty());
        const auto edits = toEdits(proposeChanges(songs, release, matches, FillMode::Everything));
        QCOMPARE(edits.size(), 1);
        QCOMPARE(edits.first().fields.size(), 2);
        QCOMPARE(edits.first().fields.value(TrackField::DiscNumber), QVariant(1));
        QCOMPARE(edits.first().fields.value(TrackField::DiscCount), QVariant(1));
    }

    void cancelsBetweenRequestsAndCanBeReused() {
        HttpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        AlbumInfoLookup lookup;
        lookup.setServiceUrl(server.url());
        server.respond = [&](const auto&, auto* socket) {
            lookup.cancel();
            HttpServer::send(socket, "200 OK", searchResults);
        };

        QSignalSpy found(&lookup, &AlbumInfoLookup::albumFound);
        QSignalSpy finished(&lookup, &AlbumInfoLookup::finished);
        lookup.lookUp({{"Various Artists", "Canceled"}, {"A", "Skipped"}});
        QCOMPARE(server.requests.size(), 1);
        const QUrlQuery query(QUrl::fromEncoded(server.requests.first().target));
        QCOMPARE(query.queryItemValue("query", QUrl::FullyDecoded), QString("release:\"Canceled\""));
        QCOMPARE(found.size(), 1);
        QVERIFY(found.first().at(1).value<QList<ReleaseInfo>>().isEmpty());
        QCOMPARE(finished.size(), 1);

        server.respond = [](const auto&, auto* socket) {
            HttpServer::send(socket, "200 OK", R"({"count":0,"offset":0,"releases":[]})");
        };
        lookup.lookUp({{"", "Retry"}});
        QCOMPARE(server.requests.size(), 2);
        QCOMPARE(found.size(), 2);
        QCOMPARE(finished.size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestAlbumInfo)
#include "tst_albuminfo.moc"
