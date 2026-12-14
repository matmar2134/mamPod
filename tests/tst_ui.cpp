#include <QPainter>
#include <QStyleOptionViewItem>
// Smoke tests for the user interface, run without a screen
// (QT_QPA_PLATFORM=offscreen). Uses fake iPods only.

#include "FakeIpod.h"

#include "device/DeviceSession.h"
#include "library/AcoustIdLookup.h"
#include "library/LibraryDatabase.h"
#include "library/LibrarySession.h"

#include "app/MainWindow.h"
#include "app/NowPlayingBar.h"
#include "app/AlbumCategoryPage.h"
#include "app/AlbumDetailWidget.h"
#include <QElapsedTimer>
#include "app/DeviceSummaryPage.h"
#include "app/PlaylistSidebar.h"
#include "app/SmartPlaylistDialog.h"
#include "app/AlbumInfoDialog.h"
#include "app/ArtworkDialog.h"
#include "app/IdentifySongsDialog.h"
#include "app/Preferences.h"
#include "app/SyncDialogs.h"
#include "app/TrackTableView.h"
#include "device/ChangeSet.h"
#include "device/DeviceWatcher.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"
#include "media/CpuInfo.h"
#include "media/TagReader.h"

#include <taglib/id3v2tag.h>
#include <taglib/mpegfile.h>
#include <taglib/unsynchronizedlyricsframe.h>

#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QScrollArea>
#include <QToolButton>
#include <QComboBox>
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QMimeData>
#include <QUrl>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QScopeGuard>
#include <QSettings>
#include <QScopeGuard>
#include <QStackedWidget>
#include <QTabBar>
#include <QMenu>
#include <QMenuBar>
#include <QScreen>
#include <QSet>
#include <QSpinBox>
#include <QSlider>
#include <QStatusBar>
#include <QTableView>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QToolButton>
#include <QScrollBar>
#include <QtTest>

#include <cmath>

using namespace mampod;

class UiTest : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void libraryOrganizationDefaultsOff();
    void previewsLibraryOrganizationBeforeMoving();
    void playbackQueue();
    void playbackQueuePopup();
    void readsEmbeddedLyrics();
    void playButtonFollowsAccent();
    void playbackControlsAndPlaylist();
    void browseNavigation();
    void trackMenuNavigation_data();
    void trackMenuNavigation();
    void browseLargeLibrary();
    void browseSettingsRoundTrip();
    void opensFolderAndShowsSongs();
    void librarySourcesAndCopy();
    void syncSettingsRoundTrip();
    void syncPreviewCountsAndSpace();
    void syncsWithFakeIpod();
    void sortsNaturallyAndFilters();
    void removesDuplicateFromSortedPlaylist();
    void renamesIpodFromDeviceMenu();
    void summaryOffersVoiceOverForShuffle();
    void editsTableCellsAndReopens();
    void keepsSelectionAndRatesWithStars();
    void blocksTableEditsForReadOnlySnapshot();
    void dragShowsASmallLabel();
    void themeKeepsCheckboxesReadable();
    void themeContrast();
    void preferencesPreviewAndKeys();
    void menuAvailabilityAndAbout();
    void smartPlaylistEditorRoundTrip();
    void smartPlaylistEditorChecksName();
    void artworkDialogOffersFolderCovers();
    void albumInfoDialogReviewsChanges();
    void albumLookupCanRetryAndCancel_data();
    void albumLookupCanRetryAndCancel();
    void artworkFromMainWindowAppliesAndReopens();
    void albumLookupsApplyToIpodAndLibrary();
    void artworkReportsTimeoutAndOffline();
    void albumLookupEmptyLibrary();

private:
    QTemporaryDir m_tmp;
};

void UiTest::libraryOrganizationDefaultsOff() {
    QVERIFY(!QSettings().contains(QStringLiteral("library/organize")));
    QVERIFY(!Preferences{}.organizeLibrary);
    QVERIFY(!Preferences::load().organizeLibrary);
}

void UiTest::previewsLibraryOrganizationBeforeMoving() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QByteArray previousData = qgetenv("MAMPOD_DATA_DIR");
    qputenv("MAMPOD_DATA_DIR", tmp.path().toUtf8());
    const auto restore = qScopeGuard([&] { qputenv("MAMPOD_DATA_DIR", previousData); });
    const QString root = tmp.filePath(QStringLiteral("music"));
    QVERIFY(QDir().mkpath(root));
    const QString source = root + QStringLiteral("/original.mp3");
    const QString target = root + QStringLiteral("/Artist/Album/Song.mp3");
    QString error;
    const QStringList audioArgs = {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                  QStringLiteral("sine=duration=1"), QStringLiteral("-metadata"),
                                  QStringLiteral("title=Song"), QStringLiteral("-metadata"),
                                  QStringLiteral("artist=Artist"), QStringLiteral("-metadata"),
                                  QStringLiteral("album=Album")};
    QVERIFY2(test::makeAudio(source, audioArgs, &error), qPrintable(error));
    {
        LibraryDatabase db;
        QVERIFY2(db.open(LibrarySession::defaultPath(), &error), qPrintable(error));
        QVERIFY(db.addFolder(root, &error));
    }
    MainWindow window;
    window.show();
    QAction* action = nullptr;
    for (QMenu* menu : window.menuBar()->findChildren<QMenu*>()) {
        for (QAction* candidate : menu->actions()) {
            if (candidate->text() == QStringLiteral(u"Organize Library…")) action = candidate;
        }
    }
    QVERIFY(action);
    QTRY_VERIFY(action->isEnabled());

    bool confirm = false;
    int previews = 0;
    int summaries = 0;
    bool sawPaths = false;
    bool movedBeforeConfirmation = false;
    QTimer respond;
    connect(&respond, &QTimer::timeout, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog || dialog->windowTitle() != QStringLiteral("Organize Library")) return;
        if (auto* summary = qobject_cast<QMessageBox*>(dialog)) {
            ++summaries;
            summary->accept();
        } else {
            ++previews;
            const auto* list = dialog->findChild<QPlainTextEdit*>();
            sawPaths = list && list->toPlainText().contains(QDir::toNativeSeparators(source)) &&
                       list->toPlainText().contains(QDir::toNativeSeparators(target));
            movedBeforeConfirmation |= !QFile::exists(source) || QFile::exists(target);
            confirm ? dialog->accept() : dialog->reject();
        }
    });
    respond.start(20);
    action->trigger();
    QTRY_COMPARE(previews, 1);
    QVERIFY(sawPaths);
    QVERIFY(!movedBeforeConfirmation);
    QVERIFY(QFile::exists(source));
    QVERIFY(!QFile::exists(target));
    QTRY_VERIFY(action->isEnabled());
    confirm = true;
    action->trigger();
    QTRY_COMPARE(summaries, 1);
    QCOMPARE(previews, 2);
    QVERIFY(sawPaths);
    QVERIFY(!movedBeforeConfirmation);
    QVERIFY(!QFile::exists(source));
    QVERIFY(QFile::exists(target));
}

void UiTest::initTestCase() {
    QVERIFY(m_tmp.isValid());
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("data")).toUtf8());
    // Never pick up real iPods that happen to be connected.
    qputenv("MAMPOD_NO_DEVICE_WATCH", "1");
    QCoreApplication::setOrganizationName(QStringLiteral("mamPod tests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_tmp.filePath(QStringLiteral("settings")));
    QSettings().setValue(QStringLiteral("confirmedWrites"), true);
    QSettings().setValue(QStringLiteral("updates/automatic"), false);
    BrowseSettings browse;
    auto options = browse.options();
    options.startView = BrowseStartView::Songs;
    options.deviceSummary = false;
    browse.setOptions(options);
    qRegisterMetaType<SnapshotPtr>();
    qRegisterMetaType<ChangeSet>();
    qRegisterMetaType<ChangeResult>();
    qRegisterMetaType<RebuildPlan>();
    qRegisterMetaType<LibraryScanResult>();
    qRegisterMetaType<SyncSettings>();
    qRegisterMetaType<SyncPlan>();
    qRegisterMetaType<SyncJob>();
    qRegisterMetaType<QList<SyncLink>>();
    qRegisterMetaType<QList<SyncPlaylistLink>>();
}

void UiTest::browseNavigation() {
    const auto restore = qScopeGuard([] {
        QSettings().remove(QStringLiteral("browse"));
        BrowseSettings settings;
        auto options = settings.options();
        options.startView = BrowseStartView::Songs;
        options.deviceSummary = false;
        settings.setOptions(options);
    });
    QSettings().remove(QStringLiteral("browse"));
    const QString dir = m_tmp.filePath(QStringLiteral("browse-ipod"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 2, &error), qPrintable(error));

    MainWindow window;
    window.show();
    auto* sidebar = window.findChild<PlaylistSidebar*>();
    auto* stack = window.findChild<QStackedWidget*>(QStringLiteral("browseStack"));
    auto* tabs = window.findChild<QTabBar*>(QStringLiteral("browseSwitcher"));
    QVERIFY(sidebar && stack && tabs);
    QTRY_COMPARE(sidebar->currentItem() ? sidebar->currentItem()->text() : QString(), QStringLiteral("Albums"));
    const QStringList libraryRows = {QStringLiteral("LIBRARY"), QStringLiteral("Recently Added"),
                                     QStringLiteral("Artists"), QStringLiteral("Albums"), QStringLiteral("Songs"),
                                     QStringLiteral("Genres"), QStringLiteral("PLAYLISTS")};
    QStringList rows;
    for (int i = 0; i < sidebar->count(); ++i) rows << sidebar->item(i)->text();
    QCOMPARE(rows, libraryRows);
    QVERIFY(!sidebar->item(0)->flags().testFlag(Qt::ItemIsSelectable));
    QVERIFY(qobject_cast<AlbumGridView*>(stack->currentWidget()));

    const auto click = [sidebar](const QString& name) {
        const auto items = sidebar->findItems(name, Qt::MatchExactly);
        if (items.isEmpty()) return false;
        sidebar->scrollToItem(items.first());
        QTest::mouseClick(sidebar->viewport(), Qt::LeftButton, Qt::NoModifier,
                          sidebar->visualItemRect(items.first()).center());
        return true;
    };
    QVERIFY(click(QStringLiteral("Artists")));
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("artistsPage"));
    QVERIFY(click(QStringLiteral("Genres")));
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("genresPage"));
    QVERIFY(click(QStringLiteral("Recently Added")));
    QVERIFY(stack->currentWidget()->findChild<AlbumGridView*>());
    QVERIFY(click(QStringLiteral("Artists")));

    const auto findAction = [&window](const QString& text) -> QAction* {
        for (auto* action : window.findChildren<QAction*>())
            if (action->isCheckable() && action->text() == text) return action;
        return nullptr;
    };
    auto* artists = findAction(QStringLiteral("Artists"));
    QVERIFY(artists);
    artists->trigger();
    QVERIFY(sidebar->findItems(QStringLiteral("Artists"), Qt::MatchExactly).isEmpty());
    QVERIFY(qobject_cast<QTableView*>(stack->currentWidget()));

    auto* switcher = findAction(QStringLiteral("Switcher"));
    QVERIFY(switcher);
    switcher->trigger();
    QVERIFY(sidebar->findItems(QStringLiteral("Albums"), Qt::MatchExactly).isEmpty());
    QVERIFY(tabs->isVisible());
    for (int i = 0; i < tabs->count(); ++i)
        if (tabs->tabText(i) == QStringLiteral("Albums")) tabs->setCurrentIndex(i);
    QVERIFY(qobject_cast<AlbumGridView*>(stack->currentWidget()));

    auto* sidebarMode = findAction(QStringLiteral("Sidebar"));
    QVERIFY(sidebarMode);
    sidebarMode->trigger();
    window.openPath(dir);
    QTRY_VERIFY(qobject_cast<DeviceSummaryPage*>(stack->currentWidget()));
    const auto device = sidebar->findItems(QStringLiteral("Test iPod"), Qt::MatchExactly);
    QCOMPARE(device.size(), 1);
    const int deviceRow = sidebar->row(device.first());
    QCOMPARE(sidebar->item(deviceRow - 1)->text(), QStringLiteral("DEVICES"));
    QCOMPARE(sidebar->item(deviceRow + 1)->text().trimmed(), QStringLiteral("Albums"));
    QCOMPARE(sidebar->item(deviceRow + 2)->text().trimmed(), QStringLiteral("Songs"));
    QVERIFY(sidebar->item(deviceRow + 1)->data(PlaylistSidebar::DeviceChildRole).toBool());
    QVERIFY(!device.first()->data(PlaylistSidebar::DeviceChildRole).toBool());
    QStyleOptionViewItem option;
    option.initFrom(sidebar);
    option.widget = sidebar;
    option.rect = QRect(0, 0, 200, 28);
    const auto iconStart = [&](int row) {
        QImage image(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        sidebar->itemDelegate()->paint(&painter, option, sidebar->model()->index(row, 0));
        painter.end();
        for (int x = 0; x < 55; ++x)
            for (int y = 0; y < image.height(); ++y)
                if (image.pixel(x, y) != image.pixel(0, y)) return x;
        return -1;
    };
    QVERIFY(iconStart(deviceRow) >= 0);
    QVERIFY(iconStart(deviceRow + 1) >= iconStart(deviceRow) + 12);
    sidebar->setCurrentRow(deviceRow + 1);
    auto* deviceGrid = qobject_cast<AlbumGridView*>(stack->currentWidget());
    QVERIFY(deviceGrid);
    auto coverDevice = std::make_shared<IpodSnapshot>(*window.m_deviceSnapshot);
    coverDevice->tracks.first().hasArtwork = true;
    coverDevice->tracks.first().missing = false;
    coverDevice->tracks.first().album = QStringLiteral("Device cover test");
    QSignalSpy covers(window.m_session, &DeviceSession::coversReady);
    window.showSnapshot(coverDevice);
    QTRY_VERIFY(!covers.isEmpty());
    const auto images = covers.first().at(0).value<QHash<quint64, QImage>>();
    QVERIFY(images.contains(coverDevice->tracks.first().id));
    sidebar->setCurrentRow(sidebar->row(sidebar->findItems(QStringLiteral("Test iPod"), Qt::MatchExactly).first()) + 2);
    QVERIFY(qobject_cast<QTableView*>(stack->currentWidget()));
    QVERIFY(click(QStringLiteral("Test iPod")));
    QVERIFY(qobject_cast<DeviceSummaryPage*>(stack->currentWidget()));
}

void UiTest::trackMenuNavigation_data() {
    QTest::addColumn<bool>("library");
    QTest::newRow("library with inline albums") << true;
    QTest::newRow("iPod with separate album pages") << false;
}

