// Smoke tests for the user interface, run without a screen
// (QT_QPA_PLATFORM=offscreen). Uses fake iPods only.

#include "FakeIpod.h"

#include "device/DeviceSession.h"
#include "library/LibrarySession.h"

#include "app/MainWindow.h"
#include "app/PlaylistSidebar.h"
#include "app/TrackTableView.h"
#include "device/ChangeSet.h"
#include "device/DeviceWatcher.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QMimeData>
#include <QUrl>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QSettings>
#include <QSpinBox>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QScrollBar>
#include <QtTest>

using namespace mampod;

class UiTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void opensFolderAndShowsSongs();
    void librarySourcesAndCopy();
    void sortsNaturallyAndFilters();
    void renamesIpodFromDeviceMenu();
    void editsTableCellsAndReopens();
    void keepsSelectionAndRatesWithStars();
    void blocksTableEditsForReadOnlySnapshot();
    void dragShowsASmallLabel();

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
    QCOMPARE(playlists->currentItem()->text(), QStringLiteral("Test iPod"));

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

void UiTest::librarySourcesAndCopy() {
    if (test::ffmpeg().isEmpty()) QSKIP("ffmpeg is needed to generate the test audio");
    const QString dir = m_tmp.filePath(QStringLiteral("library-ipod"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 2, &error), qPrintable(error));
    const QString audio = m_tmp.filePath(QStringLiteral("library-song.mp3"));
    QVERIFY2(test::makeAudio(audio, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                    QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"),
                                    QStringLiteral("libmp3lame"), QStringLiteral("-metadata"),
                                    QStringLiteral("title=Library song")}, &error),
             qPrintable(error));

    MainWindow window;
    window.show();
    auto* table = window.findChild<QTableView*>();
    auto* sidebar = window.findChild<PlaylistSidebar*>();
    QVERIFY(table && sidebar);
    QTRY_VERIFY(window.windowTitle().startsWith(QStringLiteral("Library")));
    QCOMPARE(sidebar->currentItem()->text(), QStringLiteral("Library"));
    QCOMPARE(table->model()->rowCount(), 0);

    auto drop = [sidebar](int row, const QMimeData* mime) {
        const QPoint pos = sidebar->visualItemRect(sidebar->item(row)).center();
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        QDragEnterEvent enter(QPointF(pos), Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
#else
        QDragEnterEvent enter(pos, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
#endif
        QApplication::sendEvent(sidebar->viewport(), &enter);
        QDropEvent event(pos, Qt::CopyAction, mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(sidebar->viewport(), &event);
        return event.isAccepted();
    };

    QMimeData files;
    files.setUrls({QUrl::fromLocalFile(audio)});
    QVERIFY(drop(0, &files));
    QTRY_COMPARE(table->model()->rowCount(), 1);
    const QModelIndex title = table->model()->index(0, TrackTableModel::Title);
    QCOMPARE(title.data().toString(), QStringLiteral("Library song"));
    QVERIFY(table->model()->setData(title, QStringLiteral("Edited library song"), Qt::EditRole));
    QTRY_COMPARE(table->model()->index(0, TrackTableModel::Title).data().toString(),
                 QStringLiteral("Edited library song"));

    window.openPath(dir);
    QTRY_COMPARE(table->model()->rowCount(), 2);
    const int ipodRow = sidebar->currentRow();
    QVERIFY(ipodRow > 0);
    sidebar->setCurrentRow(0);
    QCOMPARE(table->model()->rowCount(), 1);
    const std::unique_ptr<QMimeData> tracks(table->model()->mimeData({table->model()->index(0, 0)}));
    QVERIFY(drop(ipodRow, tracks.get()));
    sidebar->setCurrentRow(ipodRow);
    QTRY_COMPARE(table->model()->rowCount(), 3);
    sidebar->setCurrentRow(0);
    QCOMPARE(table->model()->rowCount(), 1);

    table->selectRow(0);
    QAction* remove = nullptr;
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->text().contains(QStringLiteral("Remove from Library"))) remove = action;
    }
    QVERIFY(remove && remove->isEnabled());
    QTimer::singleShot(0, &window, [] {
        if (auto* confirm = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            confirm->button(QMessageBox::Yes)->click();
        }
    });
    remove->trigger();
    QTRY_COMPARE(table->model()->rowCount(), 0);
    QVERIFY(QFile::exists(audio));
    sidebar->setCurrentRow(ipodRow);
    QCOMPARE(table->model()->rowCount(), 3);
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
    snapshot->tracks[1].missing = true;
    model.setSnapshot(snapshot);
    model.showPlaylist(-1);
    QVERIFY(model.index(1, TrackTableModel::Title).data(Qt::ForegroundRole).isValid());
    QVERIFY(model.index(1, TrackTableModel::Title).data(Qt::ToolTipRole).toString().contains(QStringLiteral("missing")));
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

void UiTest::keepsSelectionAndRatesWithStars() {
    const QString dir = m_tmp.filePath(QStringLiteral("keep-selection"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 60, &error), qPrintable(error));

    MainWindow window;
    window.resize(900, 400);
    window.show();
    window.openPath(dir);
    auto* table = window.findChild<QTableView*>();
    QVERIFY(table);
    auto* model = table->model();
    QTRY_COMPARE(model->rowCount(), 60);

    // Select a song further down, as when working down the list.
    const int row = 40;
    table->setFocus();
    table->setCurrentIndex(model->index(row, TrackTableModel::Title));
    table->selectRow(row);
    table->scrollTo(model->index(row, 0), QAbstractItemView::PositionAtCenter);
    const int scroll = table->verticalScrollBar()->value();
    QVERIFY(scroll > 0);
    const QVariant id = model->index(row, 0).data(TrackTableModel::TrackIdRole);

    // Click the third star: rating 3, and the song stays selected where it was.
    auto clickStar = [&](int star) {
        const int r = table->currentIndex().row();
        const QRect cell = table->visualRect(model->index(r, TrackTableModel::Rating));
        const int w = table->fontMetrics().horizontalAdvance(QChar(0x2605)) + 2;
        QTest::mouseClick(table->viewport(), Qt::LeftButton, {},
                          QPoint(cell.left() + 4 + (star - 1) * w + w / 2, cell.center().y()));
    };
    clickStar(3);
    QTRY_COMPARE(model->index(table->currentIndex().row(), TrackTableModel::Rating).data(Qt::EditRole).toInt(), 3);
    QCOMPARE(table->currentIndex().data(TrackTableModel::TrackIdRole), id);
    QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
    QCOMPARE(table->selectionModel()->selectedRows().first().data(TrackTableModel::TrackIdRole), id);
    QCOMPARE(table->verticalScrollBar()->value(), scroll);

    // Clicking the same star again clears the rating.
    clickStar(3);
    QTRY_COMPARE(model->index(table->currentIndex().row(), TrackTableModel::Rating).data(Qt::EditRole).toInt(), 0);
    QCOMPARE(table->currentIndex().data(TrackTableModel::TrackIdRole), id);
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
void UiTest::dragShowsASmallLabel() {
    // Dragging songs shows a small label, not a picture of every selected row.
    QCOMPARE(TrackTableView::dragLabel(1, QStringLiteral("Trill")), QStringLiteral("Trill"));
    QCOMPARE(TrackTableView::dragLabel(8, QStringLiteral("Trill")), QStringLiteral("8 songs"));
    TrackTableView view;
    const QPixmap pixmap = view.dragPixmap(TrackTableView::dragLabel(8, {}));
    const QSizeF size = pixmap.deviceIndependentSize();
    QVERIFY(size.width() > 20 && size.width() < 200);
    QVERIFY(size.height() < 60);
    // Rounded corners: the corner pixel is see-through.
    QCOMPARE(pixmap.toImage().pixelColor(0, 0).alpha(), 0);
}

#include "tst_ui.moc"
