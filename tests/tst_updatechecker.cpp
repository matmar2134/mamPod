#include "app/MainWindow.h"
#include "library/UpdateChecker.h"

#include <QAbstractButton>
#include <QAction>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace mampod;

class TestUpdateChecker : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void versions();
    void parsesRelease();
    void tracksDailyChecksAndSkips();
    void automaticNotice();
    void manualOutcomes();

private:
    QTemporaryDir m_folder;
};

namespace {

constexpr auto latest = R"({"tag_name":"v99.1.10","html_url":"https://github.com/matmar2134/mamPod/releases/tag/v99.1.10","body":"Release notes","draft":false,"prerelease":false})";

struct ReleaseServer : QTcpServer {
    QByteArray request;
    QByteArray body = latest;
    QByteArray status = "200 OK";
    int requests = 0;

    ReleaseServer() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this,
                        [this, socket, data = QByteArray()]() mutable {
                    data += socket->readAll();
                    if (!data.contains("\r\n\r\n")) return;
                    request = data;
                    ++requests;
                    socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: " +
                                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
            }
        });
    }

    QUrl url() const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1/releases/latest").arg(serverPort()));
    }
};

}  // namespace

void TestUpdateChecker::initTestCase() {
    QVERIFY(m_folder.isValid());
    QCoreApplication::setOrganizationName("mamPod update tests");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_folder.path());
    qputenv("MAMPOD_DATA_DIR", m_folder.filePath("data").toUtf8());
    qputenv("MAMPOD_NO_DEVICE_WATCH", "1");
}

void TestUpdateChecker::versions() {
    QVERIFY(UpdateChecker::compareVersions("0.1.10", "0.1.9") > 0);
    QVERIFY(UpdateChecker::compareVersions("1.9", "1.10") < 0);
    QVERIFY(UpdateChecker::compareVersions("1.2.3-rc1", "1.2.3") < 0);
    QVERIFY(UpdateChecker::compareVersions("1.2.3", "1.2.3-rc1") > 0);
    QVERIFY(UpdateChecker::compareVersions("1.3.0-rc1", "1.2.3") > 0);
    QCOMPARE(UpdateChecker::compareVersions("1.2.0", "1.2"), 0);
}