void UiTest::trackMenuNavigation() {
    QFETCH(bool, library);
    const auto restore = qScopeGuard([previous = BrowseSettings().options(), source = QSettings().value("source")] {
        BrowseSettings().setOptions(previous);
        if (source.isValid()) QSettings().setValue("source", source);
        else QSettings().remove("source");
    });
    BrowseSettings settings;
    auto options = settings.options();
    options.albumOpen = library ? AlbumOpenMode::BelowRow : AlbumOpenMode::Page;
    options.navigation = library ? BrowseNavigation::Sidebar : BrowseNavigation::Switcher;
    settings.setOptions(options);
    MainWindow window;
    window.resize(980, 650);
    window.show();
    QTRY_VERIFY(window.m_librarySnapshot);

    auto snapshot = std::make_shared<IpodSnapshot>();
    if (library) snapshot->device = window.m_librarySnapshot->device;
    else {
        snapshot->device.mountPoint = m_tmp.filePath(QStringLiteral("navigation-ipod"));
        snapshot->device.name = QStringLiteral("Navigation iPod");
    }
    Track target;
    target.id = 101;
    target.title = QStringLiteral("Find this song");
    target.artist = QStringLiteral("Guest Artist");
    target.album = QStringLiteral("Shared Title");
    target.genre = QStringLiteral("Test Genre");
    target.compilation = true;
    target.localPath = m_tmp.filePath(QStringLiteral("compilation/first.mp3"));
    Track companion = target;
    companion.id = 102;
    companion.title = QStringLiteral("Another song");
    companion.artist = QStringLiteral("Another Artist");
    companion.localPath = m_tmp.filePath(QStringLiteral("compilation/second.mp3"));
    Track other = target;
    other.id = 103;
    other.title = QStringLiteral("Other compilation");
    other.localPath = m_tmp.filePath(QStringLiteral("other-compilation/first.mp3"));
    Track otherArtist = target;
    otherArtist.id = 104;
    otherArtist.title = QStringLiteral("Studio version");
    otherArtist.albumArtist = QStringLiteral("Another Album Artist");
    otherArtist.compilation = false;
    snapshot->tracks = {target, companion, other, otherArtist};
    Playlist master{1, QStringLiteral("Songs"), Playlist::Kind::Master, {0, 1, 2, 3}};
    for (int i = 0; i < 36; ++i) {
        Track filler;
        filler.id = 200 + i;
        filler.artist = QStringLiteral("A Band");
        filler.album = QStringLiteral("Album %1").arg(i);
        master.trackIndexes.append(snapshot->tracks.size());
        snapshot->tracks.append(filler);
    }
    snapshot->playlists = {master, Playlist{2, QStringLiteral("Navigation playlist"), Playlist::Kind::Normal, {0, 1, 2}}};
    window.showSnapshot(snapshot, !library);
    if (library) {
        auto device = std::make_shared<IpodSnapshot>();
        device->device.mountPoint = m_tmp.filePath(QStringLiteral("other-navigation-ipod"));
        device->device.name = QStringLiteral("Other iPod");
        device->playlists = {Playlist{1, QStringLiteral("Songs"), Playlist::Kind::Master, {}}};
        window.showSnapshot(device);
    }
    const auto selectPlaylist = [&] {
        const auto items = window.m_playlists->findItems(QStringLiteral("Navigation playlist"), Qt::MatchExactly);
        QVERIFY(!items.isEmpty());
        window.m_playlists->setCurrentItem(items.first());
        QVERIFY(window.songsViewActive());
    };
    const auto tableRow = [&](const QString& title) {
        for (int i = 0; i < window.m_proxy->rowCount(); ++i) {
            if (window.m_proxy->index(i, TrackTableModel::Title).data().toString() == title) return i;
        }
        return -1;
    };
    const auto chooseFromMenu = [](QWidget* widget, const QPoint& pos, const QString& name, bool activate) {
        int enabled = -1;
        QTimer::singleShot(0, qApp, [&] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            for (auto* action : menu->actions()) {
                if (action->text() != name) continue;
                enabled = action->isEnabled();
                if (activate && enabled) action->trigger();
                break;
            }
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, widget->mapToGlobal(pos));
        QApplication::sendEvent(widget, &event);
        return enabled;
    };
    const QString albumAction = QStringLiteral("Go to Album");
    const QString artistAction = QStringLiteral("Go to Artist");
    auto* table = window.m_table;
    selectPlaylist();
    int row = tableRow(target.title);
    QVERIFY(row >= 0);
    table->selectRow(row);
    table->selectionModel()->select(window.m_proxy->index(tableRow(other.title), 0),
                                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QCOMPARE(chooseFromMenu(table->viewport(), table->visualRect(window.m_proxy->index(row, 0)).center(),
                            albumAction, false), 0);
    table->selectionModel()->select(window.m_proxy->index(tableRow(other.title), 0),
                                    QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
    table->selectionModel()->select(window.m_proxy->index(tableRow(companion.title), 0),
                                    QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QCOMPARE(chooseFromMenu(table->viewport(), table->visualRect(window.m_proxy->index(row, 0)).center(),
                            albumAction, false), 1);

    window.m_search->setText(target.title);
    QCOMPARE(window.m_proxy->rowCount(), 1);
    QCOMPARE(chooseFromMenu(table->viewport(), table->visualRect(window.m_proxy->index(0, 0)).center(),
                            albumAction, true), 1);
    QTRY_VERIFY(qobject_cast<AlbumGridView*>(window.m_browseStack->currentWidget()));
    auto* grid = qobject_cast<AlbumGridView*>(window.m_browseStack->currentWidget());
    auto* detail = grid->findChild<AlbumDetailWidget*>();
    QVERIFY(detail->isVisible());
    const auto albumTracks = detail->selectedTrackIds();
    QCOMPARE(QSet<quint64>(albumTracks.begin(), albumTracks.end()), (QSet<quint64>{target.id, companion.id}));
    QVERIFY(window.m_search->text().isEmpty());
    QCOMPARE(grid->findChild<QPushButton*>(QStringLiteral("backToAlbums"))->isVisible(), !library);
    if (library) QVERIFY(grid->findChild<QAbstractScrollArea*>(QStringLiteral("albumGrid"))->verticalScrollBar()->value() > 0);

    selectPlaylist();
    row = tableRow(target.title);
    QCOMPARE(chooseFromMenu(table->viewport(), table->visualRect(window.m_proxy->index(row, 0)).center(),
                            artistAction, true), 1);
    QTRY_COMPARE(window.m_browseStack->currentWidget()->objectName(), QStringLiteral("artistsPage"));
    auto* artists = window.m_browseStack->currentWidget();
    auto* artistList = artists->findChild<QListWidget*>(QString(), Qt::FindDirectChildrenOnly);
    QVERIFY(artistList->currentItem()->text().startsWith(target.artist));

    for (auto view : {BrowseView::Artists, BrowseView::Genres}) {
        QVERIFY(window.selectSourceBrowseView(library, view));
        auto* page = window.m_browseStack->currentWidget();
        if (view == BrowseView::Genres) {
            auto* genres = page->findChild<QListWidget*>(QString(), Qt::FindDirectChildrenOnly);
            genres->setCurrentItem(genres->findItems(target.genre, Qt::MatchStartsWith).first());
        }
        QListWidget* tracks = nullptr;
        for (auto* detail : page->findChildren<AlbumDetailWidget*>()) {
            if (detail->selectedTrackIds().contains(target.id))
                tracks = detail->findChild<QListWidget*>(QStringLiteral("albumTracks"));
        }
        QVERIFY(tracks);
        QCOMPARE(chooseFromMenu(tracks->viewport(), tracks->visualItemRect(tracks->item(0)).center(),
                                albumAction, true), 1);
        QTRY_COMPARE(window.m_browseStack->currentWidget(), grid);
    }

    window.m_player->playQueue({otherArtist}, 0, snapshot->device.mountPoint);
    QVERIFY(window.selectSourceBrowseView(!library, BrowseView::Songs));
    auto* card = window.m_player->infoCard();
    QCOMPARE(chooseFromMenu(card, card->rect().center(), albumAction, true), 1);
    QTRY_COMPARE(window.m_browseStack->currentWidget(), grid);
    QCOMPARE(grid->selectedTrackIds(), QList<quint64>{otherArtist.id});
}

void UiTest::playButtonFollowsAccent() {
    const QPalette original = QApplication::palette();
    const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
    NowPlayingBar bar;
    bar.resize(800, 60);
    bar.show();
    QVERIFY(QTest::qWaitForWindowExposed(&bar));
    auto* play = bar.findChild<QToolButton*>(QStringLiteral("playButton"));
    QVERIFY(play);
    // Queue a song so the button is enabled; disabled uses another colour.
    Track song;
    song.id = 1;
    song.title = QStringLiteral("Song");
    song.localPath = m_tmp.filePath(QStringLiteral("not-a-real-song.mp3"));
    bar.playQueue({song}, 0, QString());
    QTRY_VERIFY(play->isEnabled());
    AlbumDetailWidget panel(nullptr);
    panel.show();
    auto* albumPlay = panel.findChild<QPushButton*>(QStringLiteral("playAlbum"));
    QVERIFY(albumPlay);
    // A point inside the round button, clear of the glyph.
    const auto fill = [play] { return play->grab().toImage().pixelColor(6, play->height() / 2); };

    for (const QColor accent : {QColor(0xd9, 0x4f, 0xa8), QColor(0x2f, 0x80, 0xed)}) {
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Highlight, accent);
        QApplication::setPalette(palette);
        QTRY_VERIFY2(qAbs(fill().hue() - accent.hue()) < 12,
                     qPrintable(fill().name() + QStringLiteral(" vs ") + accent.name()));
        QTRY_COMPARE(albumPlay->grab().toImage().pixelColor(4, albumPlay->height() / 2).rgb(), accent.rgb());
    }
}

void UiTest::playbackQueue() {
    QVector<Track> tracks(5);
    for (int i = 0; i < tracks.size(); ++i) tracks[i].id = i + 1;

    PlaybackQueue queue;
    queue.start(tracks, 0, {});
    queue.setShuffle(true);
    QCOMPARE(queue.current()->track.id, quint64(1));
    QSet<quint64> heard{1};
    for (int i = 1; i < tracks.size(); ++i) {
        QVERIFY(queue.advance());
        QVERIFY(!heard.contains(queue.current()->track.id));
        heard.insert(queue.current()->track.id);
    }
    QVERIFY(!queue.advance());
    QCOMPARE(heard.size(), tracks.size());

    queue.start(tracks, 2, {});
    queue.setShuffle(false);
    QCOMPARE(queue.remaining(), QVector<int>({3, 4}));
    queue.removeSource(0);
    QCOMPARE(queue.remaining(), QVector<int>({4}));
    queue.setShuffle(true);
    QVERIFY(!queue.remaining().contains(3));
    queue.setShuffle(false);
    QCOMPARE(queue.remaining(), QVector<int>({4}));
    queue.enqueue({tracks[0], tracks[1]}, QStringLiteral("device"), false);
    queue.enqueue({tracks[3], tracks[2]}, {}, true);
    queue.removeQueued(1);
    QVERIFY(queue.advance());
    QCOMPARE(queue.current()->track.id, quint64(4));
    QVERIFY(queue.advance());
    QCOMPARE(queue.current()->track.id, quint64(1));
    QCOMPARE(queue.current()->mountPoint, QStringLiteral("device"));
    QVERIFY(queue.back());
    QCOMPARE(queue.current()->track.id, quint64(4));
    queue.clearUpNext();
    QVERIFY(queue.advance());
    QCOMPARE(queue.current()->track.id, quint64(1));
    QVERIFY(queue.advance());
    QCOMPARE(queue.current()->track.id, quint64(5));
    QVERIFY(!queue.advance());

    queue.setRepeat(PlaybackQueue::Repeat::All);
    QVERIFY(queue.advance(true));
    QCOMPARE(queue.current()->track.id, quint64(1));
    queue.setRepeat(PlaybackQueue::Repeat::One);
    QVERIFY(queue.advance(true));
    QCOMPARE(queue.current()->track.id, quint64(1));
    QVERIFY(queue.advance());
    QCOMPARE(queue.current()->track.id, quint64(2));
}

void UiTest::playbackQueuePopup() {
    QSettings().remove(QStringLiteral("player"));
    const auto restore = qScopeGuard([] { QSettings().remove(QStringLiteral("player")); });
    QWidget window;
    window.resize(700, 600);
    NowPlayingBar bar(&window);
    bar.move(0, 540);
    window.show();
    QVector<Track> tracks(4);
    for (int i = 0; i < tracks.size(); ++i) {
        tracks[i].id = i + 1;
        tracks[i].title = QStringLiteral("Song %1").arg(i + 1);
        tracks[i].missing = true;
    }
    bar.playQueue({tracks[0], tracks[1]}, 0, {});
    bar.enqueue({tracks[2], tracks[3]}, {}, false);
    auto* button = bar.findChild<QToolButton*>(QStringLiteral("playbackQueueButton"));
    QVERIFY(button);
    button->click();
    auto* tabs = bar.findChild<QTabWidget*>(QStringLiteral("playbackQueueTabs"));
    auto* next = bar.findChild<QListWidget*>(QStringLiteral("upNextList"));
    auto* history = bar.findChild<QListWidget*>(QStringLiteral("playbackHistoryList"));
    QVERIFY(tabs && next && history);
    QCOMPARE(tabs->count(), 3);
    QCOMPARE(tabs->tabText(0), QStringLiteral("Up Next"));
    QCOMPARE(tabs->tabText(1), QStringLiteral("History"));
    QCOMPARE(tabs->tabText(2), QStringLiteral("Lyrics"));
    QCOMPARE(next->count(), 3);
    QCOMPARE(next->item(0)->text(), tracks[2].title);
    QCOMPARE(next->item(1)->text(), tracks[3].title);
    QCOMPARE(next->item(2)->text(), tracks[1].title);
    bar.next();
    QCOMPARE(next->count(), 2);
    QCOMPARE(next->item(0)->text(), tracks[3].title);
    tabs->setCurrentIndex(1);
    QCOMPARE(history->count(), 1);
    QCOMPARE(history->item(0)->text(), tracks[0].title);
    tabs->window()->hide();
    button->click();
    QCOMPARE(tabs->currentIndex(), 1);
}

void UiTest::readsEmbeddedLyrics() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("lyrics.mp3"));
    QString error;
    QVERIFY2(test::makeAudio(path, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                   QStringLiteral("sine=frequency=440:duration=0.2")}, &error), qPrintable(error));
    QCOMPARE(TagReader::readLyrics(path), QString());
    {
#ifdef _WIN32
        TagLib::MPEG::File file(reinterpret_cast<const wchar_t*>(path.utf16()), false);
#else
        TagLib::MPEG::File file(QFile::encodeName(path).constData(), false);
#endif
        QVERIFY(file.isValid());
        auto* frame = new TagLib::ID3v2::UnsynchronizedLyricsFrame(TagLib::String::UTF8);
        frame->setDescription("Test lyrics");
        frame->setText("First line\nSecond line");
        file.ID3v2Tag(true)->addFrame(frame);
        QVERIFY(file.save());
    }
    QCOMPARE(TagReader::readLyrics(path), QStringLiteral("First line\nSecond line"));
}

