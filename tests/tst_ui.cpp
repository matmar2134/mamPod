// Smoke tests for the user interface, run without a screen
// (QT_QPA_PLATFORM=offscreen). Uses fake iPods only.

#include "FakeIpod.h"

#include "device/DeviceSession.h"
#include "library/LibrarySession.h"

#include "app/MainWindow.h"
#include "device/ChangeSet.h"
#include "device/DeviceWatcher.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"

#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSettings>
#include <QSpinBox>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

using namespace mampod;

class UiTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void opensFolderAndShowsSongs();
    void sortsNaturallyAndFilters();
    void renamesIpodFromDeviceMenu();
    void editsTableCellsAndReopens();
    void blocksTableEditsForReadOnlySnapshot();

private:
    QTemporaryDir m_tmp;
};

void UiTest::initTestCase() {
    QVERIFY(m_tmp.isValid());
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("data")).toUtf8());
    // Never pick up real iPods that happen to be connected.
    qputenv("MAMPOD_NO_DEVICE_WATCH", "1");
    QCoreApplication::setOrganizationName(QStringLiteral("mamPod tests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_tmp.filePath(QStringLiteral("settings")));
    QSettings().setValue(QStringLiteral("confirmedWrites"), true);
    qRegisterMetaType<SnapshotPtr>();
    qRegisterMetaType<ChangeSet>();
    qRegisterMetaType<ChangeResult>();
    qRegisterMetaType<RebuildPlan>();
    qRegisterMetaType<LibraryScanResult>();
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

    auto* watcher = window.findChild<DeviceWatcher*>();
    auto* warning = window.findChild<QLabel*>(QStringLiteral("macIpodWarning"));
    QVERIFY(watcher && warning);
    QVERIFY(!warning->isVisible());
    watcher->macIpodDetected(true);
    QVERIFY(warning->isVisible());
    QVERIFY(warning->text().contains(QStringLiteral("erases")));
    QVERIFY(!QApplication::activeModalWidget());
    watcher->macIpodDetected(false);
    QVERIFY(!warning->isVisible());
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

void UiTest::renamesIpodFromDeviceMenu() {
    const QString dir = m_tmp.filePath(QStringLiteral("rename"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 2, &error), qPrintable(error));

    MainWindow window;
    window.show();
    auto* watcher = window.findChild<DeviceWatcher*>();
    QVERIFY(watcher);
    watcher->ipodConnected(dir);  // Exercise the device combo with a fake mount.
    QTRY_VERIFY(window.windowTitle().contains(QStringLiteral("Test iPod")));

    QAction* rename = nullptr;
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text().contains(QStringLiteral("Rename iPod"))) {
            rename = action;
            break;
        }
    }
    QVERIFY(rename && rename->isEnabled());
    QTimer::singleShot(0, &window, [&window] {
        if (auto* dialog = window.findChild<QInputDialog*>()) {
            dialog->setTextValue(QStringLiteral("Renamed iPod"));
            dialog->accept();
        }
    });
    rename->trigger();
    QTRY_VERIFY(window.windowTitle().contains(QStringLiteral("Renamed iPod")));
    auto* combo = window.findChild<QComboBox*>();
    QVERIFY(combo);
    QVERIFY(combo->currentText().contains(QStringLiteral("Renamed iPod")));
    QCOMPARE(combo->currentData().toString(), dir);
}

void UiTest::editsTableCellsAndReopens() {
    const QString dir = m_tmp.filePath(QStringLiteral("inline-edit"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 3, &error), qPrintable(error));

    MainWindow window;
    window.show();
    window.openPath(dir);
    auto* table = window.findChild<QTableView*>();
    QVERIFY(table);
    auto* model = table->model();
    QTRY_COMPARE(model->rowCount(), 3);
    QVERIFY(!table->editTriggers().testFlag(QAbstractItemView::DoubleClicked));
    table->setFocus();
    const auto index = [model](int column) { return model->index(0, column); };
    table->setCurrentIndex(index(TrackTableModel::Title));
    const QVariant id = table->currentIndex().data(TrackTableModel::TrackIdRole);
    QTest::keyClick(table, Qt::Key_F2);
    auto* editor = table->findChild<QLineEdit*>();
    QVERIFY(editor);
    editor->setText(QStringLiteral("  Edited title  "));
    QTest::keyClick(editor, Qt::Key_Return);
    QTRY_COMPARE(index(TrackTableModel::Title).data().toString(), QStringLiteral("Edited title"));

    table->setCurrentIndex(index(TrackTableModel::Rating));
    QTest::keyClick(table, Qt::Key_F2);
    auto* rating = table->findChild<QSpinBox*>();
    QVERIFY(rating);
    QCOMPARE(rating->maximum(), 5);
    rating->setValue(4);
    QTest::keyClick(rating, Qt::Key_Return);
    QTRY_COMPARE(index(TrackTableModel::Rating).data(Qt::EditRole).toInt(), 4);

    window.openPath(dir);
    QTRY_COMPARE(model->rowCount(), 3);
    QCOMPARE(index(TrackTableModel::Title).data(TrackTableModel::TrackIdRole), id);
    QCOMPARE(index(TrackTableModel::Title).data().toString(), QStringLiteral("Edited title"));
    QCOMPARE(index(TrackTableModel::Rating).data(Qt::EditRole).toInt(), 4);
    QVERIFY(!model->flags(index(TrackTableModel::Plays)).testFlag(Qt::ItemIsEditable));
}

void UiTest::blocksTableEditsForReadOnlySnapshot() {
    auto snapshot = std::make_shared<IpodSnapshot>();
    Track track;
    track.id = 1;
    track.title = QStringLiteral("Read-only title");
    snapshot->tracks.append(track);
    TrackTableModel model;
    model.setSnapshot(snapshot);
    model.showPlaylist(-1);
    const QModelIndex title = model.index(0, TrackTableModel::Title);
    QVERIFY(!model.flags(title).testFlag(Qt::ItemIsEditable));
    QVERIFY(!model.setData(title, QStringLiteral("New title"), Qt::EditRole));
    QCOMPARE(title.data().toString(), track.title);
}

QTEST_MAIN(UiTest)
#include "tst_ui.moc"
