// Smoke tests for the user interface, run without a screen
// (QT_QPA_PLATFORM=offscreen). Uses fake iPods only.

#include "FakeIpod.h"

#include "device/DeviceSession.h"

#include "app/MainWindow.h"
#include "device/ChangeSet.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>

using namespace mampod;

class UiTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void opensFolderAndShowsSongs();
    void sortsNaturallyAndFilters();

private:
    QTemporaryDir m_tmp;
};

void UiTest::initTestCase() {
    QVERIFY(m_tmp.isValid());
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("data")).toUtf8());
    // Never pick up real iPods that happen to be connected.
    qputenv("MAMPOD_NO_DEVICE_WATCH", "1");
    qRegisterMetaType<SnapshotPtr>();
    qRegisterMetaType<ChangeSet>();
    qRegisterMetaType<ChangeResult>();
    qRegisterMetaType<RebuildPlan>();
}

void UiTest::opensFolderAndShowsSongs() {
    const QString dir = m_tmp.filePath(QStringLiteral("ipod"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 42, &error), qPrintable(error));

    MainWindow window;
    window.show();
    window.openPath(dir);

    auto* table = window.findChild<QTableView*>();
    QVERIFY(table);
    QTRY_COMPARE_WITH_TIMEOUT(table->model()->rowCount(), 42, 15000);
    QVERIFY(window.windowTitle().contains(QStringLiteral("Test iPod")));

    auto* playlists = window.findChild<QListWidget*>();
    QVERIFY(playlists);
    QVERIFY(playlists->count() >= 1);
    QCOMPARE(playlists->item(0)->text(), QStringLiteral("Library"));
}

void UiTest::sortsNaturallyAndFilters() {
    auto snapshot = std::make_shared<IpodSnapshot>();
    for (const char* album : {"Album 10", "Album 2", "album 1"}) {
        Track t;
        t.id = snapshot->tracks.size() + 1;
        t.title = QStringLiteral("Song");
        t.artist = QStringLiteral("Same");
        t.album = QString::fromLatin1(album);
        snapshot->tracks.append(t);
    }
    snapshot->tracks[1].title = QStringLiteral("Needle");

    TrackTableModel model;
    model.setSnapshot(snapshot);
    model.showPlaylist(-1);
    TrackFilterProxy proxy;
    proxy.setSourceModel(&model);
    proxy.sort(TrackTableModel::Album, Qt::AscendingOrder);

    auto albumAt = [&](int row) { return proxy.index(row, TrackTableModel::Album).data().toString(); };
    QCOMPARE(albumAt(0), QStringLiteral("album 1"));
    QCOMPARE(albumAt(1), QStringLiteral("Album 2"));
    QCOMPARE(albumAt(2), QStringLiteral("Album 10"));

    proxy.setSearchText(QStringLiteral("needle album"));
    QCOMPARE(proxy.rowCount(), 1);
    QCOMPARE(albumAt(0), QStringLiteral("Album 2"));
}

QTEST_MAIN(UiTest)
#include "tst_ui.moc"