void UiTest::playbackControlsAndPlaylist() {
    QSettings().remove(QStringLiteral("player"));
    const auto restore = qScopeGuard([] { QSettings().remove(QStringLiteral("player")); });
    MainWindow window;
    window.show();
    QTRY_VERIFY(window.m_librarySnapshot);
    auto snapshot = std::make_shared<IpodSnapshot>();
    snapshot->device = window.m_librarySnapshot->device;
    snapshot->tracks.resize(2);
    for (int i = 0; i < snapshot->tracks.size(); ++i) {
        auto& track = snapshot->tracks[i];
        track.id = i + 100;
        track.title = QStringLiteral("Track %1").arg(i);
        track.lengthMs = 90000;
        track.missing = true;
    }
    snapshot->playlists = {
        Playlist{1, QStringLiteral("Songs"), Playlist::Kind::Master, {0, 1}},
        Playlist{2, QStringLiteral("Listening"), Playlist::Kind::Normal, {1, 0}}
    };
    window.showSnapshot(snapshot);
    const auto matches = window.m_playlists->findItems(QStringLiteral("Listening"), Qt::MatchContains);
    QCOMPARE(matches.size(), 1);
    window.m_playlists->setCurrentItem(matches.first());
    QVERIFY(window.m_playlistHeader->isVisible());
    QCOMPARE(window.m_playlistCount->text(), QStringLiteral("2 songs, 3 min"));

    auto* controls = window.findChild<QMenu*>(QStringLiteral("playbackControlsMenu"));
    QVERIFY(controls);
    const auto action = [controls](const QString& name) -> QAction* {
        for (auto* action : controls->actions())
            if (action->text() == name) return action;
        return nullptr;
    };
    auto* play = action(QStringLiteral("Play"));
    auto* stop = action(QStringLiteral("Stop"));
    auto* next = action(QStringLiteral("Next"));
    auto* previous = action(QStringLiteral("Previous"));
    auto* reveal = action(QStringLiteral("Go to Current Song"));
    auto* recent = action(QStringLiteral("Play Recent"));
    auto* repeat = action(QStringLiteral("Repeat"));
    auto* louder = action(QStringLiteral("Increase Volume"));
    auto* quieter = action(QStringLiteral("Decrease Volume"));
    auto* shuffle = window.findChild<QAction*>(QStringLiteral("shufflePlaybackAction"));
    QVERIFY(play && stop && next && previous && reveal && recent && repeat && louder && quieter && shuffle);
    for (auto* idle : {play, stop, next, previous, reveal, recent}) QVERIFY(!idle->isEnabled());
    QCOMPARE(play->shortcut(), QKeySequence(Qt::Key_Space));
    QCOMPARE(reveal->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_L));
    QSlider* volume = nullptr;
    for (auto* slider : window.m_player->findChildren<QSlider*>())
        if (slider->toolTip() == QStringLiteral("Volume")) volume = slider;
    QVERIFY(volume);
    louder->trigger();
    QCOMPARE(volume->value(), 90);
    louder->trigger();
    louder->trigger();
    QCOMPARE(volume->value(), 100);
    quieter->trigger();
    QCOMPARE(volume->value(), 90);

    shuffle->trigger();
    QVERIFY(window.m_player->shuffled());
    QVERIFY(shuffle->isChecked());
    const auto repeatActions = repeat->menu()->actions();
    QCOMPARE(repeatActions.size(), 3);
    QVERIFY(repeatActions.at(0)->isChecked());
    repeatActions.at(1)->trigger();
    QCOMPARE(window.m_player->repeat(), PlaybackQueue::Repeat::All);
    window.m_player->cycleRepeat();
    QCOMPARE(window.m_player->repeat(), PlaybackQueue::Repeat::One);
    QVERIFY(!repeatActions.at(1)->isChecked());
    QVERIFY(repeatActions.at(2)->isChecked());
    window.m_search->setFocus();
    QTest::keyClick(window.m_search, Qt::Key_Space);
    QCOMPARE(window.m_search->text(), QStringLiteral(" "));
    window.m_search->clear();

    QTest::mouseClick(window.m_playlistPlay, Qt::LeftButton);
    QCOMPARE(window.m_player->currentTrackId(), quint64(101));
    for (auto* active : {stop, next, previous, reveal}) QVERIFY(active->isEnabled());
    window.m_search->setText(QStringLiteral("No match"));
    reveal->trigger();
    QCOMPARE(window.selectedTracks().size(), 1);
    QCOMPARE(window.selectedTracks().first().id, quint64(101));
    next->trigger();
    QVERIFY(recent->isEnabled());
    QCOMPARE(recent->menu()->actions().first()->text(), QStringLiteral("Track 0"));
    QCOMPARE(recent->menu()->actions().at(1)->text(), QStringLiteral("Track 1"));
    recent->menu()->actions().at(1)->trigger();
    QCOMPARE(window.m_player->currentTrackId(), quint64(101));
    window.m_table->selectRow(0);
    QStringList actions;
    QTimer::singleShot(0, qApp, [&actions] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            for (auto* action : menu->actions()) actions.append(action->text());
            menu->close();
        }
    });
    window.showTrackMenuAt(window.m_table->mapToGlobal(QPoint(20, 20)));
    QVERIFY(actions.contains(QStringLiteral("Play Next")));
    QVERIFY(actions.contains(QStringLiteral("Add to Up Next")));
    stop->trigger();
    for (auto* idle : {stop, next, previous, reveal}) QVERIFY(!idle->isEnabled());
    QVERIFY(recent->isEnabled());

    NowPlayingBar restored;
    QVERIFY(restored.shuffled());
    QCOMPARE(restored.repeat(), PlaybackQueue::Repeat::One);
    QCOMPARE(restored.currentTrackId(), quint64(0));
}

void UiTest::browseLargeLibrary() {
    MainWindow window;
    window.resize(1000, 720);
    window.show();
    QTRY_VERIFY(window.m_librarySnapshot);
    auto snapshot = std::make_shared<IpodSnapshot>();
    snapshot->device = window.m_librarySnapshot->device;
    Playlist all;
    all.kind = Playlist::Kind::Master;
    all.name = QStringLiteral("Songs");
    for (int i = 0; i < 15000; ++i) {
        Track track;
        track.id = i + 1;
        track.album = QStringLiteral("Album %1").arg(i / 10, 4, 10, u'0');
        track.artist = QStringLiteral("Artist %1").arg(i / 100);
        track.genre = i < 500 ? QStringLiteral("Jazz") : i < 510 ? QStringLiteral("Psychedelic; Pop") : QStringLiteral("Rock");
        track.title = QStringLiteral("Song %1").arg(i);
        track.localPath = QStringLiteral("C:/music/song%1.mp3").arg(i);
        all.trackIndexes.append(i);
        snapshot->tracks.append(track);
    }
    snapshot->playlists.append(all);

    window.showSnapshot(snapshot);
    QElapsedTimer timer;
    timer.start();
    window.showBrowseView(BrowseView::Albums, false);
    QVERIFY2(timer.elapsed() < 300, qPrintable(QString::number(timer.elapsed())));
    auto* grid = qobject_cast<AlbumGridView*>(window.m_browseStack->currentWidget());
    QVERIFY(grid);
    auto* tiles = grid->findChild<QWidget*>(QStringLiteral("albumTiles"));
    QVERIFY(tiles);

    window.m_search->setText(QStringLiteral("Album 0001"));
    QTest::mouseClick(tiles, Qt::LeftButton, {}, QPoint(20, 20));
    QCOMPARE(grid->selectedTrackIds().size(), 10);
    QCOMPARE(grid->selectedTrackIds().first(), quint64(11));
    QCOMPARE(window.ids(window.selectedTracks()), grid->selectedTrackIds());
    QVERIFY(window.m_editAction->isEnabled());
    QVERIFY(window.m_deleteAction->isEnabled());

    const auto menuActions = [](auto open) {
        QStringList actions;
        QTimer::singleShot(0, qApp, [&actions] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (auto* action : menu->actions()) actions.append(action->text());
                menu->close();
            }
        });
        open();
        return actions;
    };
    const auto albumActions = menuActions([&] {
        Q_EMIT grid->contextMenuRequested(grid->selectedTrackIds(), tiles->mapToGlobal(QPoint(20, 20)));
    });
    QVERIFY(!albumActions.isEmpty());
    window.m_search->clear();
    window.showBrowseView(BrowseView::Songs, false);
    auto* table = window.findChild<TrackTableView*>();
    QVERIFY(table);
    table->selectRow(0);
    const auto songActions = menuActions([&] {
        Q_EMIT table->customContextMenuRequested(table->visualRect(table->model()->index(0, 0)).center());
    });
    QCOMPARE(songActions, albumActions);

    QSignalSpy rebuilt(grid, &AlbumGridView::selectionChanged);
    timer.restart();
    window.showBrowseView(BrowseView::Albums, false);
    QVERIFY(timer.elapsed() < 300);
    QVERIFY(rebuilt.isEmpty());

    auto settings = window.m_browseSettings.options();
    const auto restore = qScopeGuard([&] { window.m_browseSettings.setOptions(settings); });
    auto updated = settings;
    updated.albumOpen = AlbumOpenMode::Page;
    updated.coverSize = 240;
    window.m_browseSettings.setOptions(updated);
    auto* back = grid->findChild<QPushButton*>(QStringLiteral("backToAlbums"));
    QVERIFY(back && back->isVisible());

    window.m_search->setText(QStringLiteral("no album matches"));
    QVERIFY(grid->selectedTrackIds().isEmpty());
    QVERIFY(!window.m_editAction->isEnabled());
    window.showBrowseView(BrowseView::Genres, false);
    auto* category = qobject_cast<AlbumCategoryPage*>(window.m_browseStack->currentWidget());
    QVERIFY(category);
    auto* categories = category->findChild<QListWidget*>();
    QCOMPARE(categories->count(), 0);
    window.m_search->setText(QStringLiteral("Jazz"));
    QCOMPARE(categories->count(), 1);
    const auto panels = category->findChildren<AlbumDetailWidget*>();
    QVERIFY(!panels.isEmpty() && panels.size() < 50);

    // A lone album keeps its natural height instead of stretching down the pane.
    window.resize(1600, 1000);
    // "Psychedelic; Pop" files the album under both genres.
    window.m_search->setText(QStringLiteral("Pop"));
    QCOMPARE(categories->count(), 1);
    QCOMPARE(categories->item(0)->text(), QStringLiteral("Pop (1)"));
    window.m_search->setText(QStringLiteral("Psychedelic"));
    QCOMPARE(categories->count(), 1);
    QCOMPARE(categories->item(0)->text(), QStringLiteral("Psychedelic (1)"));
    auto* scroll = category->findChild<QScrollArea*>();
    QVERIFY(scroll);
    const auto lone = category->findChildren<AlbumDetailWidget*>();
    QCOMPARE(lone.size(), 1);
    QTRY_VERIFY(lone.first()->width() > 0);
    QTRY_VERIFY(qAbs(lone.first()->height() - lone.first()->heightForWidth(lone.first()->width())) <= 4);
    QVERIFY(lone.first()->height() < scroll->viewport()->height() - 100);
}