void TestUpdateChecker::parsesRelease() {
    using Status = UpdateChecker::Status;
    const auto result = UpdateChecker::parseRelease(latest, "99.1.9");
    QCOMPARE(result.status, Status::Available);
    QCOMPARE(result.release.version, "99.1.10");
    QCOMPARE(result.release.url, QUrl("https://github.com/matmar2134/mamPod/releases/tag/v99.1.10"));
    QCOMPARE(result.release.body, "Release notes");
    QCOMPARE(UpdateChecker::parseRelease(latest, "99.1.10").status, Status::UpToDate);
    QCOMPARE(UpdateChecker::parseRelease(R"({"tag_name":"v100.0.0","prerelease":true})", "1").status,
             Status::UpToDate);
    QCOMPARE(UpdateChecker::parseRelease(R"({"tag_name":"v100.0.0","draft":true})", "1").status,
             Status::UpToDate);
    QCOMPARE(UpdateChecker::parseRelease(R"({"tag_name":"staging"})", "1").status, Status::UpToDate);
    for (const QByteArray json : {"{", "[]", "{}", R"({"tag_name":"v2","html_url":"file:///app.exe"})"}) {
        const auto malformed = UpdateChecker::parseRelease(json, "1");
        QCOMPARE(malformed.status, Status::Error);
        QVERIFY(!malformed.reason.isEmpty());
    }
}

void TestUpdateChecker::tracksDailyChecksAndSkips() {
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QSettings settings(folder.filePath("settings.ini"), QSettings::IniFormat);
    const auto now = QDateTime::currentDateTimeUtc();
    QVERIFY(UpdateChecker::automaticCheckDue(settings, true, now));
    QVERIFY(!UpdateChecker::automaticCheckDue(settings, false, now));

    ReleaseServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    UpdateChecker checker;
    checker.setServiceUrl(server.url());
    bool finished = false;
    checker.check(settings, [&](const UpdateChecker::Result&) { finished = true; });
    const auto last = settings.value("updates/lastCheck").toDateTime();
    QVERIFY(last.isValid());
    QVERIFY(!UpdateChecker::automaticCheckDue(settings, true, last.addSecs(86399)));
    QVERIFY(UpdateChecker::automaticCheckDue(settings, true, last.addSecs(86400)));
    QTRY_VERIFY(finished);

    QVERIFY(!UpdateChecker::isSkipped(settings, "99.1.10"));
    UpdateChecker::skipVersion(settings, "99.1.10");
    QSettings reopened(settings.fileName(), QSettings::IniFormat);
    QVERIFY(UpdateChecker::isSkipped(reopened, "99.1.10"));
    QVERIFY(!UpdateChecker::isSkipped(reopened, "99.1.11"));
}

void TestUpdateChecker::automaticNotice() {
    ReleaseServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    MainWindow window;
    auto* checker = window.findChild<UpdateChecker*>();
    QVERIFY(checker);
    checker->setServiceUrl(server.url());

    const auto findButton = [&window](const QString& text) -> QPushButton* {
        for (auto* button : window.statusBar()->findChildren<QPushButton*>()) {
            if (button->text() == text) return button;
        }
        return nullptr;
    };
    QTRY_VERIFY_WITH_TIMEOUT(findButton("Skip This Version"), 7000);
    QVERIFY(findButton("Download"));
    QVERIFY(findButton("Close"));
    QVERIFY(!window.findChild<QMessageBox*>());
    QCOMPARE(server.requests, 1);
    findButton("Skip This Version")->click();
    QTRY_VERIFY(!findButton("Skip This Version"));
    QVERIFY(UpdateChecker::isSkipped(QSettings(), "99.1.10"));
}

void TestUpdateChecker::manualOutcomes() {
    QSettings settings;
    settings.setValue("updates/automatic", false);
    UpdateChecker::skipVersion(settings, "99.1.10");

    ReleaseServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    MainWindow window;
    auto* checker = window.findChild<UpdateChecker*>();
    QVERIFY(checker);
    checker->setServiceUrl(server.url());

    QAction* checkAction = nullptr;
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text() == QString::fromUtf8("Check for Updates\xe2\x80\xa6")) checkAction = action;
    }
    QVERIFY(checkAction);
    checkAction->trigger();
    QTRY_VERIFY(window.findChild<QMessageBox*>());
    auto* message = window.findChild<QMessageBox*>();
    QCOMPARE(message->text(), "mamPod 99.1.10 is available");
    const auto buttons = message->buttons();
    QVERIFY(std::any_of(buttons.cbegin(), buttons.cend(),
                        [](const auto* button) { return button->text() == "Download"; }));
    QVERIFY(server.request.startsWith("GET /releases/latest HTTP/1.1\r\n"));
    QVERIFY(server.request.contains("User-Agent: mamPod/" MAMPOD_VERSION
                                   " ( https://github.com/matmar2134/mamPod )\r\n"));
    QVERIFY(server.request.contains("Accept: application/vnd.github+json\r\n"));
    message->reject();
    QTRY_VERIFY(!window.findChild<QMessageBox*>());

    server.body = R"({"tag_name":"v)" MAMPOD_VERSION R"(","html_url":"https://github.com/matmar2134/mamPod/releases"})";
    checkAction->trigger();
    QTRY_VERIFY(window.findChild<QMessageBox*>());
    message = window.findChild<QMessageBox*>();
    QCOMPARE(message->text(), "mamPod is up to date.");
    message->reject();
    QTRY_VERIFY(!window.findChild<QMessageBox*>());

    server.status = "503 Service Unavailable";
    checkAction->trigger();
    QTRY_VERIFY(window.findChild<QMessageBox*>());
    message = window.findChild<QMessageBox*>();
    QCOMPARE(message->text(), "Couldn't check for updates.");
    QCOMPARE(message->informativeText(), "GitHub couldn't provide the latest release. Try again later.");
    QCOMPARE(server.requests, 3);
}
QTEST_MAIN(TestUpdateChecker)
#include "tst_updatechecker.moc"
