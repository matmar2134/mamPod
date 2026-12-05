#include "app/AlbumDetailWidget.h"
#include "app/AlbumGridView.h"
#include "library/TrackTableModel.h"

#include <QContextMenuEvent>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QSignalSpy>
#include <QTimeZone>
#include <QtTest>

using namespace mampod;

namespace {

IpodSnapshot snapshot() {
    IpodSnapshot result;
    result.device.mountPoint = QStringLiteral("test-library");
    for (int id = 1; id <= 7; ++id) {
        Track track;
        track.id = id;
        track.title = QStringLiteral("Track %1").arg(id);
        track.artist = QStringLiteral("Performer");
        track.genre = QStringLiteral("Jazz");
        track.trackNumber = id;
        track.lengthMs = 185000;
        track.added = QDateTime(QDate(2026, 1, id), QTime(12, 0), QTimeZone::utc());
        result.tracks.append(track);
    }
    return result;
}

QList<AlbumGroup> albums() {
    return {{QStringLiteral("Beta"), QStringLiteral("First"), 2000, {4}, {}, 0, 0},
            {QStringLiteral("Alpha"), QStringLiteral("Disc 10"), 2020, {3}, {}, 0, 0},
            {QStringLiteral("Alpha"), QStringLiteral("Disc 2"), 2020, {1, 2, 7}, {}, 0, 0},
            {QStringLiteral("Alpha"), QStringLiteral("Zebra"), 2018, {5}, {}, 0, 0},
            {QStringLiteral("Gamma"), QStringLiteral("Last"), 2021, {6}, {}, 0, 0}};
}

QWidget* tiles(AlbumGridView& view) {
    return view.findChild<QWidget*>(QStringLiteral("albumTiles"));
}

QPoint secondCoverPoint(QWidget* grid, int x, int y) {
    constexpr int margin = 12;
    constexpr int cover = 120;
    const int span = grid->width() - 2 * margin - cover;
    const int intervals = span / (cover + margin);
    return QPoint(margin + span / intervals + x, y);
}

AlbumDetailWidget* detail(AlbumGridView& view) {
    return view.findChild<AlbumDetailWidget*>();
}

void prepare(AlbumGridView& view, int width = 470) {
    view.resize(width, 700);
    view.setCoverSize(120);
    view.setAlbums(albums(), snapshot(), true);
    view.show();
    QCoreApplication::processEvents();
}

}  // namespace

class AlbumGridTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void sortingAndFilter();
    void inlinePanelReflows();
    void pageAndActions();
    void trackSelectionAndPlayback();
    void dragMimeMatchesTable();
};

void AlbumGridTest::sortingAndFilter() {
    AlbumGridView view(nullptr);
    prepare(view);
    QWidget* grid = tiles(view);
    QTest::keyClick(grid, Qt::Key_Right);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{5});
    QTest::keyClick(grid, Qt::Key_Right);
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));
    QTest::keyClick(grid, Qt::Key_Right);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{3});
    QTest::keyClick(grid, Qt::Key_Left);
    QTest::keyClick(grid, Qt::Key_Down);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{6});
    QTest::keyClick(grid, Qt::Key_Up);
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));

    view.setSort(AlbumGridView::Sort::Title);
    QTest::keyClick(grid, Qt::Key_Right);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{3});
    view.setSort(AlbumGridView::Sort::Year);
    QTest::keyClick(grid, Qt::Key_Left);
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));
    QTest::keyClick(grid, Qt::Key_Left);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{5});
    view.setSort(AlbumGridView::Sort::RecentlyAdded);
    QTest::keyClick(grid, Qt::Key_Right);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{4});
    QTest::keyClick(grid, Qt::Key_Left);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{5});
    QTest::keyClick(grid, Qt::Key_Left);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{6});
    QTest::keyClick(grid, Qt::Key_Left);
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));

    view.setFilterText(QStringLiteral("  bEtA "));
    QVERIFY(view.selectedTrackIds().isEmpty());
    QTest::keyClick(grid, Qt::Key_Enter);
    QVERIFY(detail(view)->isVisible());
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{4});
    view.setFilterText(QStringLiteral("DISC 10"));
    QVERIFY(!detail(view)->isVisible());
    QTest::keyClick(grid, Qt::Key_Right);
    QCOMPARE(view.selectedTrackIds(), QList<quint64>{3});
    view.setFilterText(QStringLiteral("no albums"));
    QTest::keyClick(grid, Qt::Key_Enter);
    QVERIFY(view.selectedTrackIds().isEmpty());
}