void UiTest::browseSettingsRoundTrip() {
    const auto restore = qScopeGuard([] {
        QSettings().remove(QStringLiteral("browse"));
        BrowseSettings settings;
        auto options = settings.options();
        options.startView = BrowseStartView::Songs;
        options.deviceSummary = false;
        settings.setOptions(options);
    });
    QSettings().remove(QStringLiteral("browse"));
    BrowseSettings settings;
    QCOMPARE(settings.options(), BrowseSettings::Options{});
    QCOMPARE(settings.initialView(), BrowseView::Albums);
    QCOMPARE(settings.options().coverSize, 170);
    QCOMPARE(settings.options().navigation, BrowseNavigation::Sidebar);
    QCOMPARE(settings.options().albumOpen, AlbumOpenMode::BelowRow);
    QCOMPARE(settings.options().albumSort, AlbumSort::Artist);
    QVERIFY(settings.options().deviceSummary);
    for (const BrowseView view : libraryBrowseViews) QVERIFY(settings.options().visible(view));
    auto options = settings.options();
    options.setVisible(BrowseView::Artists, false);
    options.setVisible(BrowseView::Songs, false);
    options.navigation = BrowseNavigation::Switcher;
    options.albumOpen = AlbumOpenMode::Page;
    options.startView = BrowseStartView::LastUsed;
    options.coverSize = 215;
    options.albumSort = AlbumSort::Year;
    options.deviceSummary = false;
    QSignalSpy changed(&settings, &BrowseSettings::changed);
    settings.setOptions(options);
    QCOMPARE(changed.size(), 1);
    settings.rememberView(BrowseView::Genres);
    const BrowseSettings reloaded;
    QCOMPARE(reloaded.options(), options);
    QCOMPARE(reloaded.initialView(), BrowseView::Genres);
    QVERIFY(reloaded.options().visible(BrowseView::Songs));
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
    QCOMPARE(sidebar->currentItem()->text(), QStringLiteral("Songs"));
    const int libraryRow = sidebar->currentRow();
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
    QVERIFY(drop(libraryRow, &files));
    QTRY_COMPARE(table->model()->rowCount(), 1);
    const QModelIndex title = table->model()->index(0, TrackTableModel::Title);
    QCOMPARE(title.data().toString(), QStringLiteral("Library song"));
    QVERIFY(table->model()->setData(title, QStringLiteral("Edited library song"), Qt::EditRole));
    QTRY_COMPARE(table->model()->index(0, TrackTableModel::Title).data().toString(),
                 QStringLiteral("Edited library song"));

    auto* identify = window.findChild<QAction*>(QStringLiteral("identifyBySound"));
    QVERIFY(identify);
    table->selectRow(0);
    QCOMPARE(identify->isEnabled(), !AcoustIdLookup::configuredClientKey().isEmpty());
    if (identify->isEnabled()) {
        // A release build can review a cached suggestion without a network request.
        const QFileInfo file(audio);
        const QByteArray fingerprint("cached-suggestion");
        {
            LibraryDatabase db;
            QVERIFY2(db.open(LibrarySession::defaultPath(), &error), qPrintable(error));
            QVERIFY(db.saveSoundLookup({fingerprint, R"({"status":"ok","results":[]})",
                                       R"({"title":"Identified library song","artist":"Artist","trackNumber":4})"}));
            QVERIFY(db.linkSoundLookup(audio, file.size(), file.lastModified().toMSecsSinceEpoch(), fingerprint));
        }
        QTimer review;
        bool uncheckedByDefault = false;
        bool tagsUnchangedBeforeApply = false;
        connect(&review, &QTimer::timeout, &window, [&] {
            auto* dialog = qobject_cast<IdentifySongsDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            auto* row = dialog->findChild<QTreeWidget*>()->topLevelItem(0);
            if (row->text(1) != QStringLiteral("Identified library song")) return;
            auto* apply = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply);
            if (row->checkState(0) != Qt::Checked) {
                uncheckedByDefault = !apply->isEnabled();
                AudioTags tags;
                tagsUnchangedBeforeApply = TagReader::read(audio, &tags) && tags.title == QStringLiteral("Edited library song");
                row->setCheckState(0, Qt::Checked);
            }
            if (!apply->isEnabled()) return;
            review.stop();
            apply->click();
        });
        QTimer timeout;
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, &window, [] {
            if (auto* dialog = qobject_cast<IdentifySongsDialog*>(QApplication::activeModalWidget())) dialog->reject();
        });
        review.start(20);
        timeout.start(5000);
        identify->trigger();
        timeout.stop();
        review.stop();
        QVERIFY(uncheckedByDefault);
        QVERIFY(tagsUnchangedBeforeApply);
        QTRY_COMPARE(table->model()->index(0, TrackTableModel::Title).data().toString(),
                     QStringLiteral("Identified library song"));
        AudioTags identified;
        QVERIFY2(TagReader::read(audio, &identified, &error), qPrintable(error));
        QCOMPARE(identified.title, QStringLiteral("Identified library song"));
        QCOMPARE(identified.trackNumber, 4);
    }

    window.openPath(dir);
    QTRY_COMPARE(table->model()->rowCount(), 2);
    const int ipodRow = sidebar->currentRow();
    QVERIFY(ipodRow > 0);
    sidebar->setCurrentRow(libraryRow);
    QCOMPARE(table->model()->rowCount(), 1);
    const std::unique_ptr<QMimeData> tracks(table->model()->mimeData({table->model()->index(0, 0)}));
    QVERIFY(drop(ipodRow, tracks.get()));
    sidebar->setCurrentRow(ipodRow);
    QTRY_COMPARE_WITH_TIMEOUT(table->model()->rowCount(), 3, 30000);  // copying is slow on CI
    sidebar->setCurrentRow(libraryRow);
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

void UiTest::syncSettingsRoundTrip() {
    IpodSnapshot library;
    library.playlists.append(Playlist{7, QStringLiteral("Favorites"), Playlist::Kind::Normal, {}});
    Track song;
    song.artist = QStringLiteral("Artist");
    song.albumArtist = QStringLiteral("Album artist");
    song.album = QStringLiteral("Album");
    song.genre = QStringLiteral("Rock");
    library.tracks.append(song);

    SyncSettingsDialog defaults(QStringLiteral("Test iPod"), library, {});
    QCOMPARE(defaults.settings(), SyncSettings{});
    QVERIFY(!defaults.findChild<QLineEdit*>()->isEnabled());
    QVERIFY(!defaults.findChild<QCheckBox*>()->isEnabled());

    SyncSettings expected;
    expected.mode = SyncMode::Selected;
    expected.playlists = {7};
    expected.artists = {song.albumArtist};
    expected.albums = {SyncSettings::albumKey(song.albumArtist, song.album)};
    expected.genres = {song.genre};
    expected.removeUnknown = true;
    expected.syncOnConnect = true;
    SyncSettingsDialog dialog(QStringLiteral("Test iPod"), library, expected);
    dialog.show();
    QCOMPARE(dialog.settings(), expected);
    auto* tabs = dialog.findChild<QTabWidget*>();
    QCOMPARE(tabs->count(), 4);
    auto* playlists = qobject_cast<QListWidget*>(tabs->widget(0));
    QVERIFY(playlists);
    auto* filter = dialog.findChild<QLineEdit*>();
    filter->setText(QStringLiteral("no matching choices"));
    QVERIFY(playlists->item(0)->isHidden());
    QCOMPARE(dialog.settings(), expected);
    filter->clear();
    QVERIFY(!playlists->item(0)->isHidden());
    playlists->item(0)->setCheckState(Qt::Unchecked);
    expected.playlists.clear();
    auto* onConnect = dialog.findChild<QCheckBox*>(QStringLiteral("syncOnConnect"));
    QVERIFY(onConnect && onConnect->isChecked());
    onConnect->click();
    expected.syncOnConnect = false;
    auto* convert = dialog.findChild<QCheckBox*>(QStringLiteral("convertLosslessToAac"));
    auto* bitrate = dialog.findChild<QComboBox*>(QStringLiteral("losslessAacBitrate"));
    QVERIFY(convert && convert->isEnabled() && !convert->isChecked());
    QVERIFY(bitrate && !bitrate->isEnabled());
    QCOMPARE(bitrate->currentData().toInt(), 256);
    convert->click();
    QVERIFY(bitrate->isEnabled());
    bitrate->setCurrentIndex(bitrate->findData(192));
    expected.convertLosslessToAac = true;
    expected.losslessAacBitrateKbps = 192;
    QCOMPARE(dialog.settings(), expected);
}

void UiTest::syncPreviewCountsAndSpace() {
    IpodSnapshot library, ipod;
    Track song;
    song.title = QStringLiteral("Library song");
    song.id = 1;
    library.tracks.append(song);
    song.id = 2;
    song.title = QStringLiteral("iPod song");
    ipod.tracks.append(song);

    SyncPlan plan;
    plan.add = {1};
    plan.adopt = {{2, 1}};
    plan.updateFiles = {{2, 1}};
    plan.updateInfo = {TrackEdit{{2}, {}, {}, false}};
    plan.updateStats = {TrackEdit{{2}, {{TrackField::Rating, 3}}, {}, false}};
    plan.remove = {2};
    plan.removeUnknown = {2};
    plan.keptUnknownIds = {2};
    plan.keepUnknown = 1;
    plan.missing = {1};
    plan.playlists = {{SyncPlaylistChange::Kind::Adopt, {10, 11}, QStringLiteral("Favorites"), {1}}};
    plan.bytesToAdd = 100;
    plan.bytesToRemove = 20;
    plan.freeBytes = 79;

    SyncPreviewDialog dialog(library, ipod, plan);
    auto* tree = dialog.findChild<QTreeWidget*>();
    QVERIFY(tree);
    const QStringList headings{
        QStringLiteral("Not from your library — will be removed (1)"),
        QStringLiteral("To add (1)"),
        QStringLiteral("Already on the iPod — won't be copied again (1)"),
        QStringLiteral("Changed files to replace (1)"),
        QStringLiteral("Song info updates (1)"),
        QStringLiteral("Play counts and ratings to update (1)"),
        QStringLiteral("To remove (1)"),
        QStringLiteral("Kept (not from your library) (1)"),
        QStringLiteral("Missing files (skipped) (1)"),
        QStringLiteral("Playlists (1)"),
    };
    QCOMPARE(tree->topLevelItemCount(), headings.size());
    for (int i = 0; i < headings.size(); ++i) {
        QCOMPARE(tree->topLevelItem(i)->text(0), headings.at(i));
        QCOMPARE(tree->topLevelItem(i)->childCount(), 1);
    }
    QCOMPARE(tree->topLevelItem(0)->child(0)->text(0), QStringLiteral("iPod song"));
    QCOMPARE(tree->topLevelItem(1)->child(0)->text(0), QStringLiteral("Library song"));
    QCOMPARE(tree->topLevelItem(headings.size() - 1)->child(0)->text(0),
             QStringLiteral("Use the iPod's playlist Favorites"));
    const auto syncButton = [](const SyncPreviewDialog& preview) -> QAbstractButton* {
        auto* buttons = preview.findChild<QDialogButtonBox*>();
        for (auto* button : buttons->buttons()) {
            if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole) return button;
        }
        return nullptr;
    };
    QVERIFY(syncButton(dialog) && !syncButton(dialog)->isEnabled());
    // The list doesn't start with focus (its outline looks like a selection).
    QVERIFY(dialog.focusWidget() != tree);
    ++plan.freeBytes;
    SyncPreviewDialog fits(library, ipod, plan);
    QVERIFY(syncButton(fits) && syncButton(fits)->isEnabled());

    plan.conversionUpdates.insert(1, true);
    plan.addAsAac = {1};
    plan.updateInfo.front().fields.insert(TrackField::SoundCheck, 1000u);
    plan.conversionBytesSaved = 512 * 1024;
    SyncPreviewDialog converts(library, ipod, plan);
    const auto* formatRow = converts.findChild<QTreeWidget*>()->topLevelItem(2);
    QCOMPARE(formatRow->text(0), QStringLiteral("Will be converted to AAC (1)"));
    auto* formatTree = converts.findChild<QTreeWidget*>();
    QCOMPARE(formatTree->topLevelItem(1)->text(0), QStringLiteral("To add as AAC (1)"));
    QCOMPARE(formatTree->topLevelItem(3)->text(0), QStringLiteral("Song info updates (1)"));
    QCOMPARE(formatRow->child(0)->text(0), QStringLiteral("Library song"));
    QVERIFY(formatRow->isExpanded());
    bool showsSavedSpace = false;
    for (auto* label : converts.findChildren<QLabel*>())
        showsSavedSpace |= label->text().startsWith(QStringLiteral("Format changes save about "));
    QVERIFY(showsSavedSpace);
    QVERIFY(!converts.findChild<QProgressBar*>());

    plan.conversionBytesSaved = -plan.bytesNeeded();
    SyncPreviewDialog noDuplicateEstimate(library, ipod, plan);
    for (auto* label : noDuplicateEstimate.findChildren<QLabel*>())
        QVERIFY(!label->text().startsWith(QStringLiteral("Format changes need about ")));

    // The safety margin and files held during replacement count for the fit
    // check, but the summary shows the real change.
    plan.conversionBytesSaved = 0;
    plan.bytesToAdd = 2 * 1024 * 1024;
    plan.bytesToRemove = 1024 * 1024;
    plan.peakBytesNeeded = 64 * 1024 * 1024;
    plan.freeBytes = 32 * 1024 * 1024;
    SyncPreviewDialog margin(library, ipod, plan);
    QStringList texts;
    for (auto* label : margin.findChildren<QLabel*>()) texts << label->text();
    const QString all = texts.join(QStringLiteral(" | "));
    QVERIFY2(all.contains(QStringLiteral("About 1.00 MiB needed")), qPrintable(all));
    QVERIFY2(all.contains(QStringLiteral("while songs are replaced, it needs about 64.00 MiB free")), qPrintable(all));
    QVERIFY(syncButton(margin) && !syncButton(margin)->isEnabled());
}

void UiTest::syncsWithFakeIpod() {
    if (test::ffmpeg().isEmpty()) QSKIP("ffmpeg is needed to generate the test audio");
    const QByteArray previousData = qgetenv("MAMPOD_DATA_DIR");
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("sync-data")).toUtf8());
    const auto restoreData = qScopeGuard([previousData] { qputenv("MAMPOD_DATA_DIR", previousData); });
    const QString dir = m_tmp.filePath(QStringLiteral("sync-ipod"));
    const QString audio = m_tmp.filePath(QStringLiteral("sync-song.mp3"));
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 2, &error), qPrintable(error));
    QVERIFY2(test::makeAudio(audio, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                    QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"),
                                    QStringLiteral("libmp3lame"), QStringLiteral("-metadata"),
                                    QStringLiteral("title=Sync test song")}, &error),
             qPrintable(error));
    {
        LibrarySession seed;
        QSignalSpy changes(&seed, &LibrarySession::changesApplied);
        seed.open();
        ChangeSet add;
        add.addFiles = {audio};
        seed.applyChanges(add, QStringLiteral("Seed test library"));
        QCOMPARE(changes.size(), 1);
        QVERIFY(qvariant_cast<ChangeResult>(changes.first().first()).ok);
    }

    MainWindow window;
    window.show();
    auto* table = window.findChild<QTableView*>();
    const auto findAction = [&window](const QString& title) {
        for (auto* action : window.findChildren<QAction*>()) {
            if (QString(action->text()).remove(u'&') == title) return action;
        }
        return static_cast<QAction*>(nullptr);
    };
    auto* sync = findAction(QStringLiteral("Sync iPod…"));
    auto* settings = findAction(QStringLiteral("Sync Settings…"));
    QVERIFY(table && sync && settings);
    QVERIFY(!sync->isEnabled());
    auto* analyze = findAction(QStringLiteral("Analyze Volume…"));
    QVERIFY(analyze);
    QTRY_VERIFY(analyze->isEnabled());
    analyze->trigger();
    auto* progress = window.findChild<QProgressDialog*>();
    QVERIFY(progress);
    QCOMPARE(progress->labelText(), QStringLiteral("Analyzing volume…"));
    QTRY_VERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("Measured the volume of 1 song.")));
    QTRY_VERIFY(analyze->isEnabled());
    analyze->trigger();
    QTRY_VERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("No songs need volume analysis.")));
    QSignalSpy connectionPlan(window.m_library, &LibrarySession::syncPlanned);
    window.openPath(dir);
    QTRY_VERIFY(!connectionPlan.isEmpty());
    QVERIFY(!connectionPlan.first().first().value<SyncSettings>().syncOnConnect);
    QTRY_VERIFY(sync->isEnabled());
    QVERIFY(window.statusBar()->currentMessage() != QStringLiteral("Preparing to sync…"));
    QCOMPARE(table->model()->rowCount(), 2);

    enum Step { SetMode, OnConnect, TestCancel, Confirm, CheckAgain, Idle };
    Step step = SetMode;
    SyncMode originalMode = SyncMode::Selected;
    QString added, unchanged, summaryAdds, summaryRemoves;
    QTimer dialogs;
    dialogs.setInterval(10);
    connect(&dialogs, &QTimer::timeout, &window, [&] {
        auto* modal = QApplication::activeModalWidget();
        if (auto* dialog = qobject_cast<SyncSettingsDialog*>(modal); dialog && step == SetMode) {
            originalMode = dialog->settings().mode;
            dialog->findChild<QCheckBox*>(QStringLiteral("syncOnConnect"))->setChecked(true);
            for (auto* radio : dialog->findChildren<QRadioButton*>()) {
                if (radio->text() == QStringLiteral("Everything")) radio->click();
            }
            step = Idle;
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        } else if (auto* preview = qobject_cast<SyncPreviewDialog*>(modal);
                   preview && (step == TestCancel || step == Confirm)) {
            added = preview->findChild<QTreeWidget*>()->topLevelItem(0)->text(0);
            const bool confirm = step == Confirm;
            step = Idle;
            auto* buttons = preview->findChild<QDialogButtonBox*>();
            if (confirm) {
                for (auto* button : buttons->buttons()) {
                    if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole) button->click();
                }
            } else {
                buttons->button(QDialogButtonBox::Cancel)->click();
            }
        } else if (auto* summary = qobject_cast<SyncSummaryDialog*>(modal); summary && step == OnConnect) {
            summaryAdds = summary->findChild<QLabel*>(QStringLiteral("syncAddCount"))->text();
            summaryRemoves = summary->findChild<QLabel*>(QStringLiteral("syncRemoveCount"))->text();
            for (auto* button : summary->findChild<QDialogButtonBox*>()->buttons()) {
                if (button->text() == QStringLiteral("Review…")) {
                    step = TestCancel;
                    button->click();
                    return;
                }
            }
        } else if (auto* message = qobject_cast<QMessageBox*>(modal)) {
            if (step == CheckAgain) unchanged = message->text();
            step = Idle;
            message->done(QMessageBox::Ok);
        }
    });
    dialogs.start();
    settings->trigger();
    QTRY_COMPARE(step, Idle);
    QCOMPARE(originalMode, SyncMode::Manual);
    step = OnConnect;
    window.openPath(dir);
    QTRY_COMPARE(step, Idle);
    QCOMPARE(summaryAdds, QStringLiteral("1"));
    QCOMPARE(summaryRemoves, QStringLiteral("0"));
    QCOMPARE(added, QStringLiteral("To add (1)"));
    QCOMPARE(table->model()->rowCount(), 2);
    step = Confirm;
    sync->trigger();
    QTRY_COMPARE(step, Idle);
    QTRY_COMPARE(table->model()->rowCount(), 3);
    QTRY_VERIFY(sync->isEnabled());
    step = CheckAgain;
    sync->trigger();
    QTRY_COMPARE(step, Idle);
    QCOMPARE(unchanged, QStringLiteral("The iPod is already in sync."));

    DeviceSession device;
    SnapshotPtr ipod;
    connect(&device, &DeviceSession::opened, [&ipod](const SnapshotPtr& snapshot) { ipod = snapshot; });
    device.open(dir);
    QVERIFY(ipod);
    quint64 trackId = 0;
    for (const Track& track : ipod->tracks) {
        if (track.title == QStringLiteral("Sync test song")) trackId = track.id;
    }
    QVERIFY(trackId);
    ChangeSet stats;
    stats.edits.append({{trackId}, {{TrackField::PlayCount, 12}, {TrackField::SkipCount, 2}}, {}, false});
    QSignalSpy applied(&device, &DeviceSession::changesApplied);
    device.applyChanges(stats, QStringLiteral("Simulate iPod plays"));
    QCOMPARE(applied.size(), 1);
    QVERIFY(qvariant_cast<ChangeResult>(applied.first().first()).ok);
    window.openPath(dir);
    QTRY_VERIFY(window.statusBar()->currentMessage().endsWith(QStringLiteral("12 plays, 2 skips, 0 ratings")));
}

void UiTest::removesDuplicateFromSortedPlaylist() {
    const QString dir = m_tmp.filePath(QStringLiteral("sorted-playlist-removal"));
    const QString name = QStringLiteral("Repeated Songs");
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 4, &error), qPrintable(error));
    {
        DeviceSession device;
        QSignalSpy opened(&device, &DeviceSession::opened);
        device.open(dir);
        QCOMPARE(opened.size(), 1);
        const auto snapshot = opened.first().first().value<SnapshotPtr>();
        QHash<QString, quint64> ids;
        for (const Track& track : snapshot->tracks) ids.insert(track.title, track.id);

        ChangeSet set;
        set.playlists = {{PlaylistChange::Kind::Create, 0, name,
                          {ids.value(QStringLiteral("Song 4")), ids.value(QStringLiteral("Song 2")),
                           ids.value(QStringLiteral("Song 3")), ids.value(QStringLiteral("Song 2")),
                           ids.value(QStringLiteral("Song 1"))}}};
        QSignalSpy applied(&device, &DeviceSession::changesApplied);
        device.applyChanges(set, QStringLiteral("Seed playlist"));
        QCOMPARE(applied.size(), 1);
        QVERIFY(applied.first().first().value<ChangeResult>().ok);
    }

    MainWindow window;
    window.show();
    window.openPath(dir);
    QTRY_COMPARE(window.m_playlists->findItems(name, Qt::MatchExactly).size(), 1);
    window.m_playlists->setCurrentItem(window.m_playlists->findItems(name, Qt::MatchExactly).first());
    auto* table = window.m_table;
    auto* proxy = window.m_proxy;
    table->sortByColumn(TrackTableModel::Title, Qt::AscendingOrder);
    QCOMPARE(proxy->rowCount(), 5);
    QCOMPARE(proxy->index(0, TrackTableModel::Title).data().toString(), QStringLiteral("Song 1"));

    window.m_search->setText(QStringLiteral("Song 2"));
    QCOMPARE(proxy->rowCount(), 2);
    auto* source = proxy->sourceModel();
    const QModelIndex selected = proxy->mapFromSource(source->index(3, TrackTableModel::Title));
    QVERIFY(selected.isValid());
    QVERIFY(selected.row() != 3);
    QCOMPARE(selected.data().toString(), QStringLiteral("Song 2"));
    table->selectRow(selected.row());
    QTRY_VERIFY(window.m_removeFromPlaylistAction->isEnabled());
    table->setFocus();
    QTest::keyClick(table, Qt::Key_Delete);

    QTRY_COMPARE(source->rowCount(), 4);
    QCOMPARE(proxy->rowCount(), 1);
    QStringList remaining;
    for (int row = 0; row < source->rowCount(); ++row)
        remaining << source->index(row, TrackTableModel::Title).data().toString();
    QCOMPARE(remaining, (QStringList{"Song 4", "Song 2", "Song 3", "Song 1"}));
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
    QVERIFY(rename);
    QTRY_VERIFY(rename->isEnabled());  // enabled once the iPod has finished loading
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
    // Songs show up before the window has finished opening the iPod; editing
    // turns on once it's no longer busy (slower when tests run in parallel).
    const auto editable = [&](int column) { return index(column).flags().testFlag(Qt::ItemIsEditable); };
    QTRY_VERIFY(editable(TrackTableModel::Title));
    table->setCurrentIndex(index(TrackTableModel::Title));
    const QVariant id = table->currentIndex().data(TrackTableModel::TrackIdRole);
    QTest::keyClick(table, Qt::Key_F2);
    auto* editor = table->findChild<QLineEdit*>();
    QVERIFY(editor);
    editor->setText(QStringLiteral("  Edited title  "));
    QTest::keyClick(editor, Qt::Key_Return);
    QTRY_COMPARE(index(TrackTableModel::Title).data().toString(), QStringLiteral("Edited title"));

    QTRY_VERIFY(editable(TrackTableModel::Rating));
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
        // Ratings can't be changed while the window is still opening the
        // iPod or saving the last change (slower when tests run in parallel).
        QTRY_VERIFY(model->index(r, TrackTableModel::Rating).flags().testFlag(Qt::ItemIsEditable));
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

void UiTest::smartPlaylistEditorRoundTrip() {
    // Every kind of rule comes back out of the editor exactly as it went in.
    const auto day = [](int y, int m, int d) { return QDate(y, m, d).startOfDay().toMSecsSinceEpoch(); };
    const auto dayEnd = [&](int y, int m, int d) { return day(y, m, d) + 24 * 3600 * 1000 - 1; };
    SmartRules rules;
    rules.matchAll = false;
    rules.rules = {
        {SmartField::Artist, SmartOp::Contains, QStringLiteral("Clipse")},
        {SmartField::Genre, SmartOp::IsNot, QStringLiteral("Podcast")},
        {SmartField::Rating, SmartOp::InRange, {}, 3, 5},
        {SmartField::PlayCount, SmartOp::GreaterThan, {}, 10},
        {SmartField::Year, SmartOp::InRange, {}, 1990, 1999},
        {SmartField::Time, SmartOp::LessThan, {}, 4 * 60 + 30},
        {SmartField::LastPlayed, SmartOp::InTheLast, {}, 2, 0, SmartUnit::Weeks},
        {SmartField::DateAdded, SmartOp::NotInTheLast, {}, 6, 0, SmartUnit::Months},
        {SmartField::DateAdded, SmartOp::LessThan, {}, day(2024, 1, 31)},
        {SmartField::LastSkipped, SmartOp::GreaterThan, {}, dayEnd(2025, 6, 1)},
        {SmartField::DateAdded, SmartOp::InRange, {}, day(2024, 1, 1), dayEnd(2024, 3, 31)},
        {SmartField::Compilation, SmartOp::Is, {}, 1},
        {SmartField::Compilation, SmartOp::Is, {}, 0},
        {SmartField::Playlist, SmartOp::IsNot, {}, 42},
        {SmartField::Kind, SmartOp::StartsWith, QStringLiteral("Apple Lossless")},
    };
    rules.limit = true;
    rules.limitType = SmartLimitType::Hours;
    rules.limitValue = 3;
    rules.limitSort = SmartLimitSort::LeastRecentlyPlayed;
    rules.liveUpdate = false;

    SmartPlaylistDialog dialog(QStringLiteral("Edit"), QStringLiteral("Mix"), rules,
                               {{7, QStringLiteral("bangers")}, {42, QStringLiteral("test1")}}, {}, nullptr);
    QCOMPARE(dialog.ruleCount(), static_cast<int>(rules.rules.size()));
    const SmartRules back = dialog.rules();
    QCOMPARE(back.rules.size(), rules.rules.size());
    for (qsizetype i = 0; i < rules.rules.size(); ++i) {
        const SmartRule& want = rules.rules[i];
        const SmartRule& got = back.rules[i];
        QVERIFY2(got == want, qPrintable(QStringLiteral("rule %1: field %2 op %3 value %4/%5 to %6/%7")
                                             .arg(i).arg(int(got.field)).arg(int(got.op)).arg(got.value)
                                             .arg(want.value).arg(got.to).arg(want.to)));
    }
    QVERIFY(back == rules);
    QCOMPARE(dialog.name(), QStringLiteral("Mix"));

    // An iPod stores "compilation is not Yes"; the editor shows it as "is No".
    SmartRules compilation;
    compilation.rules = {{SmartField::Compilation, SmartOp::IsNot, {}, 1}};
    SmartPlaylistDialog ipodRule(QStringLiteral("Edit"), QStringLiteral("C"), compilation, {}, {}, nullptr);
    QCOMPARE(ipodRule.rules().rules.front(), (SmartRule{SmartField::Compilation, SmartOp::Is, {}, 0}));

    // With a library to preview, the dialog counts the matching songs.
    QCOMPARE(dialog.matchingSongs(), -1);
    auto library = std::make_shared<IpodSnapshot>();
    for (int i = 0; i < 4; ++i) {
        Track t;
        t.id = i + 1;
        t.artist = i < 3 ? QStringLiteral("Clipse") : QStringLiteral("Other");
        t.title = QStringLiteral("Song %1").arg(i);
        library->tracks << t;
    }
    SmartRules clipse;
    clipse.rules = {{SmartField::Artist, SmartOp::Is, QStringLiteral("clipse")}};
    SmartPlaylistDialog preview(QStringLiteral("New"), QStringLiteral("P"), clipse, {}, {}, nullptr);
    preview.setPreviewLibrary(library);
    QCOMPARE(preview.matchingSongs(), 3);

    // Removing a rule removes exactly that one.
    auto* second = dialog.rowAt(1);
    QVERIFY(second);
    dialog.removeRule(second);
    QCOMPARE(dialog.rules().rules.size(), rules.rules.size() - 1);
    QCOMPARE(dialog.rules().rules[1], rules.rules[2]);
}

void UiTest::smartPlaylistEditorChecksName() {
    // A new smart playlist can't take another playlist's name.
    SmartPlaylistDialog dialog(QStringLiteral("New"), QStringLiteral("BANGERS"), SmartRules{}, {},
                               {QStringLiteral("bangers")}, nullptr);
    QCOMPARE(dialog.ruleCount(), 1);  // an empty playlist starts with one rule to fill in
    QTimer::singleShot(0, [] {
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (auto* box = qobject_cast<QMessageBox*>(w)) box->accept();
        }
    });
    dialog.accept();
    QCOMPARE(dialog.result(), int(QDialog::Rejected));
    QCOMPARE(dialog.name(), QStringLiteral("BANGERS (2)"));
}

void UiTest::themeKeepsCheckboxesReadable() {
    const QPalette before = QApplication::palette();
    const auto restore = qScopeGuard([&before] { QApplication::setPalette(before); });
    Preferences prefs;
    prefs.theme = ThemeMode::System;
    prefs.accent.clear();
    prefs.applyTheme();
    QVERIFY(QApplication::palette().isBrushSet(QPalette::Active, QPalette::Base));
    QVERIFY(QApplication::palette().color(QPalette::Base) != QApplication::palette().color(QPalette::Accent));
}