void AlbumGridTest::inlinePanelReflows() {
    AlbumGridView view(nullptr);
    prepare(view);
    QWidget* grid = tiles(view);
    QTest::mouseClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 24, 40));
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));
    QVERIFY(detail(view)->isVisible());
    QCOMPARE(detail(view)->parentWidget(), grid);
    QCOMPARE(detail(view)->width(), grid->width() - 24);
    const int firstRowPanel = detail(view)->y();
    QVERIFY(firstRowPanel > 132);
    QTest::mouseClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 24, 40));
    QVERIFY(!detail(view)->isVisible());
    QTest::mouseClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 24, 40));
    view.resize(225, 700);
    QCoreApplication::processEvents();
    QVERIFY(detail(view)->y() > firstRowPanel + 120);
    QCOMPARE(detail(view)->width(), grid->width() - 24);
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));
    QTest::keyClick(grid, Qt::Key_Escape);
    QVERIFY(!detail(view)->isVisible());
}

void AlbumGridTest::pageAndActions() {
    AlbumGridView view(nullptr);
    prepare(view, 800);
    view.setOpenMode(AlbumGridView::OpenMode::Page);
    view.setCanAddToDevice(true);
    view.setOnDeviceTrackIds({1, 2, 7});
    QSignalSpy play(&view, &AlbumGridView::playRequested);
    QSignalSpy add(&view, &AlbumGridView::addToDeviceRequested);
    QSignalSpy menu(&view, &AlbumGridView::contextMenuRequested);
    QSignalSpy artwork(&view, &AlbumGridView::findArtworkRequested);

    auto* grid = tiles(view);
    QTest::mouseDClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 24, 40));
    QCOMPARE(play.size(), 1);
    QCOMPARE(play.takeFirst().at(0).value<QList<quint64>>(), (QList<quint64>{1, 2, 7}));
    QTest::mouseMove(grid, secondCoverPoint(grid, 85, 107));
    QTest::mouseClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 85, 107));
    QCOMPARE(play.size(), 1);
    play.clear();

    QTest::mouseClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 24, 40));
    QVERIFY(!grid->isVisible());
    QVERIFY(detail(view)->isVisible());
    QVERIFY(detail(view)->height() >= detail(view)->heightForWidth(detail(view)->width()));
    QVERIFY(view.findChild<QWidget*>(QStringLiteral("onDeviceBadge"))->isVisible());
    const auto click = [&view](const QString& name) {
        auto* button = view.findChild<QPushButton*>(name);
        QVERIFY(button->isVisible());
        QTest::mouseClick(button, Qt::LeftButton);
    };
    click(QStringLiteral("playAlbum"));
    click(QStringLiteral("shuffleAlbum"));
    click(QStringLiteral("addAlbumToDevice"));
    click(QStringLiteral("albumMore"));
    click(QStringLiteral("findAlbumArtwork"));
    QCOMPARE(play.size(), 2);
    QCOMPARE(play.at(0).at(0).value<QList<quint64>>(), (QList<quint64>{1, 2, 7}));
    QCOMPARE(play.at(0).at(1).toInt(), 0);
    QVERIFY(!play.at(0).at(2).toBool());
    QVERIFY(play.at(1).at(2).toBool());
    QCOMPARE(add.size(), 1);
    QCOMPARE(menu.size(), 1);
    QCOMPARE(artwork.size(), 1);
    click(QStringLiteral("backToAlbums"));
    QVERIFY(grid->isVisible());
    QVERIFY(!detail(view)->isVisible());
    const QPoint tile = secondCoverPoint(grid, 24, 40);
    QContextMenuEvent coverMenu(QContextMenuEvent::Mouse, tile, grid->mapToGlobal(tile));
    QApplication::sendEvent(grid, &coverMenu);
    QCOMPARE(menu.size(), 2);
    QCOMPARE(menu.last().at(0).value<QList<quint64>>(), (QList<quint64>{1, 2, 7}));
}