void UiTest::themeContrast() {
    const auto restore = qScopeGuard([] { Preferences::load().applyTheme(); });
    const auto luminance = [](const QColor& color) {
        const auto linear = [](int channel) {
            const double value = channel / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.red()) + 0.7152 * linear(color.green()) + 0.0722 * linear(color.blue());
    };
    const auto contrast = [&luminance](const QColor& foreground, const QColor& background) {
        const double a = luminance(foreground);
        const double b = luminance(background);
        return (qMax(a, b) + 0.05) / (qMin(a, b) + 0.05);
    };
    AlbumDetailWidget panel(nullptr);
    AlbumDetailWidget categoryPanel(nullptr, nullptr, true);
    Track song;
    song.id = 1;
    song.title = QStringLiteral("Representative track title");
    song.album = QStringLiteral("Album");
    song.artist = QStringLiteral("Artist");
    song.trackNumber = 1;
    song.lengthMs = 218000;
    IpodSnapshot source;
    source.tracks = {song};
    for (auto* widget : {&panel, &categoryPanel}) {
        widget->setAlbum(groupAlbums(source).first(), source, true);
        widget->resize(700, 300);
        widget->show();
    }

    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light}) {
        for (const auto& [name, accent] : Preferences::accentChoices()) {
            Preferences prefs;
            prefs.theme = mode;
            prefs.accent = accent.isValid() ? accent.name() : QString();
            prefs.applyTheme();
            QCoreApplication::processEvents();
            const auto palette = QApplication::palette();
            for (const auto group : {QPalette::Active, QPalette::Inactive}) {
                const auto check = [&](QPalette::ColorRole foreground, QPalette::ColorRole background, double minimum) {
                    const auto text = palette.color(group, foreground);
                    const auto surface = palette.color(group, background);
                    QVERIFY2(contrast(text, surface) >= minimum,
                             qPrintable(QStringLiteral("%1: %2 on %3").arg(name, text.name(), surface.name())));
                };
                check(QPalette::WindowText, QPalette::Window, 4.5);
                check(QPalette::Text, QPalette::Base, 4.5);
                check(QPalette::Text, QPalette::AlternateBase, 4.5);
                check(QPalette::ButtonText, QPalette::Button, 4.5);
                check(QPalette::HighlightedText, QPalette::Highlight, 4.5);
                check(QPalette::ToolTipText, QPalette::ToolTipBase, 4.5);
                check(QPalette::Link, QPalette::AlternateBase, 4.5);
                check(QPalette::PlaceholderText, QPalette::Base, 3.0);
                check(QPalette::PlaceholderText, QPalette::Window, 3.0);
                check(QPalette::PlaceholderText, QPalette::AlternateBase, 3.0);
            }
            for (const auto role : {QPalette::Base, QPalette::Window, QPalette::AlternateBase}) {
                const auto surface = palette.color(role);
                QCOMPARE(surface.red(), surface.green());
                QCOMPARE(surface.green(), surface.blue());
                QCOMPARE(surface.lightness() < 128, mode == ThemeMode::Dark);
            }
            for (auto* widget : {&panel, &categoryPanel}) {
                const auto surface = widget->panelColor();
                QCOMPARE(surface, palette.color(QPalette::AlternateBase));
                auto* artist = widget->findChild<QLabel*>(QStringLiteral("albumArtist"));
                QVERIFY(artist);
                QVERIFY(contrast(artist->palette().color(artist->foregroundRole()), surface) >= 4.5);
                auto* tracks = widget->findChild<QListWidget*>(QStringLiteral("albumTracks"));
                QVERIFY(tracks);
                const auto drawRow = [&](bool selected) {
                    QImage image(480, 36, QImage::Format_RGB32);
                    image.fill(surface);
                    QPainter painter(&image);
                    QStyleOptionViewItem option;
                    option.initFrom(tracks);
                    option.rect = image.rect();
                    option.state.setFlag(QStyle::State_Selected, selected);
                    tracks->itemDelegate()->paint(&painter, option, tracks->model()->index(0, 0));
                    painter.end();
                    return image;
                };
                const auto contains = [](const QImage& image, const QColor& color) {
                    for (int y = 0; y < image.height(); ++y) {
                        for (int x = 0; x < image.width(); ++x) {
                            if (image.pixelColor(x, y).rgb() == color.rgb()) return true;
                        }
                    }
                    return false;
                };
                const auto unselected = drawRow(false);
                QVERIFY(contains(unselected, palette.color(QPalette::Text)));
                QVERIFY(contains(unselected, palette.color(QPalette::PlaceholderText)));
                const auto selected = drawRow(true);
                // QColor::fromRgbF can hold more precision than the rendered pixel.
                QVERIFY(contains(selected, palette.color(QPalette::Highlight)));
                QVERIFY(contains(selected, palette.color(QPalette::HighlightedText)));
            }
        }
    }
}

void UiTest::preferencesPreviewAndKeys() {
    QSettings settings;
    const auto originalTheme = settings.value("ui/theme");
    const auto originalAccent = settings.value("ui/accent");
    const auto originalThreads = settings.value("add/conversionThreads");
    const auto restore = qScopeGuard([&] {
        settings.setValue("ui/theme", originalTheme);
        settings.setValue("ui/accent", originalAccent);
        settings.setValue("add/conversionThreads", originalThreads);
        Preferences::load().applyTheme();
    });
    settings.setValue("ui/theme", int(ThemeMode::Light));
    settings.setValue("ui/accent", "#2f7cf6");
    settings.setValue("add/conversionThreads", 1);
    Preferences::load().applyTheme();

    const QString path = m_tmp.filePath("music-" + QString(120, u'a') + "-folder");
    QVERIFY(QDir().mkpath(path));
    {
        LibrarySession seed;
        seed.open();
        seed.addFolder(path);
    }

    MainWindow window;
    window.show();
    QAction* preferences = nullptr;
    for (auto* action : window.findChildren<QAction*>()) {
        if (QString(action->text()).remove(u'&') == QStringLiteral("Preferences…")) preferences = action;
    }
    QVERIFY(preferences);
    preferences->trigger();
    auto* dialog = window.findChild<PreferencesDialog*>();
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->isVisible());
    QVERIFY(dialog->height() <= dialog->screen()->availableGeometry().height());
    auto* appearance = dialog->findChild<QWidget*>(QStringLiteral("appearanceSettings"));
    QVERIFY(appearance);
    const auto combos = appearance->findChildren<QComboBox*>();
    QCOMPARE(combos.size(), 2);
    auto* performance = dialog->findChild<QWidget*>(QStringLiteral("performanceSettings"));
    QVERIFY(performance);
    auto* form = performance->findChild<QFormLayout*>();
    QVERIFY(form);
    auto* threads = performance->findChild<QSpinBox*>();
    QVERIFY(threads);
    auto* label = qobject_cast<QLabel*>(form->labelForField(threads));
    QVERIFY(label);
    QCOMPARE(label->text(), QStringLiteral("Songs processed at once"));
    QCOMPARE(threads->text(), QStringLiteral("1 at a time"));
    QCOMPARE(dialog->preferences().addOptions.processingThreads, 1);
    threads->setValue(0);
    QCOMPARE(threads->text(), QStringLiteral("Automatic (%1)").arg(CpuInfo::effectiveProcessingThreads(0)));
    threads->setValue(1);
    auto* folders = dialog->findChild<QListWidget*>("libraryFolders");
    QVERIFY(folders);
    const QString displayPath = QDir::toNativeSeparators(path);
    QTRY_COMPARE(folders->findItems(displayPath, Qt::MatchExactly).size(), 1);
    const auto* folder = folders->findItems(displayPath, Qt::MatchExactly).constFirst();
    QCOMPARE(folder->toolTip(), displayPath);
    QVERIFY(folders->fontMetrics().horizontalAdvance(displayPath) > folders->viewport()->width());
    QCOMPARE(folders->textElideMode(), Qt::ElideMiddle);
    QCOMPARE(folders->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
    const auto verifyLayout = [dialog] {
        for (auto* label : dialog->findChildren<QLabel*>()) {
            if (!label->isVisible() || label->text().isEmpty()) continue;
            QVERIFY2(dialog->rect().contains(QRect(label->mapTo(dialog, QPoint()), label->size())),
                     qPrintable(label->text()));
            const int height = label->hasHeightForWidth()
                ? label->heightForWidth(label->width()) : label->sizeHint().height();
            QVERIFY2(label->height() >= height, qPrintable(label->text()));
        }
    };
    verifyLayout();
    combos.at(0)->setCurrentIndex(int(ThemeMode::Dark));
    combos.at(1)->setCurrentIndex(2);
    QCoreApplication::processEvents();
    QCOMPARE(QApplication::palette().color(QPalette::Highlight), QColor("#14a39a"));
    verifyLayout();
    QTest::keyClick(dialog, Qt::Key_Escape);
    QTRY_VERIFY(!window.findChild<PreferencesDialog*>());
    QCOMPARE(Preferences::load().theme, ThemeMode::Light);
    QCOMPARE(QApplication::palette().color(QPalette::Highlight), QColor("#2f7cf6"));

    preferences->trigger();
    dialog = window.findChild<PreferencesDialog*>();
    QVERIFY(dialog);
    appearance = dialog->findChild<QWidget*>(QStringLiteral("appearanceSettings"));
    QVERIFY(appearance);
    appearance->findChild<QComboBox*>()->setCurrentIndex(int(ThemeMode::Dark));
    auto* buttons = dialog->findChild<QDialogButtonBox*>();
    QVERIFY(buttons->button(QDialogButtonBox::Ok)->isDefault());
    QTest::keyClick(dialog, Qt::Key_Return);
    QTRY_VERIFY(!window.findChild<PreferencesDialog*>());
    QCOMPARE(Preferences::load().theme, ThemeMode::Dark);
}

void UiTest::menuAvailabilityAndAbout() {
    MainWindow window;
    window.show();
    const auto findAction = [&window](const QString& text) -> QAction* {
        for (auto* menu : window.menuBar()->actions()) {
            for (auto* action : menu->menu()->actions()) {
                if (QString(action->text()).remove(u'&') == text) return action;
            }
        }
        return nullptr;
    };
    auto* addLibrary = findAction(QStringLiteral("Add Folder to Library…"));
    auto* sync = findAction(QStringLiteral("Sync iPod…"));
    auto* songInfo = findAction(QStringLiteral("Song Info…"));
    auto* play = findAction(QStringLiteral("Play"));
    auto* identify = findAction(QStringLiteral("Identify by Sound…"));
    QVERIFY(addLibrary && sync && songInfo && play && identify);
    QCOMPARE(identify->isVisible(), !AcoustIdLookup::configuredClientKey().isEmpty());
    QVERIFY(!identify->isEnabled());
    if (!identify->isVisible()) QVERIFY(identify->toolTip().contains(QStringLiteral("not available in this build")));
    QVERIFY(!addLibrary->isEnabled());
    QVERIFY(!sync->isEnabled());
    QVERIFY(!songInfo->isEnabled());
    QTRY_VERIFY(addLibrary->isEnabled());
    auto* copyAll = findAction(QStringLiteral("Copy All Songs to Folder…"));
    QVERIFY(copyAll && !copyAll->isEnabled());
    QVERIFY(!play->isEnabled());

    const QString dir = m_tmp.filePath("read-only-ipod");
    QString error;
    QVERIFY2(test::createVideoIpod(dir, 2, &error), qPrintable(error));
    QVERIFY(QFile::remove(QDir(dir).filePath("iPod_Control/Device/SysInfo")));
    window.openPath(dir);
    auto* table = window.findChild<QTableView*>();
    QTRY_COMPARE(table->model()->rowCount(), 2);
    table->selectRow(0);
    QVERIFY(play->isEnabled());
    QVERIFY(!identify->isEnabled());
    QVERIFY(!songInfo->isEnabled());
    QVERIFY(!sync->isEnabled());
    auto* copy = findAction(QStringLiteral("Copy Selected Songs to Computer…"));
    QVERIFY(copy && copy->isEnabled());
    table->clearSelection();
    QVERIFY(!copy->isEnabled());

    const auto verifyMenus = [&] {
        QSet<QKeySequence> shortcuts;
        for (auto* entry : window.menuBar()->actions()) {
            QSet<QKeySequence> mnemonics;
            for (auto* action : entry->menu()->actions()) {
                if (action->isSeparator() || !action->isVisible()) continue;
                const auto mnemonic = QKeySequence::mnemonic(action->text());
                if (!mnemonic.isEmpty()) {
                    QVERIFY2(!mnemonics.contains(mnemonic), qPrintable(action->text()));
                    mnemonics.insert(mnemonic);
                }
                for (const auto& shortcut : action->shortcuts()) {
                    QVERIFY2(!shortcuts.contains(shortcut), qPrintable(action->text()));
                    shortcuts.insert(shortcut);
                }
            }
        }
    };
    verifyMenus();
    auto* about = findAction(QStringLiteral("About mamPod…"));
    QVERIFY(about);
    bool inspectedAbout = false;
    QTimer::singleShot(0, &window, [&window, &inspectedAbout] {
        auto* dialog = window.findChild<QMessageBox*>();
        QVERIFY(dialog);
        inspectedAbout = true;
        const auto close = qScopeGuard([dialog] { dialog->accept(); });
        QVERIFY(dialog->text().contains(QStringLiteral(MAMPOD_VERSION)));
        QVERIFY(dialog->text().contains("THIRD_PARTY_NOTICES.md"));
    });
    about->trigger();
    QVERIFY(inspectedAbout);
}

void UiTest::artworkDialogOffersFolderCovers() {
    // Two albums without artwork: one has a wide cover.jpg and a square
    // folder.jpg in its folder, one has only a small image. A third already
    // has artwork.
    const QString big = m_tmp.filePath(QStringLiteral("art/Big Album"));
    const QString small = m_tmp.filePath(QStringLiteral("art/Small Album"));
    QVERIFY(QDir().mkpath(big) && QDir().mkpath(small));
    QImage wide(1600, 1200, QImage::Format_RGB32);
    wide.fill(Qt::green);
    QVERIFY(wide.save(big + QStringLiteral("/Cover.JPG")));
    QImage cover(1600, 1600, QImage::Format_RGB32);
    cover.fill(Qt::red);
    QVERIFY(cover.save(big + QStringLiteral("/folder.jpg")));
    QImage tiny(200, 200, QImage::Format_RGB32);
    tiny.fill(Qt::blue);
    QVERIFY(tiny.save(small + QStringLiteral("/folder.png")));

    auto library = std::make_shared<IpodSnapshot>();
    library->device.isLibrary = true;
    library->device.canWrite = true;
    auto song = [&](quint64 id, const QString& folder, const QString& album, bool art) {
        Track t;
        t.id = id;
        t.title = QStringLiteral("Song %1").arg(id);
        t.artist = QStringLiteral("Artist");
        t.album = album;
        t.localPath = folder + QStringLiteral("/%1.mp3").arg(id);
        t.hasArtwork = art;
        library->tracks.append(t);
    };
    song(1, big, QStringLiteral("Big Album"), false);
    song(2, big, QStringLiteral("Big Album"), false);
    song(3, small, QStringLiteral("Small Album"), false);
    song(4, m_tmp.filePath(QStringLiteral("art/Done")), QStringLiteral("Done Album"), true);

    QSettings().setValue(QStringLiteral("artwork/searchOnline"), false);
    ArtworkDialog dialog(library, {});
    dialog.show();
    QCOMPARE(dialog.visibleAlbums(), 2);  // without artwork
    QTRY_VERIFY(!dialog.searching() && dialog.candidateCount(QStringLiteral("Big Album")) == 2);
    QCOMPARE(dialog.candidateCount(QStringLiteral("Small Album")), 1);

    // The sharp square cover is picked (and scaled down) over the wide one
    // that would otherwise come first; the blurry one isn't picked.
    auto choices = dialog.choices();
    QCOMPARE(choices.size(), 1);
    QCOMPARE(choices.front().album, QStringLiteral("Big Album"));
    QCOMPARE(choices.front().trackIds, (QList<quint64>{1, 2}));
    QCOMPARE(choices.front().image.size(), QSize(kArtworkMaxSide, kArtworkMaxSide));
    auto* apply = dialog.findChild<QDialogButtonBox*>()->buttons().front();
    QCOMPARE(apply->text(), QStringLiteral("Apply to 1 Album"));
    QTest::keyClick(dialog.findChild<QLineEdit*>(), Qt::Key_Return);
    QVERIFY(dialog.isVisible());

    const QString screenshots = qEnvironmentVariable("MAMPOD_QA_SCREENSHOTS");
    if (!screenshots.isEmpty())
        QVERIFY(dialog.grab().save(QDir(screenshots).filePath(QStringLiteral("artwork-candidates.png"))));

    // Picking the small one on purpose works; un-picking leaves an album alone.
    dialog.choose(QStringLiteral("Small Album"), 0);
    dialog.choose(QStringLiteral("Big Album"), -1);
    choices = dialog.choices();
    QCOMPARE(choices.size(), 1);
    QCOMPARE(choices.front().album, QStringLiteral("Small Album"));
    QCOMPARE(choices.front().image.size(), QSize(200, 200));

    dialog.setScope(ArtworkDialog::Scope::All);
    QCOMPARE(dialog.visibleAlbums(), 3);
    dialog.findChild<QLineEdit*>()->setText(QStringLiteral("done"));
    QTRY_COMPARE(dialog.visibleAlbums(), 1);
}