void AlbumGridTest::trackSelectionAndPlayback() {
    AlbumGridView view(nullptr);
    prepare(view, 800);
    auto* grid = tiles(view);
    QTest::mouseClick(grid, Qt::LeftButton, {}, secondCoverPoint(grid, 24, 40));
    auto* tracks = detail(view)->findChild<QListWidget*>();
    QVERIFY(tracks->isVisible());
    QCoreApplication::processEvents();
    const auto pos = [tracks](int row) { return tracks->visualItemRect(tracks->item(row)).center(); };
    QCOMPARE(pos(0).x(), pos(1).x());
    QVERIFY(pos(2).x() > pos(1).x());
    QSignalSpy selection(&view, &AlbumGridView::selectionChanged);
    QTest::mouseClick(tracks->viewport(), Qt::LeftButton, {}, pos(0));
    QTest::mouseClick(tracks->viewport(), Qt::LeftButton, Qt::ControlModifier, pos(2));
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 7}));
    QVERIFY(selection.size() >= 2);
    QTest::mouseClick(tracks->viewport(), Qt::LeftButton, {}, pos(0));
    QTest::mouseClick(tracks->viewport(), Qt::LeftButton, Qt::ShiftModifier, pos(2));
    QCOMPARE(view.selectedTrackIds(), (QList<quint64>{1, 2, 7}));
    QSignalSpy play(&view, &AlbumGridView::playRequested);
    QTest::mouseClick(tracks->viewport(), Qt::LeftButton, {}, pos(1));
    QTest::mouseDClick(tracks->viewport(), Qt::LeftButton, {}, pos(1));
    QCOMPARE(play.size(), 1);
    QCOMPARE(play.at(0).at(1).toInt(), 1);
    QSignalSpy menu(&view, &AlbumGridView::contextMenuRequested);
    QContextMenuEvent trackMenu(QContextMenuEvent::Mouse, pos(2), tracks->viewport()->mapToGlobal(pos(2)));
    QApplication::sendEvent(tracks->viewport(), &trackMenu);
    QCOMPARE(menu.size(), 1);
    QCOMPARE(menu.last().at(0).value<QList<quint64>>(), QList<quint64>{7});

    view.resize(500, 700);
    QCoreApplication::processEvents();
    QCOMPARE(pos(0).x(), pos(2).x());
    QVERIFY(pos(2).y() > pos(1).y());
}

void AlbumGridTest::dragMimeMatchesTable() {
    TrackTableModel table;
    auto source = std::make_shared<const IpodSnapshot>(snapshot());
    table.setSnapshot(source);
    table.showPlaylist(-1);
    const QList<quint64> ids{1, 2, 7};
    std::unique_ptr<QMimeData> songMime(table.mimeData({table.index(0, 0), table.index(1, 0), table.index(6, 0)}));
    std::unique_ptr<QMimeData> albumMime(TrackTableModel::trackIdsMime(source->device.mountPoint, ids));
    QCOMPARE(albumMime->formats(), table.mimeTypes());
    QCOMPARE(albumMime->data(TrackTableModel::kTrackIdsMime), songMime->data(TrackTableModel::kTrackIdsMime));
    QCOMPARE(TrackTableModel::decodeTrackIds(albumMime.get()), ids);
    QCOMPARE(TrackTableModel::dragMountPoint(albumMime.get()), source->device.mountPoint);
}

QTEST_MAIN(AlbumGridTest)
#include "tst_albumgrid.moc"