void UiTest::albumInfoDialogReviewsChanges() {
    auto library = std::make_shared<IpodSnapshot>();
    library->device.isLibrary = true;
    library->device.canWrite = true;
    auto song = [&](quint64 id, const QString& title, const QString& album, int number, int year, const QString& genre) {
        Track t;
        t.id = id;
        t.title = title;
        t.artist = QStringLiteral("Band");
        t.album = album;
        t.trackNumber = number;
        t.trackCount = number ? 3 : 0;
        t.year = year;
        t.genre = genre;
        t.localPath = m_tmp.filePath(QStringLiteral("info/%1/%2.mp3").arg(album).arg(id));
        library->tracks.append(t);
    };
    song(1, QStringLiteral("One"), QStringLiteral("Tea"), 0, 0, {});
    song(2, QStringLiteral("Two"), QStringLiteral("Tea"), 0, 0, {});
    song(3, QStringLiteral("Three (Album Version)"), QStringLiteral("Tea"), 0, 0, {});
    song(4, QStringLiteral("Done"), QStringLiteral("Complete"), 1, 2001, QStringLiteral("Pop"));

    auto release = [](const QString& title, const QString& country, const QStringList& tracks) {
        ReleaseInfo r;
        r.id = QStringLiteral("00000000-0000-0000-0000-%1").arg(qHash(title + country) % 1000000000000ULL, 12, 10, QChar('0'));
        r.title = title;
        r.artist = QStringLiteral("Band");
        r.year = 1999;
        r.country = country;
        r.format = QStringLiteral("CD");
        r.genre = QStringLiteral("Rock");
        r.discCount = 1;
        for (int i = 0; i < tracks.size(); ++i) r.tracks.append({1, i + 1, tracks[i], QStringLiteral("Band"), 0});
        return r;
    };
    const QStringList tea{QStringLiteral("One"), QStringLiteral("Two"), QStringLiteral("Three"), QStringLiteral("Bonus")};
    const QList<ReleaseInfo> releases{
        release(QStringLiteral("Tea"), QStringLiteral("GB"), tea),
        release(QStringLiteral("Tea"), QStringLiteral("DE"), tea),  // the same tags: shown once
        release(QStringLiteral("Tea"), QStringLiteral("JP"), tea + QStringList{QStringLiteral("Japan Bonus")}),
    };

    QSettings().setValue(QStringLiteral("albumInfo/replaceExisting"), false);
    AlbumInfoDialog dialog(library, {});
    dialog.setServiceUrl(QStringLiteral("http://127.0.0.1:9"));  // nothing listens: no real lookups
    dialog.show();
    QCOMPARE(dialog.visibleAlbums(), 1);  // only "Tea" is missing info
    QTRY_VERIFY(!dialog.searching());
    dialog.showReleases(QStringLiteral("Tea"), releases);
    QCOMPARE(dialog.releaseCount(QStringLiteral("Tea")), 2);
    QCOMPARE(dialog.changeCount(QStringLiteral("Tea")), 3);
    QCOMPARE(dialog.albumsToChange(), 1);  // every song matched: ticked

    auto* apply = dialog.findChild<QDialogButtonBox*>()->buttons().front();
    QTRY_VERIFY(apply->width() >= apply->sizeHint().width());
    const QString screenshots = qEnvironmentVariable("MAMPOD_QA_SCREENSHOTS");
    if (!screenshots.isEmpty())
        QVERIFY(dialog.grab().save(QDir(screenshots).filePath(QStringLiteral("album-info-review.png"))));

    // Only empty tags are filled in; the title keeps its suffix.
    auto edits = dialog.edits();
    QCOMPARE(edits.size(), 3);
    const TrackEdit& third = edits[2];
    QCOMPARE(third.trackIds, QList<quint64>{3});
    QCOMPARE(third.fields.value(TrackField::TrackNumber).toInt(), 3);
    QCOMPARE(third.fields.value(TrackField::TrackCount).toInt(), 4);
    QCOMPARE(third.fields.value(TrackField::Year).toInt(), 1999);
    QCOMPARE(third.fields.value(TrackField::Genre).toString(), QStringLiteral("Rock"));
    QCOMPARE(third.fields.value(TrackField::AlbumArtist).toString(), QStringLiteral("Band"));
    QVERIFY(!third.fields.contains(TrackField::Title));

    // Changes every song shares are listed once.
    QTreeWidget* tree = nullptr;
    for (auto* t : dialog.findChildren<QTreeWidget*>()) tree = t;
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("All 3 songs"));
    QCOMPARE(tree->topLevelItem(0)->childCount(), 4);  // album artist, year, genre, track count
    QCOMPARE(tree->topLevelItem(1)->childCount(), 1);  // its track number

    QTest::keyClick(dialog.findChild<QLineEdit*>(), Qt::Key_Return);
    QVERIFY(dialog.isVisible());

    // Correcting existing tags too drops the "(Album Version)".
    dialog.setFillMode(FillMode::Everything);
    edits = dialog.edits();
    QCOMPARE(edits[2].fields.value(TrackField::Title).toString(), QStringLiteral("Three"));

    // The other release has 5 tracks.
    dialog.chooseRelease(QStringLiteral("Tea"), 1);
    QCOMPARE(dialog.edits()[2].fields.value(TrackField::TrackCount).toInt(), 5);

    dialog.showReleases(QStringLiteral("Tea"),
                        {release(QStringLiteral("Tea"), QStringLiteral("GB"),
                                 {QStringLiteral("One"), QStringLiteral("Two")})});
    QCOMPARE(dialog.albumsToChange(), 0);
    QVERIFY(dialog.edits().isEmpty());
    dialog.setAlbumChecked(QStringLiteral("Tea"), true);
    QCOMPARE(dialog.albumsToChange(), 1);

    // Unticked: nothing is changed, and closing doesn't ask.
    dialog.setAlbumChecked(QStringLiteral("Tea"), false);
    QCOMPARE(dialog.albumsToChange(), 0);
    QVERIFY(dialog.edits().isEmpty());
    dialog.reject();
    QVERIFY(!dialog.isVisible());
    QSettings().remove(QStringLiteral("albumInfo/replaceExisting"));
}

void UiTest::albumLookupCanRetryAndCancel_data() {
    QTest::addColumn<bool>("artwork");
    QTest::newRow("artwork") << true;
    QTest::newRow("info") << false;
}

void UiTest::albumLookupCanRetryAndCancel() {
    QFETCH(bool, artwork);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    int requests = 0;
    bool disconnected = false;
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            socket->readAll();
            ++requests;
            if (requests == 1) {
                socket->write("HTTP/1.1 500 Error\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            } else if (requests == 2) {
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: close\r\n\r\nbad");
                socket->disconnectFromHost();
            } else if (requests == 3) {
                socket->write("HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            } else {
                connect(socket, &QTcpSocket::disconnected, &server, [&] { disconnected = true; });
            }
        });
    });

    const QString url = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    auto library = std::make_shared<IpodSnapshot>();
    Track track;
    track.id = 1;
    track.album = QStringLiteral("A long release name ").repeated(12).trimmed();
    track.albumArtist = QStringLiteral("A;B");
    track.discNumber = 2;
    track.localPath = m_tmp.filePath(QStringLiteral("network-test/song.mp3"));
    library->tracks.append(track);
    Track other = track;
    other.id = 2;
    other.album = QStringLiteral("Other Album");
    other.albumArtist = QStringLiteral("Various Artists");
    other.compilation = true;
    library->tracks.append(other);

    std::unique_ptr<QDialog> dialog;
    const QString searchText = artwork ? QStringLiteral("Find Artwork") : QStringLiteral("Look Up");
    if (artwork) {
        auto widget = std::make_unique<ArtworkDialog>(library, QSet<quint64>{1});
        widget->setServiceUrls(url, url);
        widget->setOnline(true);
        QCOMPARE(widget->visibleAlbums(), 1);
        dialog = std::move(widget);
    } else {
        auto widget = std::make_unique<AlbumInfoDialog>(library, QSet<quint64>{1});
        widget->setServiceUrl(url);
        QCOMPARE(widget->visibleAlbums(), 1);
        dialog = std::move(widget);
    }
    const auto restoreOnline = qScopeGuard([] { QSettings().remove(QStringLiteral("artwork/searchOnline")); });
    const QString screenshots = qEnvironmentVariable("MAMPOD_QA_SCREENSHOTS");
    const QString prefix = artwork ? QStringLiteral("artwork") : QStringLiteral("album-info");
    const auto capture = [&](const QString& name) {
        if (!screenshots.isEmpty()) QVERIFY(dialog->grab().save(QDir(screenshots).filePath(prefix + name + ".png")));
    };
    auto* apply = dialog->findChild<QDialogButtonBox*>()->buttons().front();
    QVERIFY(!apply->isEnabled());
    QPushButton* search = nullptr;
    for (auto* button : dialog->findChildren<QPushButton*>()) {
        if (button->text() == searchText) search = button;
    }
    QVERIFY(search);
    dialog->show();
    if (artwork) qobject_cast<ArtworkDialog*>(dialog.get())->startSearch();
    QTRY_COMPARE(requests, 1);
    QTRY_COMPARE(search->text(), searchText);
    capture(QStringLiteral("-error"));
    QTest::mouseClick(search, Qt::LeftButton);
    QTRY_COMPARE(requests, 2);
    QTRY_COMPARE(search->text(), searchText);
    QTest::mouseClick(search, Qt::LeftButton);
    QTRY_COMPARE(requests, 4);  // the 503 was retried
    QCOMPARE(search->text(), QStringLiteral("Stop"));
    capture(QStringLiteral("-searching"));
    QTest::mouseClick(search, Qt::LeftButton);
    QCOMPARE(search->text(), searchText);
    QTRY_VERIFY_WITH_TIMEOUT(disconnected, 2000);
    capture(QStringLiteral("-stopped"));

    disconnected = false;
    QTest::mouseClick(search, Qt::LeftButton);
    QTRY_COMPARE(requests, 5);
    QTest::keyClick(dialog.get(), Qt::Key_Escape);
    QVERIFY(!dialog->isVisible());
    dialog.reset();
    QTRY_VERIFY_WITH_TIMEOUT(disconnected, 2000);
}

void UiTest::artworkFromMainWindowAppliesAndReopens() {
    if (test::ffmpeg().isEmpty()) QSKIP("ffmpeg is needed to generate the test audio");
    const QByteArray previousData = qgetenv("MAMPOD_DATA_DIR");
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("artwork-menu-data")).toUtf8());
    const auto restoreData = qScopeGuard([previousData] { qputenv("MAMPOD_DATA_DIR", previousData); });
    QSettings().setValue(QStringLiteral("artwork/searchOnline"), false);
    const auto restoreOnline = qScopeGuard([] { QSettings().remove(QStringLiteral("artwork/searchOnline")); });

    const QString folder = m_tmp.filePath(QStringLiteral("artwork-menu-music"));
    QVERIFY(QDir().mkpath(folder));
    const QString audio = folder + QStringLiteral("/song.mp3");
    QString error;
    QVERIFY2(test::makeAudio(audio, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                    QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"),
                                    QStringLiteral("libmp3lame"), QStringLiteral("-metadata"),
                                    QStringLiteral("album=Menu Test"), QStringLiteral("-metadata"),
                                    QStringLiteral("track=1/1"), QStringLiteral("-metadata"),
                                    QStringLiteral("date=2000"), QStringLiteral("-metadata"),
                                    QStringLiteral("genre=Jazz")}, &error), qPrintable(error));
    QImage cover(600, 600, QImage::Format_RGB32);
    cover.fill(Qt::red);
    QVERIFY(cover.save(folder + QStringLiteral("/cover.jpg")));
    {
        LibrarySession seed;
        seed.open();
        ChangeSet changes;
        changes.addFiles = {audio};
        seed.applyChanges(changes, QStringLiteral("Seed test library"));
    }

    MainWindow window;
    window.show();
    auto* table = window.findChild<QTableView*>();
    QVERIFY(table);
    QTRY_COMPARE(table->model()->rowCount(), 1);
    QAction* artwork = nullptr;
    QAction* info = nullptr;
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text().startsWith(QStringLiteral("Find Album &Artwork"))) artwork = action;
        if (action->text().startsWith(QStringLiteral("Look Up Album I&nfo"))) info = action;
    }
    QVERIFY(artwork && artwork->isEnabled());
    QVERIFY(info && info->isEnabled());

    bool completeTags = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<AlbumInfoDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { dialog->done(QDialog::Rejected); });
        QCOMPARE(dialog->visibleAlbums(), 0);
        completeTags = true;
    });
    info->trigger();
    QVERIFY(completeTags);

    bool applied = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<ArtworkDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->done(QDialog::Rejected); });
        QCOMPARE(dialog->visibleAlbums(), 1);
        auto* apply = dialog->findChild<QDialogButtonBox*>()->buttons().front();
        QTRY_VERIFY(apply->isEnabled());
        QTest::mouseClick(apply, Qt::LeftButton);
        applied = true;
    });
    artwork->trigger();
    QVERIFY(applied);
    QTRY_VERIFY(artwork->isEnabled());

    bool reopened = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<ArtworkDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { dialog->done(QDialog::Rejected); });
        QCOMPARE(dialog->visibleAlbums(), 0);
        reopened = true;
    });
    artwork->trigger();
    QVERIFY(reopened);

    table->selectRow(0);
    bool selected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        const auto closeMenu = qScopeGuard([menu] { menu->close(); });
        for (auto* action : menu->actions()) {
            if (!action->text().startsWith(QStringLiteral("Find Artwork for These Albums"))) continue;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = qobject_cast<ArtworkDialog*>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                const auto closeDialog = qScopeGuard([dialog] { dialog->done(QDialog::Rejected); });
                QCOMPARE(dialog->visibleAlbums(), 1);
                QVERIFY(dialog->findChild<QComboBox*>()->currentText().startsWith(QStringLiteral("Selected albums")));
                selected = true;
            });
            action->trigger();
            break;
        }
    });
    table->customContextMenuRequested(table->visualRect(table->model()->index(0, 0)).center());
    QVERIFY(selected);
}

void UiTest::albumLookupsApplyToIpodAndLibrary() {
    if (test::ffmpeg().isEmpty()) QSKIP("ffmpeg is needed to generate the test audio");
    const QByteArray previousData = qgetenv("MAMPOD_DATA_DIR");
    qputenv("MAMPOD_DATA_DIR", m_tmp.filePath(QStringLiteral("ipod-lookups-data")).toUtf8());
    const auto restoreData = qScopeGuard([previousData] { qputenv("MAMPOD_DATA_DIR", previousData); });
    QSettings().setValue(QStringLiteral("artwork/searchOnline"), true);
    const auto restoreOnline = qScopeGuard([] { QSettings().remove(QStringLiteral("artwork/searchOnline")); });

    const QString dir = m_tmp.filePath(QStringLiteral("lookup-ipod"));
    const QString linkedPath = m_tmp.filePath(QStringLiteral("lookup-linked.mp3"));
    const QString devicePath = m_tmp.filePath(QStringLiteral("lookup-ipod-only.mp3"));
    const QString album = QStringLiteral("Shared Album");
    const QString artist = QStringLiteral("Lookup Band");
    const QString linkedTitle = QStringLiteral("Linked Song");
    const QString deviceTitle = QStringLiteral("iPod Only");
    QString error;
    const auto makeSong = [&](const QString& path, const QString& title) {
        return test::makeAudio(path, {QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                    QStringLiteral("sine=frequency=440:duration=1"), QStringLiteral("-c:a"),
                                    QStringLiteral("libmp3lame"), QStringLiteral("-metadata"), QStringLiteral("title=") + title,
                                    QStringLiteral("-metadata"), QStringLiteral("artist=") + artist,
                                    QStringLiteral("-metadata"), QStringLiteral("album=") + album}, &error);
    };
    QVERIFY2(makeSong(linkedPath, linkedTitle), qPrintable(error));
    QVERIFY2(makeSong(devicePath, deviceTitle), qPrintable(error));
    QVERIFY2(test::createVideoIpod(dir, 0, &error), qPrintable(error));

    {
        LibrarySession library;
        QSignalSpy libraryEdits(&library, &LibrarySession::changesApplied);
        library.open();
        ChangeSet add;
        add.addFiles = {linkedPath};
        library.applyChanges(add, QStringLiteral("Seed library song"));
        QCOMPARE(libraryEdits.size(), 1);
        const auto snapshot = libraryEdits.first().at(1).value<SnapshotPtr>();
        QVERIFY(snapshot && snapshot->tracks.size() == 1);

        DeviceSession device;
        QSignalSpy deviceEdits(&device, &DeviceSession::changesApplied);
        connect(&device, &DeviceSession::syncSaved, &library, &LibrarySession::recordSyncLinks);
        device.open(dir);
        add.addFiles = {linkedPath, devicePath};
        add.addLibraryIds = {snapshot->tracks.front().id, 0};
        device.applyChanges(add, QStringLiteral("Seed iPod songs"));
        QCOMPARE(deviceEdits.size(), 1);
        const auto result = deviceEdits.first().first().value<ChangeResult>();
        QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.message));
    }

    QTcpServer coverServer;
    QVERIFY(coverServer.listen(QHostAddress::LocalHost));
    const QByteArray cover = test::pngData(Qt::blue, 600);
    connect(&coverServer, &QTcpServer::newConnection, &coverServer, [&] {
        while (auto* socket = coverServer.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QTcpSocket::readyRead, &coverServer, [socket, &cover, request = QByteArray()]() mutable {
                request += socket->readAll();
                if (!request.contains("\r\n\r\n")) return;
                const QByteArray body = request.startsWith("GET /ws/") ? QByteArray(R"({"release-groups":[
                    {"id":"a0000000-0000-0000-0000-000000000000","title":"Shared Album","score":100,
                     "primary-type":"Album","artist-credit":[{"name":"Lookup Band"}]}
                ]})") : cover;
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        }
    });

    MainWindow window;
    window.show();
    QTRY_VERIFY(window.m_librarySnapshot);
    window.openPath(dir);
    QTRY_VERIFY(window.m_deviceSnapshot && window.m_snapshot == window.m_deviceSnapshot);
    QCOMPARE(window.m_deviceSnapshot->tracks.size(), 2);
    QTRY_VERIFY(window.m_findArtworkAction->isEnabled() && window.m_albumInfoAction->isEnabled());
    const auto ipodTrack = [&](const QString& title) {
        for (const Track& track : window.m_deviceSnapshot->tracks) {
            if (track.title == title) return track;
        }
        return Track{};
    };
    const quint64 linkedIpodId = ipodTrack(linkedTitle).id;
    QVERIFY(linkedIpodId && ipodTrack(deviceTitle).id);

    QSignalSpy deviceEdits(window.m_session, &DeviceSession::changesApplied);
    QSignalSpy libraryEdits(window.m_library, &LibrarySession::changesApplied);
    bool appliedInfo = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<AlbumInfoDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->done(QDialog::Rejected); });
        dialog->setServiceUrl(QStringLiteral("http://127.0.0.1:9"));
        QCOMPARE(dialog->visibleAlbums(), 1);
        ReleaseInfo release;
        release.title = album;
        release.artist = artist;
        release.year = 1999;
        release.discCount = 1;
        release.tracks = {{1, 1, linkedTitle, artist, 1000}, {1, 2, deviceTitle, artist, 1000}};
        dialog->showReleases(album, {release});
        QCOMPARE(dialog->edits().size(), 2);
        auto* apply = dialog->findChild<QDialogButtonBox*>()->buttons().front();
        QVERIFY(apply->isEnabled());
        apply->click();
        appliedInfo = true;
    });
    window.m_albumInfoAction->trigger();
    QVERIFY(appliedInfo);
    QTRY_COMPARE(window.m_librarySnapshot->tracks.front().year, 1999);
    QTRY_COMPARE(ipodTrack(deviceTitle).year, 1999);
    QCOMPARE(ipodTrack(linkedTitle).year, 0);
    QTRY_VERIFY(window.m_findArtworkAction->isEnabled());

    bool appliedArtwork = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<ArtworkDialog*>(QApplication::activeModalWidget());
        QVERIFY(dialog);
        const auto close = qScopeGuard([dialog] { if (dialog->isVisible()) dialog->done(QDialog::Rejected); });
        const QString url = QStringLiteral("http://127.0.0.1:%1").arg(coverServer.serverPort());
        dialog->setServiceUrls(url, url);
        QCOMPARE(dialog->visibleAlbums(), 1);
        dialog->startSearch();
        auto* apply = dialog->findChild<QDialogButtonBox*>()->buttons().front();
        QTRY_VERIFY(apply->isEnabled());
        QCOMPARE(dialog->choices().front().trackIds.size(), 2);
        apply->click();
        appliedArtwork = true;
    });
    window.m_findArtworkAction->trigger();
    QVERIFY(appliedArtwork);
    QTRY_VERIFY(window.m_librarySnapshot->tracks.front().hasArtwork);
    QTRY_VERIFY(ipodTrack(deviceTitle).hasArtwork);
    QVERIFY(!ipodTrack(linkedTitle).hasArtwork);
    QCOMPARE(libraryEdits.size(), 2);
    QCOMPARE(deviceEdits.size(), 2);
    for (const auto& call : deviceEdits) {
        const auto result = call.first().value<ChangeResult>();
        QVERIFY2(result.ok && result.warnings.isEmpty(), qPrintable(result.warnings.join(u'\n')));
        QVERIFY(QFileInfo::exists(result.backupPath));
    }
    AudioTags libraryTags;
    QVERIFY(TagReader::read(linkedPath, &libraryTags));
    QCOMPARE(libraryTags.year, 1999);
    QVERIFY(!libraryTags.artwork.isEmpty());
    AudioTags deviceTags;
    QVERIFY(TagReader::read(ipodTrack(deviceTitle).filePath(dir), &deviceTags));
    QCOMPARE(deviceTags.year, 0);
    QVERIFY(deviceTags.artwork.isEmpty());

    QSignalSpy planned(window.m_library, &LibrarySession::syncPlanned);
    QMetaObject::invokeMethod(window.m_library, [library = window.m_library, ipod = window.m_deviceSnapshot] {
        library->planSync(ipod, {});
    });
    QTRY_COMPARE(planned.size(), 1);
    const auto plan = planned.first().at(1).value<SyncPlan>();
    QCOMPARE(plan.updateInfo.size(), 1);
    QCOMPARE(plan.updateInfo.front().trackIds, QList<quint64>{linkedIpodId});
    QCOMPARE(QDir::fromNativeSeparators(plan.updateInfo.front().artworkFromSong), QDir::fromNativeSeparators(linkedPath));
    QVERIFY(plan.updateFiles.isEmpty());

    auto readOnly = std::make_shared<IpodSnapshot>(*window.m_deviceSnapshot);
    readOnly->device.canWrite = false;
    window.showSnapshot(readOnly);
    QVERIFY(!window.m_findArtworkAction->isEnabled());
    QVERIFY(!window.m_albumInfoAction->isEnabled());
}

void UiTest::artworkReportsTimeoutAndOffline() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QString url = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    auto library = std::make_shared<IpodSnapshot>();
    Track track;
    track.id = 1;
    track.album = QStringLiteral("Timeout fixture");
    track.localPath = m_tmp.filePath(QStringLiteral("timeout/song.mp3"));
    library->tracks.append(track);

    ArtworkDialog dialog(library, {});
    dialog.setServiceUrls(url, url);
    dialog.setOnline(true);
    const auto restoreOnline = qScopeGuard([] { QSettings().remove(QStringLiteral("artwork/searchOnline")); });
    dialog.show();
    dialog.startSearch();
    QTRY_VERIFY(server.hasPendingConnections());
    QTRY_VERIFY_WITH_TIMEOUT(!dialog.searching(), 25000);
    const auto hasStatus = [&dialog](const QString& text) {
        for (auto* label : dialog.findChildren<QLabel*>()) {
            if (label->text().contains(text)) return true;
        }
        return false;
    };
    QVERIFY(hasStatus(QStringLiteral("did not respond in time")));

    server.close();
    for (auto* button : dialog.findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Find Artwork")) {
            QTest::mouseClick(button, Qt::LeftButton);
            break;
        }
    }
    QTRY_VERIFY(hasStatus(QStringLiteral("Couldn't reach MusicBrainz")));
}

void UiTest::albumLookupEmptyLibrary() {
    const auto library = std::make_shared<IpodSnapshot>();
    ArtworkDialog artwork(library, {});
    AlbumInfoDialog info(library, {});
    artwork.show();
    info.show();
    QCoreApplication::processEvents();
    QCOMPARE(artwork.visibleAlbums(), 0);
    QCOMPARE(info.visibleAlbums(), 0);
    const QString screenshots = qEnvironmentVariable("MAMPOD_QA_SCREENSHOTS");
    for (auto* dialog : {static_cast<QDialog*>(&artwork), static_cast<QDialog*>(&info)}) {
        for (auto* button : dialog->findChildren<QPushButton*>()) {
            if (button->text() != QStringLiteral("Close")) QVERIFY(!button->isEnabled());
        }
        if (!screenshots.isEmpty())
            QVERIFY(dialog->grab().save(QDir(screenshots).filePath(dialog->windowTitle() + "-empty.png")));
        QTest::keyClick(dialog->findChild<QLineEdit*>(), Qt::Key_Escape);
        QVERIFY(!dialog->isVisible());
    }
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

void UiTest::summaryOffersVoiceOverForShuffle() {
    QAction sync(QStringLiteral("Sync")), settings(QStringLiteral("Settings")), eject(QStringLiteral("Eject"));
    DeviceSummaryPage page(&sync, &settings, &eject, {}, {});
    page.resize(700, 900);
    page.show();
    QCheckBox* voiceOver = nullptr;
    for (auto* box : page.findChildren<QCheckBox*>())
        if (box->text() == QStringLiteral("Enable VoiceOver")) voiceOver = box;
    QVERIFY(voiceOver);
    QSignalSpy changed(&page, &DeviceSummaryPage::voiceOverChanged);

    IpodSnapshot ipod;
    ipod.device.generation = QStringLiteral("iPod Shuffle (4th Gen.)");
    ipod.device.shuffleGeneration = 4;
    ipod.device.voiceOver = true;
    ipod.device.canWrite = true;
    page.setDevice(ipod);
    QVERIFY(voiceOver->isVisible());
    QVERIFY(voiceOver->isChecked());
    QVERIFY(voiceOver->isEnabled());
    QVERIFY(changed.isEmpty());  // showing the iPod's setting is not a change
    voiceOver->click();
    QCOMPARE(changed.size(), 1);
    QCOMPARE(changed.first().first().toBool(), false);

    ipod.device.canWrite = false;
    page.setDevice(ipod);
    QVERIFY(!voiceOver->isEnabled());
    QVERIFY(voiceOver->isChecked());

    // Older shuffles and other iPods have no VoiceOver.
    ipod.device.shuffleGeneration = 2;
    page.setDevice(ipod);
    QVERIFY(!voiceOver->isVisible());
    ipod.device.shuffleGeneration = 0;
    page.setDevice(ipod);
    QVERIFY(!voiceOver->isVisible());
}

#include "tst_ui.moc"
