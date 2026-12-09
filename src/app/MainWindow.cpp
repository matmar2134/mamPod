#include "app/ThemeRefresh.h"
#include "app/AlbumCategoryPage.h"
#include "app/MainWindow.h"

#include "app/BackupsDialog.h"
#include "app/DeviceSummaryPage.h"
#include "app/LineIcons.h"
#include "app/NowPlayingBar.h"
#include "app/PlaylistSidebar.h"
#include "app/SmartPlaylistDialog.h"
#include "app/Preferences.h"
#include "app/SyncDialogs.h"
#include "app/TrackEditDialog.h"
#include "app/TrackTableView.h"
#include "device/DeviceSession.h"
#include "device/DeviceWatcher.h"
#include "device/Ejector.h"
#include "device/IpodDatabase.h"
#include "library/Exporter.h"
#include "app/AlbumInfoDialog.h"
#include "app/IdentifySongsDialog.h"
#include "app/ArtworkDialog.h"
#include "library/LibrarySession.h"
#include "library/PlaylistNames.h"
#include "library/Plural.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"
#include "library/UpdateChecker.h"
#include "media/TagReader.h"
#include "media/Transcoder.h"

#include <QAction>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QUrl>
#include <QDirIterator>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QTreeWidget>
#include <QSettings>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QSpinBox>
#include <QActionGroup>
#include <QStackedWidget>
#include <type_traits>
#include <QTabBar>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTemporaryDir>
#include <QTableView>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace mampod {
namespace {

constexpr int kArtworkSize = 240;
constexpr TrackTableModel::Column kOptionalTrackColumns[] = {
    TrackTableModel::AlbumArtist, TrackTableModel::Composer, TrackTableModel::DiscNumber,
    TrackTableModel::TrackCount, TrackTableModel::DiscCount, TrackTableModel::Comment,
};

class TrackEditDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override {
        const int maximum = TrackTableModel::numericEditMaximum(index.column());
        if (maximum == 0) return QStyledItemDelegate::createEditor(parent, option, index);
        auto* editor = new QSpinBox(parent);
        editor->setRange(0, std::max(maximum, index.data(Qt::EditRole).toInt()));
        return editor;
    }

    // The Rating column shows five stars; clicking one sets the rating, and
    // clicking the current rating's star again clears it.
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (index.column() != TrackTableModel::Rating) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text.clear();
        const QWidget* widget = option.widget;
        QStyle* style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

        const int rating = index.data(Qt::EditRole).toInt();
        const bool editable = index.flags().testFlag(Qt::ItemIsEditable);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        const QPalette::ColorGroup group =
            option.state.testFlag(QStyle::State_Enabled) ? QPalette::Normal : QPalette::Disabled;
        QColor on = option.palette.color(group, option.state.testFlag(QStyle::State_Selected)
                                                    ? QPalette::HighlightedText
                                                    : QPalette::Text);
        if (const QVariant fg = index.data(Qt::ForegroundRole); fg.canConvert<QBrush>())
            on = fg.value<QBrush>().color();
        QColor off = on;
        off.setAlphaF(hovered && editable ? 0.45f : 0.18f);

        painter->save();
        painter->setFont(option.font);
        const QRect r = starsRect(option);
        const int w = starWidth(option);
        for (int i = 0; i < 5; ++i) {
            const bool filled = i < rating;
            if (!filled && !editable) continue;
            painter->setPen(filled ? on : off);
            painter->drawText(QRect(r.left() + i * w, r.top(), w, r.height()), Qt::AlignCenter,
                              QString(QChar(filled ? 0x2605 : 0x2606)));
        }
        painter->restore();
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                     const QModelIndex& index) override {
        if (index.column() == TrackTableModel::Rating && index.flags().testFlag(Qt::ItemIsEditable) &&
            event->type() == QEvent::MouseButtonRelease) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            const QRect r = starsRect(option);
            const int x = static_cast<int>(mouse->position().x());
            if (mouse->button() == Qt::LeftButton && x >= r.left() && x < r.left() + 5 * starWidth(option)) {
                const int star = (x - r.left()) / starWidth(option) + 1;
                const int current = index.data(Qt::EditRole).toInt();
                model->setData(index, QString::number(star == current ? 0 : star), Qt::EditRole);
                return true;
            }
        }
        return QStyledItemDelegate::editorEvent(event, model, option, index);
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        if (index.column() == TrackTableModel::Rating) size.setWidth(std::max(size.width(), 5 * starWidth(option) + 8));
        return size;
    }

private:
    static int starWidth(const QStyleOptionViewItem& option) {
        return option.fontMetrics.horizontalAdvance(QChar(0x2605)) + 2;
    }
    static QRect starsRect(const QStyleOptionViewItem& option) {
        return option.rect.adjusted(4, 0, -4, 0);
    }
};

QString songs(int n) {
    return plural(n, "song", "songs");
}

// Expands folders into the audio files they contain (recursively).
QStringList expandAudioFiles(const QStringList& paths) {
    QStringList files;
    for (const QString& path : paths) {
        const QFileInfo info(path);
        if (info.isDir()) {
            QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
            QStringList found;
            while (it.hasNext()) {
                const QString f = it.next();
                if (Transcoder::isSupportedInput(f)) found << f;
            }
            std::sort(found.begin(), found.end());
            files << found;
        } else if (info.isFile() && Transcoder::isSupportedInput(path)) {
            files << path;
        }
    }
    files.removeDuplicates();
    return files;
}

void showResultDetails(QWidget* parent, const QString& title, const QString& text, const QStringList& details,
                       QMessageBox::Icon icon) {
    QMessageBox box(icon, title, text, QMessageBox::Ok, parent);
    if (!details.isEmpty()) box.setDetailedText(details.join(u'\n'));
    box.exec();
}

}  // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      m_thread(new QThread(this)),
      m_session(new DeviceSession),
      m_coverCache(new CoverCache(this)),
      m_libraryThread(new QThread(this)),
      m_library(new LibrarySession),
      m_watcher(new DeviceWatcher(this)),
      m_model(new TrackTableModel(this)),
      m_proxy(new TrackFilterProxy(this)) {
    m_proxy->setSourceModel(m_model);

    // All libgpod work happens on this thread.
    m_session->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_session, &QObject::deleteLater);
    m_thread->setObjectName(QStringLiteral("DeviceSession"));
    m_thread->start();

    buildActions();
    buildMenus();
    m_libraryView = m_browseSettings.initialView();
    m_deviceView = m_browseSettings.options().deviceSummary ? BrowseView::DeviceSummary : BrowseView::Songs;
    buildUi();
    connect(&m_browseSettings, &BrowseSettings::changed, this, &MainWindow::rebuildSidebar);
    m_updateChecker = new UpdateChecker(this);
    // Wait a moment after startup. Tests shorten the wait.
    bool delayOk = false;
    const int updateDelayMs = qEnvironmentVariableIntValue("MAMPOD_UPDATE_CHECK_DELAY_MS", &delayOk);
    QTimer::singleShot(delayOk ? updateDelayMs : 4000, this, [this] { checkForUpdates(false); });
    connectSession();
    connectLibrary();
    m_library->moveToThread(m_libraryThread);
    connect(m_libraryThread, &QThread::finished, m_library, &QObject::deleteLater);
    m_libraryThread->setObjectName(QStringLiteral("LibrarySession"));
    m_libraryThread->start();
    QMetaObject::invokeMethod(m_library, [library = m_library] { library->open(); });
    setAcceptDrops(true);

    connect(m_watcher, &DeviceWatcher::ipodConnected, this, &MainWindow::onIpodConnected);
    connect(m_watcher, &DeviceWatcher::ipodDisconnected, this, &MainWindow::onIpodDisconnected);
    connect(m_watcher, &DeviceWatcher::macIpodDetected, m_macIpodWarning, &QWidget::setVisible);

    showEmptyState(tr("Opening the library…\n\n"
                      "mamPod finds it automatically once it appears as a drive in File Explorer.\n"
                      "If it doesn't, see Help → Getting Started & Troubleshooting.\n\n"
                      "You can also open a copied iPod_Control folder with File → Open iPod Folder…"));
    updateActions();
    updateTablePalette();
    // Start watching once the event loop runs, so a folder passed on the
    // command line (openPath) takes precedence over auto-opening a device.
    // MAMPOD_NO_DEVICE_WATCH keeps automated tests away from real iPods.
    if (qEnvironmentVariableIsEmpty("MAMPOD_NO_DEVICE_WATCH")) {
        QTimer::singleShot(0, m_watcher, &DeviceWatcher::start);
    }
}

void MainWindow::updateTablePalette() {
    // Fusion's default alternate row colour is very strong in dark mode.
    const QColor base = palette().color(QPalette::Base);
    QPalette tablePalette = m_table->palette();
    tablePalette.setColor(QPalette::AlternateBase, base.lightness() < 128 ? base.lighter(125) : base.darker(104));
    m_table->setPalette(tablePalette);
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (m_table && (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange ||
                    event->type() == QEvent::ThemeChange)) {
        updateTablePalette();
        updateToolbarStyle();
    }
}

void MainWindow::updateToolbarStyle() {
    if (!m_toolbar) return;
    const QPalette pal = palette();
    m_reloadAction->setIcon(lineIcon(LineIcon::Reload, pal));
    m_ejectAction->setIcon(lineIcon(LineIcon::Eject, pal));
    m_addFilesAction->setIcon(lineIcon(LineIcon::Add, pal));
    m_syncAction->setIcon(lineIcon(LineIcon::Sync, pal));
    QPalette muted = pal;
    muted.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
    if (m_searchIcon) m_searchIcon->setIcon(lineIcon(LineIcon::Search, muted));

    const auto rgba = [](QColor color, qreal alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    };
    const QColor text = pal.color(QPalette::WindowText);
    // Flat, rounded buttons that only show a surface on hover, and a pill-shaped search field.
    m_toolbar->setStyleSheet(QStringLiteral(
        "QToolBar#mainToolbar { border: none; border-bottom: 1px solid %1; padding: 5px 8px; spacing: 4px; }"
        "QToolBar#mainToolbar > QToolButton { border: none; border-radius: 6px; padding: 5px 9px; }"
        "QToolBar#mainToolbar > QToolButton:hover { background: %2; }"
        "QToolBar#mainToolbar > QToolButton:pressed { background: %3; }"
        "QLineEdit#searchField { border: 1px solid %1; border-radius: 14px; padding: 4px 8px; background: %4; }"
        "QLineEdit#searchField:focus { border-color: %5; }")
        .arg(rgba(text, 0.14), rgba(text, 0.09), rgba(text, 0.16), pal.color(QPalette::Base).name(),
             pal.color(QPalette::Highlight).name()));
}

MainWindow::~MainWindow() {
    m_player->stop();
    m_library->requestCancel();
    m_libraryThread->quit();
    m_libraryThread->wait();
    QMetaObject::invokeMethod(m_session, [s = m_session] { s->close(); }, Qt::BlockingQueuedConnection);
    m_thread->quit();
    m_thread->wait();
}

// --- Setup ------------------------------------------------------------------

void MainWindow::buildActions() {
    auto make = [this](const QString& text, auto slot, const QKeySequence& shortcut = {}) {
        auto* a = new QAction(text, this);
        if (!shortcut.isEmpty()) a->setShortcut(shortcut);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };

    m_openAction = make(tr("&Open iPod Folder…"), &MainWindow::openFolder, QKeySequence::Open);
    m_reloadAction = make(tr("Re&load"), [this] {
        if (m_deviceSnapshot) {
            loadDevice(m_deviceSnapshot->device.mountPoint, m_snapshot == m_deviceSnapshot);
        } else if (m_deviceCombo->currentIndex() >= 0) {
            loadDevice(m_deviceCombo->currentData().toString());
        }
    }, QKeySequence::Refresh);
    m_renameDeviceAction = make(tr("&Rename iPod…"), &MainWindow::renameDevice);
    m_syncAction = make(tr("Sync &iPod…"), &MainWindow::planSync);
    m_syncSettingsAction = make(tr("&Sync Settings…"), &MainWindow::requestSyncSettings);

    m_addFilesAction = make(tr("&Add Songs…"), &MainWindow::chooseFilesToAdd, QKeySequence(tr("Ctrl+Shift+A")));
    m_addFolderAction = make(tr("Add &Folder…"), &MainWindow::chooseFolderToAdd);
    m_addLibraryFolderAction = make(tr("Add Folder to Library…"), &MainWindow::chooseLibraryFolder);
    m_rescanLibraryAction = make(tr("Rescan Library"), [this] {
        if (!m_librarySnapshot || m_libraryBusy) return;
        startLibraryJob(tr("Scanning library…"));
        QMetaObject::invokeMethod(m_library, &LibrarySession::rescan);
    });
    m_importITunesAction = make(tr("Import iTunes Library…"), [this] {
        if (!m_librarySnapshot || m_libraryBusy) return;
        const QString path = QFileDialog::getOpenFileName(this, tr("Import iTunes Library"), {},
                                                          tr("iTunes Library XML (*.xml)"));
        if (path.isEmpty() || m_libraryBusy) return;
        startLibraryJob(tr("Importing iTunes library…"));
        QMetaObject::invokeMethod(m_library, [library = m_library, path] { library->importITunesLibrary(path); });
    });
    m_importPlaylistAction = make(tr("Import Playlist…"), [this] {
        if (!m_librarySnapshot || m_libraryBusy) return;
        const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Import Playlists"), {},
                                                                tr("Playlists (*.m3u *.m3u8 *.pls)"));
        if (paths.isEmpty() || m_libraryBusy) return;
        startLibraryJob(tr("Importing playlists…"));
        QMetaObject::invokeMethod(m_library, [library = m_library, paths] { library->importPlaylists(paths); });
    });
    m_addToIpodAction = make(tr("Add to iPod"), [this] {
        if (m_snapshot == m_librarySnapshot) addLibrarySongsToIpod(ids(selectedTracks()), 0);
    });
    m_exportSelectedAction = make(tr("Copy Selected Songs to Computer…"), [this] { exportSongs(true); });
    m_exportAllAction = make(tr("Copy All Songs to Computer…"), [this] { exportSongs(false); });
    m_exportPlaylistAction = make(tr("Export Playlist…"), &MainWindow::exportPlaylist);
    m_exportPlaysAction = make(tr("Export Plays for Last.fm or ListenBrainz…"), [this] { exportPlays(m_snapshot); });

    m_playAction = make(tr("&Play"), &MainWindow::playSelected);
    m_editAction = make(tr("Song &Info…"), &MainWindow::editSelected, QKeySequence(tr("Ctrl+I")));
    m_removeExtraCopiesAction = make(tr("Remove E&xtra Copies\u2026"), &MainWindow::removeExtraCopies);
    m_analyzeVolumeAction = make(tr("Analyze Volume…"), [this] {
        const auto selected = ids(selectedTracks());
        const int processingThreads = Preferences::load().addOptions.processingThreads;
        startLibraryJob(tr("Analyzing volume…"));
        QMetaObject::invokeMethod(m_library, [library = m_library, selected, processingThreads] {
            library->analyzeVolume(selected, processingThreads);
        });
    });
    m_findArtworkAction = make(tr("Find Album &Artwork…"), [this] { findArtwork(!songsViewActive() && !selectedTracks().isEmpty()); });
    m_albumInfoAction = make(tr("Look Up Album I&nfo…"), [this] { showAlbumInfoDialog(!songsViewActive() && !selectedTracks().isEmpty()); });
    m_identifySongsAction = make(tr("Identify by Sound…"), &MainWindow::identifySelectedSongs);
    m_identifySongsAction->setObjectName(QStringLiteral("identifyBySound"));
    const bool hasAcoustId = !AcoustIdLookup::configuredClientKey().isEmpty();
    m_identifySongsAction->setVisible(hasAcoustId);
    if (!hasAcoustId) m_identifySongsAction->setToolTip(tr("Identify by Sound is not available in this build."));
    m_deleteAction = make(tr("&Delete from iPod…"), &MainWindow::deleteSelected);
    m_removeFromPlaylistAction = make(tr("Remove from Play&list"), &MainWindow::removeSelectionFromPlaylist);

    m_newPlaylistAction = make(tr("&New Playlist…"), [this] { newPlaylist(false); }, QKeySequence::New);
    m_newPlaylistFromSelectionAction =
        make(tr("New Playlist from &Selection…"), [this] { newPlaylist(true); }, QKeySequence(tr("Ctrl+Shift+N")));
    m_newSmartPlaylistAction =
        make(tr("New S&mart Playlist…"), [this] { newSmartPlaylist(); }, QKeySequence(tr("Ctrl+Alt+N")));
    m_editSmartPlaylistAction = make(tr("&Edit Smart Playlist…"), [this] { editSmartPlaylist(); });
    m_renamePlaylistAction = make(tr("&Rename Playlist…"), &MainWindow::renamePlaylist);
    m_deletePlaylistAction = make(tr("De&lete Playlist…"), &MainWindow::deletePlaylist);

    m_backupAction = make(tr("&Back Up Database Now"), [this] {
        beginBusy(tr("Backing up the iPod database…"), false);
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->createBackup(tr("Manual backup")); });
    });
    m_backupsAction = make(tr("Back&ups…"), &MainWindow::showBackups);
    m_rebuildAction = make(tr("Rebuild &Database…"), &MainWindow::rebuildDatabase);
    m_ejectAction = make(tr("&Eject"), &MainWindow::ejectDevice, QKeySequence(tr("Ctrl+E")));
    m_preferencesAction = make(tr("Pre&ferences…"), &MainWindow::showPreferences, QKeySequence::Preferences);
    if (m_preferencesAction->shortcut().isEmpty()) m_preferencesAction->setShortcut(QKeySequence(tr("Ctrl+,")));
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(m_addFilesAction);
    file->addAction(m_addFolderAction);
    file->addAction(m_addLibraryFolderAction);
    file->addAction(m_rescanLibraryAction);
    m_organizeLibraryAction = file->addAction(tr("Organize Library…"), this, [this] {
        if (!m_librarySnapshot || m_libraryBusy || m_libraryFolders.isEmpty()) return;
        startLibraryJob(tr("Preparing library organization…"), false);
        QMetaObject::invokeMethod(m_library, &LibrarySession::previewOrganization);
    });
    file->addAction(m_importITunesAction);
    file->addAction(m_importPlaylistAction);
    file->addSeparator();
    file->addAction(m_exportSelectedAction);
    file->addAction(m_exportAllAction);
    file->addAction(m_exportPlaylistAction);
    file->addAction(m_exportPlaysAction);
    file->addSeparator();
    file->addAction(m_openAction);
    file->addSeparator();
    file->addAction(tr("E&xit"), this, &QWidget::close)->setShortcut(QKeySequence::Quit);

    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(m_playAction);
    edit->addAction(m_editAction);
    edit->addAction(m_addToIpodAction);
    QMenu* ipodPlaylists = edit->addMenu(tr("Add to iPod Playlist"));
    connect(edit, &QMenu::aboutToShow, this, [this, ipodPlaylists] { populateIpodPlaylists(ipodPlaylists); });
    edit->addAction(m_removeFromPlaylistAction);
    edit->addAction(m_deleteAction);
    edit->addAction(m_removeExtraCopiesAction);
    edit->addAction(m_analyzeVolumeAction);
    edit->addAction(m_findArtworkAction);
    edit->addAction(m_albumInfoAction);
    edit->addAction(m_identifySongsAction);
    edit->addSeparator();
    edit->addAction(m_preferencesAction);

    QMenu* playlist = menuBar()->addMenu(tr("&Playlist"));
    playlist->addAction(m_newPlaylistAction);
    playlist->addAction(m_newPlaylistFromSelectionAction);
    playlist->addAction(m_newSmartPlaylistAction);
    playlist->addAction(m_editSmartPlaylistAction);
    playlist->addAction(m_renamePlaylistAction);
    playlist->addAction(m_deletePlaylistAction);

    buildViewMenu();
    m_controlsMenu = menuBar()->addMenu(tr("&Controls"));
    m_controlsMenu->setObjectName(QStringLiteral("playbackControlsMenu"));
    QMenu* device = menuBar()->addMenu(tr("&Device"));
    device->addAction(m_reloadAction);
    device->addAction(m_renameDeviceAction);
    device->addAction(m_syncAction);
    device->addAction(m_syncSettingsAction);
    device->addSeparator();
    device->addAction(m_backupAction);
    device->addAction(m_backupsAction);
    device->addAction(m_rebuildAction);
    device->addSeparator();
    device->addAction(m_ejectAction);


    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&Getting Started"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/matmar2134/mamPod#getting-started")));
    });
    help->addAction(tr("&Troubleshooting"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/matmar2134/mamPod/blob/main/docs/troubleshooting.md")));
    });
    help->addAction(tr("&Download the Latest Version"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/matmar2134/mamPod/releases")));
    });
    help->addSeparator();
    m_checkUpdatesAction = help->addAction(tr("&Check for Updates…"), this, [this] { checkForUpdates(true); });
    help->addAction(tr("&About mamPod…"), this, &MainWindow::showAbout);
    help->addAction(tr("About &Qt…"), qApp, &QApplication::aboutQt);
}

void MainWindow::buildUi() {
    setWindowTitle(QStringLiteral("mamPod"));
    resize(1320, 800);

    // --- Toolbar -----------------------------------------------------------
    QToolBar* toolbar = addToolBar(tr("Main"));
    m_toolbar = toolbar;
    toolbar->setObjectName(QStringLiteral("mainToolbar"));
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setIconSize(QSize(16, 16));
    auto* deviceLabel = new QLabel(tr("Device"), toolbar);
    deviceLabel->setForegroundRole(QPalette::PlaceholderText);
    deviceLabel->setContentsMargins(4, 0, 6, 0);
    toolbar->addWidget(deviceLabel);
    m_deviceCombo = new QComboBox(toolbar);
    m_deviceCombo->setMinimumContentsLength(14);
    m_deviceCombo->setPlaceholderText(tr("No iPod connected"));
    toolbar->addWidget(m_deviceCombo);
    toolbar->addAction(m_reloadAction);
    toolbar->addAction(m_ejectAction);
    toolbar->addSeparator();
    toolbar->addAction(m_addFilesAction);
    toolbar->addAction(m_syncAction);

    auto* spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);

    m_search = new QLineEdit(toolbar);
    m_search->setPlaceholderText(tr("Search songs, artists, albums…"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(320);
    m_search->setMinimumWidth(220);
    m_search->setObjectName(QStringLiteral("searchField"));
    m_searchIcon = m_search->addAction(QIcon(), QLineEdit::LeadingPosition);
    toolbar->addWidget(m_search);
    updateToolbarStyle();

    auto* focusSearch = new QAction(this);
    focusSearch->setShortcut(QKeySequence::Find);
    connect(focusSearch, &QAction::triggered, m_search, qOverload<>(&QWidget::setFocus));
    addAction(focusSearch);

    connect(m_search, &QLineEdit::textChanged, m_proxy, &TrackFilterProxy::setSearchText);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& text) {
        filterBrowsePage(text);
        updateStatus();
    });
    connect(m_deviceCombo, &QComboBox::activated, this, [this](int index) {
        loadDevice(m_deviceCombo->itemData(index).toString());
    });

    // --- Sidebar: device info, artwork, playlists ---------------------------
    auto* sidebar = new QWidget(this);
    auto* sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    m_artwork = new QLabel(sidebar);
    m_artwork->setAlignment(Qt::AlignCenter);
    m_artwork->setFixedHeight(kArtworkSize);
    m_artwork->setMinimumWidth(1);
    m_artwork->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_artwork->setForegroundRole(QPalette::PlaceholderText);
    m_artwork->hide();
    m_playlists = new PlaylistSidebar(sidebar);
    m_playlists->setFrameShape(QFrame::NoFrame);
    m_playlists->setContextMenuPolicy(Qt::CustomContextMenu);
    m_playlists->setEjectAction(m_ejectAction);
    sidebarLayout->addWidget(m_playlists, 1);
    sidebarLayout->addWidget(m_artwork);
    connect(m_playlists, &QListWidget::currentRowChanged, this, [this](int row) {
        selectPlaylist(row);
        if (m_snapshot) QSettings().setValue(QStringLiteral("source"), m_snapshot->device.isLibrary
                                                 ? QStringLiteral("Library") : QStringLiteral("iPod"));
    });
    connect(m_playlists, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (item->data(PlaylistSidebar::DeviceRowRole).toBool() &&
            m_browseSettings.options().navigation == BrowseNavigation::Switcher &&
            m_deviceView != static_cast<BrowseView>(item->data(PlaylistSidebar::BrowseViewRole).toInt())) {
            selectPlaylist(m_playlists->row(item));
        }
    });
    connect(m_playlists, &PlaylistSidebar::playRequested, this, [this](int row) { playSidebarPlaylist(row, false); });
    connect(m_playlists, &QWidget::customContextMenuRequested, this, &MainWindow::showPlaylistMenu);
    connect(m_playlists, &PlaylistSidebar::filesDropped, this,
            [this](bool library, quint64 playlistId, const QStringList& paths) {
                addSongs(paths, library ? m_librarySnapshot : m_deviceSnapshot, playlistId);
            });
    connect(m_playlists, &PlaylistSidebar::tracksDropped, this,
            [this](bool fromLibrary, bool toLibrary, quint64 playlistId, const QList<quint64>& ids) {
        if (fromLibrary && !toLibrary) {
            addLibrarySongsToIpod(ids, playlistId);
            return;
        }
        PlaylistChange change;
        change.kind = PlaylistChange::Kind::AddTracks;
        change.playlistId = playlistId;
        change.trackIds = ids;
        ChangeSet set;
        set.playlists << change;
        applyTo(toLibrary ? m_librarySnapshot : m_deviceSnapshot, set,
                tr("Add %1 to a playlist").arg(songs(static_cast<int>(ids.size()))));
    });

    // --- Track table -------------------------------------------------------
    m_table = new TrackTableView(this);
    m_table->setModel(m_proxy);
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(TrackTableModel::Artist, Qt::AscendingOrder);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setDragEnabled(true);
    m_table->setDragDropMode(QAbstractItemView::DragOnly);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    m_table->setItemDelegate(new TrackEditDelegate(m_table));
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() + 8);
    // Fixed widths: ResizeToContents would measure every row, which is slow
    // for libraries with tens of thousands of tracks.
    QHeaderView* header = m_table->horizontalHeader();
    header->setSectionsMovable(true);
    header->setHighlightSections(false);
    const int em = m_table->fontMetrics().horizontalAdvance(u'M');
    const int widths[TrackTableModel::ColumnCount] = {3, 0, 13, 15, 7, 4, 4, 9, 4, 6, 5};
    for (int c = 0; c < TrackTableModel::ColumnCount; ++c) {
        if (widths[c] > 0) header->resizeSection(c, widths[c] * em);
    }
    // Room for the five clickable rating stars.
    header->resizeSection(TrackTableModel::Rating,
                          std::max(header->sectionSize(TrackTableModel::Rating),
                                   5 * (m_table->fontMetrics().horizontalAdvance(QChar(0x2605)) + 2) + 12));
    m_table->setMouseTracking(true);  // highlights the stars under the mouse
    // The title column absorbs the remaining width so every column stays visible.
    header->setSectionResizeMode(TrackTableModel::Title, QHeaderView::Stretch);
    header->setStretchLastSection(false);
    for (const auto column : kOptionalTrackColumns) {
        header->resizeSection(column, em * 13);
        m_table->hideColumn(column);
    }
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QWidget::customContextMenuRequested, this, [this, header, em](const QPoint& pos) {
        QMenu menu(this);
        for (const auto column : kOptionalTrackColumns) {
            auto* action = menu.addAction(m_model->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString());
            action->setCheckable(true);
            action->setChecked(!m_table->isColumnHidden(column));
            connect(action, &QAction::toggled, this, [this, header, column, em](bool visible) {
                if (visible && header->sectionResizeMode(TrackTableModel::Title) == QHeaderView::Stretch) {
                    const int titleWidth = header->sectionSize(TrackTableModel::Title);
                    header->setSectionResizeMode(TrackTableModel::Title, QHeaderView::Interactive);
                    header->resizeSection(TrackTableModel::Title, std::max(titleWidth, 20 * em));
                }
                m_table->setColumnHidden(column, !visible);
                if (std::all_of(std::begin(kOptionalTrackColumns), std::end(kOptionalTrackColumns),
                                [this](int c) { return m_table->isColumnHidden(c); })) {
                    header->setSectionResizeMode(TrackTableModel::Title, QHeaderView::Stretch);
                }
            });
        }
        menu.exec(header->viewport()->mapToGlobal(pos));
    });

    connect(m_table, &QTableView::doubleClicked, this, &MainWindow::playSelected);
    connect(m_model, &TrackTableModel::trackEdited, this, [this](const TrackEdit& edit) {
        // Let the delegate finish closing its editor before apply() can open a dialog.
        QTimer::singleShot(0, this, [this, edit, snapshot = m_snapshot] {
            if (snapshot != m_snapshot) return;
            ChangeSet set;
            set.edits << edit;
            apply(set, tr("Edit song info"));
        });
    });
    connect(m_table, &QWidget::customContextMenuRequested, this, &MainWindow::showTrackMenu);
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        updateActions();
        const auto rows = m_table->selectionModel()->selectedRows();
        const Track* selected = rows.isEmpty() ? nullptr : m_model->trackAt(m_proxy->mapToSource(rows.first()).row());
        const bool playingHere = m_snapshot && m_player->mountPoint() == m_snapshot->device.mountPoint;
        showArtworkFor(selected ? selected->id : (playingHere ? m_player->currentTrackId() : 0));
    });

    // Table-only shortcut for playing the selected song.
    auto* enter = new QAction(this);
    enter->setShortcuts({Qt::Key_Return, Qt::Key_Enter});
    enter->setShortcutContext(Qt::WidgetShortcut);
    m_table->addAction(enter);
    connect(enter, &QAction::triggered, this, &MainWindow::playSelected);
    for (QAction* a : {m_deleteAction, m_removeFromPlaylistAction}) {
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        m_table->addAction(a);
    }

    auto* splitter = new QSplitter(this);
    splitter->addWidget(sidebar);
    auto* content = new QWidget;
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    m_browseTabs = new QTabBar(content);
    m_browseTabs->setObjectName(QStringLiteral("browseSwitcher"));
    m_browseTabs->setExpanding(false);
    m_browseTabs->setStyleSheet(QStringLiteral(
        "QTabBar::tab { background: palette(button); color: palette(text); padding: 5px 12px; }"
        "QTabBar::tab:first { border-top-left-radius: 7px; border-bottom-left-radius: 7px; }"
        "QTabBar::tab:last { border-top-right-radius: 7px; border-bottom-right-radius: 7px; }"
        "QTabBar::tab:hover { background: palette(midlight); }"
        "QTabBar::tab:selected { background: palette(highlight); color: palette(highlighted-text); }"));
    followThemeChanges(m_browseTabs);
    m_browseTabs->hide();
    contentLayout->addWidget(m_browseTabs, 0, Qt::AlignHCenter);
    m_playlistHeader = new QWidget(content);
    m_playlistHeader->setObjectName(QStringLiteral("playlistHeader"));
    auto* playlistLayout = new QHBoxLayout(m_playlistHeader);
    playlistLayout->setContentsMargins(12, 5, 12, 5);
    m_playlistTitle = new QLabel(m_playlistHeader);
    m_playlistTitle->setTextFormat(Qt::PlainText);
    auto titleFont = m_playlistTitle->font();
    titleFont.setBold(true);
    m_playlistTitle->setFont(titleFont);
    m_playlistCount = new QLabel(m_playlistHeader);
    m_playlistCount->setObjectName(QStringLiteral("playlistSongCount"));
    playlistLayout->addWidget(m_playlistTitle);
    playlistLayout->addWidget(m_playlistCount);
    playlistLayout->addStretch();
    m_playlistPlay = new QPushButton(tr("Play"), m_playlistHeader);
    m_playlistPlay->setObjectName(QStringLiteral("playlistPlay"));
    m_playlistShuffle = new QPushButton(tr("Shuffle"), m_playlistHeader);
    for (auto* button : {m_playlistPlay, m_playlistShuffle}) {
        button->setStyleSheet(QStringLiteral(
            "QPushButton { background: palette(button); border: 1px solid palette(mid);"
            " border-radius: 12px; padding: 4px 12px; }"
            "QPushButton:hover { background: palette(midlight); }"));
        followThemeChanges(button);
        playlistLayout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, button] {
            playSidebarPlaylist(m_playlists->currentRow(), button == m_playlistShuffle);
        });
    }
    m_playlistHeader->hide();
    contentLayout->addWidget(m_playlistHeader);
    m_browseStack = new QStackedWidget(content);
    m_browseStack->setObjectName(QStringLiteral("browseStack"));
    m_browseStack->addWidget(m_table);
    m_summaryPage = new DeviceSummaryPage(m_syncAction, m_syncSettingsAction, m_ejectAction,
                                          {m_backupAction, m_backupsAction},
                                          {m_renameDeviceAction, m_reloadAction, m_rebuildAction, m_openAction},
                                          m_browseStack);
    m_browseStack->addWidget(m_summaryPage);
    contentLayout->addWidget(m_browseStack, 1);
    splitter->addWidget(content);
    connect(m_browseTabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index < 0 || !m_snapshot) return;
        const auto view = static_cast<BrowseView>(m_browseTabs->tabData(index).toInt());
        if (!m_snapshot->device.isLibrary) m_deviceRootSelected = view == BrowseView::DeviceSummary;
        showBrowseView(view, false);
        updateActions();
    });
    connect(m_summaryPage, &DeviceSummaryPage::conversionChanged, this, [this](bool convert, int bitrate) {
        if (!m_syncSettingsAction->isEnabled() || !m_deviceSnapshot) return;
        const auto ipod = m_deviceSnapshot;
        QMetaObject::invokeMethod(m_library, [library = m_library, ipod, convert, bitrate] {
            library->setSummaryConversion(ipod->device.backupKey, ipod->device.name, convert, bitrate);
        });
    });
    connect(m_summaryPage, &DeviceSummaryPage::soundCheckChanged, this, [](bool enabled) {
        auto preferences = Preferences::load();
        preferences.addOptions.setSoundCheck = enabled;
        preferences.save();
    });
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({270, 1050});

    // --- Empty state ---------------------------------------------------------
    m_emptyLabel = new QLabel(this);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setForegroundRole(QPalette::PlaceholderText);

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(m_emptyLabel);
    m_stack->addWidget(splitter);

    m_player = new NowPlayingBar(this);
    connect(m_player, &NowPlayingBar::currentTrackMenuRequested, this, &MainWindow::showPlayingTrackMenu);
    m_player->setCoverCache(m_coverCache);
    // The playing song's cover and title sit at the bottom of the sidebar.
    if (auto* sidebarLayout = qobject_cast<QVBoxLayout*>(m_playlists->parentWidget()->layout()))
        sidebarLayout->addWidget(m_player->infoCard());
    const auto addPlaybackAction = [this](const QString& label, const QKeySequence& shortcut, auto slot) {
        auto* action = m_controlsMenu->addAction(label, this, slot);
        action->setShortcut(shortcut);
        addAction(action);
        return action;
    };
    auto* play = addPlaybackAction(tr("Play"), Qt::Key_Space, [this] { m_player->togglePlayPause(); });
    auto* stop = addPlaybackAction(tr("Stop"), QKeySequence(Qt::CTRL | Qt::Key_Period),
                                   [this] { m_player->stop(); });
    auto* next = addPlaybackAction(tr("Next"), QKeySequence(Qt::CTRL | Qt::Key_Right),
                                   [this] { m_player->next(); });
    auto* previous = addPlaybackAction(tr("Previous"), QKeySequence(Qt::CTRL | Qt::Key_Left),
                                       [this] { m_player->previous(); });
    auto* recent = m_controlsMenu->addMenu(tr("Play Recent"));
    auto* reveal = addPlaybackAction(tr("Go to Current Song"), QKeySequence(Qt::CTRL | Qt::Key_L),
                                     &MainWindow::goToCurrentSong);
    constexpr int recentLimit = 10;
    for (int i = 0; i < recentLimit; ++i) {
        auto* action = recent->addAction(QString());
        connect(action, &QAction::triggered, this, [this, action] {
            m_player->playHistoryEntry(action->data().value<PlaybackQueue::Entry>());
        });
    }
    const auto refreshRecent = [this, recent] {
        const auto entries = m_player->playbackHistory(true);
        const auto actions = recent->actions();
        for (int i = 0; i < actions.size(); ++i) {
            auto* action = actions.at(i);
            action->setVisible(i < entries.size());
            if (i >= entries.size()) continue;
            const auto& entry = entries.at(i);
            const auto& track = entry.track;
            auto title = track.artist.isEmpty() ? track.title : tr("%1 — %2").arg(track.title, track.artist);
            action->setText(title.replace(u'&', QStringLiteral("&&")));
            action->setData(QVariant::fromValue(entry));
        }
        recent->setEnabled(!entries.isEmpty());
    };
    connect(m_player, &NowPlayingBar::currentTrackChanged, this, refreshRecent);
    refreshRecent();
    const auto refreshTransport = [this, play, stop, next, previous, reveal] {
        const bool active = m_player->currentTrackId() != 0;
        play->setText(m_player->isPlaying() ? tr("Pause") : tr("Play"));
        play->setEnabled(m_player->canPlay());
        for (auto* action : {stop, next, previous, reveal}) action->setEnabled(active);
    };
    connect(m_player, &NowPlayingBar::playbackStateChanged, this, refreshTransport);
    refreshTransport();

    m_controlsMenu->addSeparator();
    addPlaybackAction(tr("Increase Volume"), QKeySequence(Qt::CTRL | Qt::Key_Up),
                      [this] { m_player->adjustVolume(10); });
    addPlaybackAction(tr("Decrease Volume"), QKeySequence(Qt::CTRL | Qt::Key_Down),
                      [this] { m_player->adjustVolume(-10); });
    m_controlsMenu->addSeparator();
    auto* shuffleMenu = m_controlsMenu->addMenu(tr("Shuffle"));
    auto* shuffle = shuffleMenu->addAction(tr("Shuffle"), m_player, &NowPlayingBar::setShuffle);
    shuffle->setObjectName(QStringLiteral("shufflePlaybackAction"));
    shuffle->setCheckable(true);
    auto* repeatMenu = m_controlsMenu->addMenu(tr("Repeat"));
    auto* repeatGroup = new QActionGroup(repeatMenu);
    const QStringList repeatLabels{tr("Off"), tr("All"), tr("One")};
    for (int i = 0; i < repeatLabels.size(); ++i) {
        auto* action = repeatMenu->addAction(repeatLabels.at(i), this, [this, i] {
            m_player->setRepeat(static_cast<PlaybackQueue::Repeat>(i));
        });
        action->setCheckable(true);
        repeatGroup->addAction(action);
    }
    const auto updatePlaybackMenu = [this, shuffle, repeatGroup] {
        shuffle->setChecked(m_player->shuffled());
        repeatGroup->actions().at(int(m_player->repeat()))->setChecked(true);
    };
    connect(m_player, &NowPlayingBar::playbackOptionsChanged, this, updatePlaybackMenu);
    updatePlaybackMenu();
    // While a song plays, the now-playing card shows its cover (small, or large
    // on click), so the selected-song artwork panel steps aside.
    connect(m_player, &NowPlayingBar::currentTrackChanged, this, [this](quint64) {
        m_artwork->setVisible(selectionArtworkVisible());
    });

    auto* central = new QWidget(this);
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    m_macIpodWarning = new QLabel(
        tr("An iPod appears to be formatted for Mac (HFS+). Windows cannot read it. "
           "To use it on Windows, restore it with iTunes or Apple Devices. "
           "Restoring erases everything on the iPod. Copy your music off it on a Mac first."),
        central);
    m_macIpodWarning->setWordWrap(true);
    m_macIpodWarning->setObjectName(QStringLiteral("macIpodWarning"));
    m_macIpodWarning->setMargin(8);
    m_macIpodWarning->setFrameShape(QFrame::StyledPanel);
    m_macIpodWarning->hide();
    centralLayout->addWidget(m_macIpodWarning);
    centralLayout->addWidget(m_stack, 1);
    centralLayout->addWidget(m_player);
    setCentralWidget(central);

    m_statusLabel = new QLabel(this);
    statusBar()->addWidget(m_statusLabel, 1);
    m_modeLabel = new QLabel(this);
    m_modeLabel->setForegroundRole(QPalette::PlaceholderText);
    statusBar()->addPermanentWidget(m_modeLabel);
}

void MainWindow::connectSession() {
    m_coverCache->setDeviceLoader([session = m_session](const QList<quint64>& ids, int size) {
        QMetaObject::invokeMethod(session, [session, ids, size] { session->requestCovers(ids, size); });
    });
    connect(m_session, &DeviceSession::coversReady, m_coverCache, &CoverCache::deviceCoversLoaded);
    connect(m_session, &DeviceSession::opened, this, [this](const SnapshotPtr& snapshot) {
        const bool openingDevice = !m_loadingMountPoint.isEmpty();
        m_loadingMountPoint.clear();
        m_unreadableMountPoint.clear();
        showSnapshot(snapshot, m_selectDeviceOnOpen);
        m_selectDeviceOnOpen = false;
        const auto reveal = std::exchange(m_revealAfterDeviceLoad, 0);
        if (reveal && reveal == m_player->currentTrackId() && m_player->mountPoint() == snapshot->device.mountPoint) {
            if (m_revealBrowseView == BrowseView::Songs) goToCurrentSong();
            else revealTrackInBrowseView(false, snapshot->device.mountPoint, reveal, m_revealBrowseView);
        }
        if (m_librarySnapshot) {
            QMetaObject::invokeMethod(m_library, [library = m_library, snapshot] {
                library->importDeviceStats(snapshot);
            });
        }
        if (openingDevice && snapshot->device.canWrite) {
            m_syncOnConnectDevice = snapshot;
            planSyncOnConnect();
        }
    });
    connect(m_session, &DeviceSession::openFailed, this, [this](const QString& mountPoint, const QString& error) {
        m_loadingMountPoint.clear();
        m_unreadableMountPoint = mountPoint;
        m_selectDeviceOnOpen = false;
        m_revealAfterDeviceLoad = 0;
        clearDevice(tr("Could not read the iPod's database at %1:\n%2\n\n"
                          "If the iPod shows \u201cNo Music\u201d or its database is damaged, "
                          "Device \u2192 Rebuild Database can recover the songs from the music files on it.")
                           .arg(QDir::toNativeSeparators(mountPoint), error));
    });
    connect(m_session, &DeviceSession::rebuildScanned, this, &MainWindow::confirmRebuild);
    connect(m_session, &DeviceSession::artworkReady, this, [this](quint64 id, const QImage& image) {
        updateArtwork(false, id, image);
    });
    connect(m_session, &DeviceSession::progress, this, [this](const QString& message, int done, int total) {
        if (!m_progress) return;
        m_progress->setLabelText(message);
        m_progress->setMaximum(std::max(total, 0));
        m_progress->setValue(total > 0 ? done : 0);
    });
    connect(m_session, &DeviceSession::changesApplied, this,
            [this](const ChangeResult& result, const SnapshotPtr& snapshot) {
                const bool showDevice = !m_syncRunning || m_deviceSnapshot != nullptr;
                if (m_syncRunning) {
                    m_syncRunning = false;
                    finishLibraryJob();
                }
                endBusy();
                m_coverCache->invalidate(false, std::exchange(m_deviceCoverEdits, {}));
                if (snapshot && showDevice) showSnapshot(snapshot);
                if (!result.ok) {
                    showResultDetails(this, tr("Changes Not Saved"), result.message, result.warnings,
                                      QMessageBox::Critical);
                } else if (!result.warnings.isEmpty()) {
                    showResultDetails(this, tr("Done, with Some Problems"),
                                      tr("%1.\n\n%2 could not be processed; see the details.")
                                          .arg(result.message, plural(result.warnings.size(), "item", "items")),
                                      result.warnings, QMessageBox::Warning);
                } else {
                    // e.g. "1 song added · saved in 1.4 s". The per-stage
                    // breakdown goes to the debug log.
                    statusBar()->showMessage(
                        tr("%1 · saved in %2 s")
                            .arg(result.message, QLocale().toString(m_saveTimer.elapsed() / 1000.0, 'f', 1)),
                        10000);
                    qInfo("save timing: %s", qPrintable(result.timing));
                }
            });
    connect(m_session, &DeviceSession::backupFinished, this, [this](bool ok, const QString& message) {
        endBusy();
        if (ok) {
            statusBar()->showMessage(tr("Database backed up to %1").arg(QDir::toNativeSeparators(message)), 8000);
        } else {
            QMessageBox::warning(this, tr("Backup Failed"), message);
        }
    });
    connect(m_session, &DeviceSession::restoreFinished, this, [this](bool ok, const QString& message) {
        endBusy();
        if (ok) {
            QMessageBox::information(this, tr("Backup Restored"), message);
        } else {
            QMessageBox::critical(this, tr("Restore Failed"), message);
        }
    });
    connect(m_session, &DeviceSession::ejectFinished, this,
            [this](const QString& mountPoint, bool ok, const QString& message) {
                endBusy();
                if (ok) {
                    const int index = m_deviceCombo->findData(mountPoint);
                    if (index >= 0) m_deviceCombo->removeItem(index);
                    clearDevice(tr("It is now safe to disconnect your iPod."));
                    statusBar()->showMessage(tr("It is now safe to disconnect the iPod at %1.")
                                                 .arg(QDir::toNativeSeparators(mountPoint)),
                                             10000);
                    // Switch to another connected iPod, if there is one.
                    if (m_deviceCombo->count() > 0) {
                        m_deviceCombo->setCurrentIndex(0);
                        loadDevice(m_deviceCombo->itemData(0).toString(), !m_librarySnapshot);
                    }
                } else {
                    QMessageBox::warning(this, tr("Could Not Eject"), message);
                    loadDevice(mountPoint);
                }
            });
}

void MainWindow::connectLibrary() {
    connect(m_session, &DeviceSession::syncSaved, m_library, &LibrarySession::recordSyncLinks, Qt::QueuedConnection);
    connect(m_session, &DeviceSession::syncFinished, m_library, &LibrarySession::finishSync, Qt::QueuedConnection);
    connect(m_library, &LibrarySession::deviceStatsMessage, this, [this](const QString& message) {
        statusBar()->showMessage(message, 10000);
    });
    connect(m_library, &LibrarySession::syncPlanned, this, &MainWindow::previewSync);
    connect(m_library, &LibrarySession::summarySettingsRead, this,
            [this](const QString& key, const SyncSettings& settings) {
                if (!m_deviceSnapshot || m_deviceSnapshot->device.backupKey != key) return;
                m_summarySettingsKey = key;
                m_summaryPage->setOptions(settings);
                updateActions();
            });
    connect(m_library, &LibrarySession::syncSettingsRead, this,
            [this](const QString& key, const SyncSettings& settings) {
                auto ipod = std::exchange(m_syncSettingsDevice, {});
                updateActions();
                if (ipod && ipod->device.backupKey == key) editSyncSettings(ipod, settings);
            });
    connect(m_library, &LibrarySession::syncLinksFailed, this, [this](const QString& error) {
        auto* message = new QMessageBox(QMessageBox::Critical, tr("Could Not Save Sync Information"), error,
                                        QMessageBox::Ok, this);
        message->setAttribute(Qt::WA_DeleteOnClose);
        message->open();
    });
    connect(m_library, &LibrarySession::opened, this, [this](const SnapshotPtr& snapshot, const QStringList& folders) {
        m_libraryFolders = folders;
        showSnapshot(snapshot);
        Q_EMIT libraryStateChanged();
        if (const auto ipod = m_deviceSnapshot) {
            QMetaObject::invokeMethod(m_library, [library = m_library, ipod] {
                library->importDeviceStats(ipod);
            });
        }
        // Check the folders for new, changed and missing files in the
        // background, without a progress window.
        const bool needsVolumeTags = std::any_of(snapshot->tracks.cbegin(), snapshot->tracks.cend(),
                                               [](const Track& t) { return !t.volumeTagsChecked && !t.missing; });
        if ((!folders.isEmpty() || needsVolumeTags) && !m_libraryBusy) {
            startLibraryJob(tr("Checking library folders…"), true, true);
            QMetaObject::invokeMethod(m_library, &LibrarySession::rescan);
        }
        planSyncOnConnect();
    });
    connect(m_library, &LibrarySession::openFailed, this, [this](const QString& error) {
        const QString message = tr("Could not open the library. %1").arg(error);
        if (!m_snapshot && m_loadingMountPoint.isEmpty()) showEmptyState(message);
        statusBar()->showMessage(message, 10000);
    });
    connect(m_library, &LibrarySession::progress, this, [this](const QString& message, int done, int total) {
        if (!m_libraryProgress) return;
        m_libraryProgress->setLabelText(message);
        m_libraryProgress->setMaximum(std::max(total, 0));
        m_libraryProgress->setValue(total > 0 ? done : 0);
    });
    connect(m_library, &LibrarySession::scanFinished, this,
            [this](const LibraryScanResult& result, const SnapshotPtr& snapshot, const QStringList& folders) {
                m_libraryFolders = folders;
                if (m_librarySnapshot) m_coverCache->invalidate(true, ids(m_librarySnapshot->tracks));
                if (snapshot) showSnapshot(snapshot);
                const bool quiet = !m_quietLibraryMessage.isEmpty();
                finishLibraryJob();
                statusBar()->showMessage(result.message, 10000);
                if (!result.ok || (!quiet && !result.warnings.isEmpty())) {
                    showResultDetails(this, tr("Library Scan"), result.message, result.warnings, QMessageBox::Warning);
                }
                planSyncOnConnect();
            });
    connect(m_library, &LibrarySession::importFinished, this, [this](const LibraryImportResult& result,
                                                                    const SnapshotPtr& snapshot) {
        if (snapshot) showSnapshot(snapshot);
        finishLibraryJob();
        QString summary = result.message;
        summary += tr("\n\nSongs added: %1\nSongs with updated stats: %2\nPlaylists created: %3\nPlaylists updated: %4")
                       .arg(result.songsAdded).arg(result.statsUpdated)
                       .arg(result.playlistsCreated).arg(result.playlistsUpdated);
        summary += tr("\nMissing files: %1\nUnmatched entries: %2\nSkipped items: %3")
                       .arg(result.missing.size()).arg(result.unmatched.size()).arg(result.skipped.size());
        if (result.smartPlaylistsImported)
            summary += tr("\nSmart playlists imported: %1").arg(result.smartPlaylistsImported);
        if (result.matchedByDetails)
            summary += tr("\nMoved or converted songs matched by artist, title and album: %1")
                           .arg(result.matchedByDetails);
        QStringList details;
        const auto section = [&details](const QString& heading, const QStringList& items) {
            if (items.isEmpty()) return;
            if (!details.isEmpty()) details << QString();
            details << heading;
            for (const QString& item : items) details << QStringLiteral("    ") + item;
        };
        section(tr("Missing files (%1)").arg(result.missing.size()), result.missing);
        section(tr("Unmatched entries (%1)").arg(result.unmatched.size()), result.unmatched);
        section(tr("Skipped items (%1)").arg(result.skipped.size()), result.skipped);

        // A resizable dialog, not a QMessageBox: the lists of paths can be long.
        QDialog box(this);
        box.setWindowTitle(tr("Library Import"));
        box.setSizeGripEnabled(true);
        auto* layout = new QVBoxLayout(&box);
        auto* text = new QLabel(summary, &box);
        text->setTextFormat(Qt::PlainText);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(text);
        if (!details.isEmpty()) {
            auto* list = new QPlainTextEdit(details.join(u'\n'), &box);
            list->setReadOnly(true);
            list->setLineWrapMode(QPlainTextEdit::NoWrap);
            layout->addWidget(list, 1);
        }
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &box);
        connect(buttons, &QDialogButtonBox::accepted, &box, &QDialog::accept);
        layout->addWidget(buttons);
        if (!details.isEmpty()) box.resize(760, 520);
        box.exec();
        planSyncOnConnect();
    });
    connect(m_library, &LibrarySession::organizationPreviewed, this, [this](const QList<LibraryMove>& moves) {
        // Keep library operations disabled while the preview is open.
        if (m_libraryProgress) m_libraryProgress->hide();
        if (moves.isEmpty()) {
            finishLibraryJob();
            QMessageBox::information(this, tr("Organize Library"), tr("No library files need to be moved."));
            planSyncOnConnect();
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Organize Library"));
        dialog.setSizeGripEnabled(true);
        auto* layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel(tr("%n file(s) will be renamed or moved on disk.", nullptr, moves.size()),
                                     &dialog));
        QStringList paths;
        paths.reserve(moves.size());
        for (const LibraryMove& move : moves)
            paths << tr("%1 → %2").arg(QDir::toNativeSeparators(move.source), QDir::toNativeSeparators(move.target));
        auto* list = new QPlainTextEdit(paths.join(u'\n'), &dialog);
        list->setReadOnly(true);
        list->setLineWrapMode(QPlainTextEdit::NoWrap);
        layout->addWidget(list, 1);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
        auto* organize = buttons->addButton(tr("Organize"), QDialogButtonBox::AcceptRole);
        organize->setAutoDefault(false);
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);
        dialog.resize(760, 520);
        const bool confirmed = dialog.exec() == QDialog::Accepted;
        finishLibraryJob();
        if (confirmed) {
            startLibraryJob(tr("Organizing library…"));
            QMetaObject::invokeMethod(m_library, [session = m_library, moves] { session->organizeLibrary(moves); });
        } else {
            planSyncOnConnect();
        }
    });
    connect(m_library, &LibrarySession::libraryOrganized, this, [this](const ChangeResult& result,
                                                                         const SnapshotPtr& snapshot) {
        if (snapshot) showSnapshot(snapshot);
        finishLibraryJob();
        showResultDetails(this, tr("Organize Library"), result.message, result.warnings,
                          result.ok ? QMessageBox::Information : QMessageBox::Warning);
        planSyncOnConnect();
    });
    connect(m_library, &LibrarySession::duplicatesRemoved, this, [this](const ChangeResult& result,
                                                                         const SnapshotPtr& snapshot) {
        if (snapshot) showSnapshot(snapshot);
        finishLibraryJob();
        showResultDetails(this, tr("Remove Extra Copies"), result.message, result.warnings,
                          result.ok && result.warnings.isEmpty() ? QMessageBox::Information : QMessageBox::Warning);
        planSyncOnConnect();
    });
    connect(m_library, &LibrarySession::changesApplied, this, [this](const ChangeResult& result,
                                                                    const SnapshotPtr& snapshot) {
        m_coverCache->invalidate(true, std::exchange(m_libraryCoverEdits, {}));
        if (snapshot) showSnapshot(snapshot);
        finishLibraryJob();
        statusBar()->showMessage(result.message, 10000);
        if (!result.ok || !result.warnings.isEmpty()) {
            showResultDetails(this, tr("Library Changes"), result.message, result.warnings, QMessageBox::Warning);
        }
        planSyncOnConnect();
    });
    connect(m_library, &LibrarySession::volumeAnalyzed, this, [this](const ChangeResult& result,
                                                                    const SnapshotPtr& snapshot) {
        if (snapshot) showSnapshot(snapshot);
        finishLibraryJob();
        statusBar()->showMessage(result.message, 10000);
        if (!result.ok || !result.warnings.isEmpty())
            showResultDetails(this, tr("Analyze Volume"), result.message, result.warnings, QMessageBox::Warning);
        planSyncOnConnect();
    });
    connect(m_library, &LibrarySession::artworkChecked, this, [this](int, const SnapshotPtr& snapshot) {
        if (snapshot) showSnapshot(snapshot);
        finishLibraryJob();
        if (auto selected = std::exchange(m_pendingArtworkSelection, std::nullopt))
            showArtworkDialog(m_librarySnapshot, *selected);
    });
    connect(m_library, &LibrarySession::updated, this, [this](const SnapshotPtr& snapshot) {
        if (snapshot) showSnapshot(snapshot);
    });
    connect(m_library, &LibrarySession::artworkReady, this, [this](quint64 id, const QImage& image) {
        updateArtwork(true, id, image);
    });
}

// --- Device lifecycle -------------------------------------------------------

void MainWindow::onIpodConnected(const QString& mountPoint) {
    if (m_deviceCombo->findData(mountPoint) < 0) {
        m_deviceCombo->addItem(QDir::toNativeSeparators(mountPoint), mountPoint);
    }
    // Auto-open the first iPod; others can be chosen from the combo box.
    if (!m_deviceSnapshot && m_loadingMountPoint.isEmpty() && !m_busy) {
        m_deviceCombo->setCurrentIndex(m_deviceCombo->findData(mountPoint));
        loadDevice(mountPoint, QSettings().value(QStringLiteral("source"), QStringLiteral("Library")) !=
                                   QStringLiteral("Library"));
    }
    updateActions();
}

void MainWindow::onIpodDisconnected(const QString& mountPoint) {
    const int index = m_deviceCombo->findData(mountPoint);
    if (index >= 0) m_deviceCombo->removeItem(index);

    if (m_deviceSnapshot && m_deviceSnapshot->device.mountPoint == mountPoint) {
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->close(); });
        clearDevice(tr("The iPod was disconnected."));
        if (m_deviceCombo->count() > 0) {
            m_deviceCombo->setCurrentIndex(0);
            loadDevice(m_deviceCombo->itemData(0).toString(), !m_librarySnapshot);
        }
    }
}


void MainWindow::openFolder() {
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Choose the folder that contains iPod_Control"));
    if (!dir.isEmpty()) openPath(dir);
}

void MainWindow::openPath(const QString& path) {
    const QString dir = QDir::fromNativeSeparators(path);
    if (!IpodDatabase::looksLikeIpod(dir)) {
        QMessageBox::warning(this, tr("Not an iPod"),
                             tr("No iPod_Control folder with a database or music was found in\n%1")
                                 .arg(QDir::toNativeSeparators(dir)));
        return;
    }
    loadDevice(dir);
}

void MainWindow::loadDevice(const QString& mountPoint, bool selectSource) {
    if (mountPoint.isEmpty() || m_busy || !m_loadingMountPoint.isEmpty()) return;
    m_loadingMountPoint = mountPoint;
    m_selectDeviceOnOpen = selectSource;
    m_unreadableMountPoint.clear();
    clearDevice(tr("Reading %1…").arg(QDir::toNativeSeparators(mountPoint)));
    QMetaObject::invokeMethod(m_session, [s = m_session, mountPoint] { s->open(mountPoint); });
}

void MainWindow::clearDevice(const QString& message) {
    if (m_deviceSnapshot && m_player->usesMountPoint(m_deviceSnapshot->device.mountPoint)) m_player->stop();
    if (m_snapshot == m_deviceSnapshot) m_snapshot = m_librarySnapshot;
    m_deviceSnapshot.reset();
    m_coverCache->clearDevice();
    m_onDeviceTrackIds.clear();
    m_groupedSnapshots[1].reset();
    m_groupedAlbums[1].clear();
    m_browseTrackIndexes[1].clear();
    for (int i = 0; i < 5; ++i) {
        delete std::exchange(m_browsePages[1][i], nullptr);
        m_browsePageSnapshots[1][i].reset();
    }
    m_summarySettingsKey.clear();
    m_summaryPage->clearOptions();
    m_deviceRootSelected = true;
    m_deviceView = m_browseSettings.options().deviceSummary ? BrowseView::DeviceSummary : BrowseView::Songs;
    m_syncOnConnectDevice.reset();
    rebuildSidebar();
    if (!m_snapshot) {
        m_displayedSnapshot.reset();
        m_model->clear();
        showEmptyState(message);
    } else {
        statusBar()->showMessage(message, 10000);
    }
    updateActions();
}

void MainWindow::showSnapshot(const SnapshotPtr& snapshot, bool selectSource) {
    SnapshotPtr& source = snapshot->device.isLibrary ? m_librarySnapshot : m_deviceSnapshot;
    if (!m_snapshot || m_snapshot == source || selectSource) m_snapshot = snapshot;
    if (selectSource) QSettings().setValue(QStringLiteral("source"), QStringLiteral("iPod"));
    if (source != snapshot) {
        auto& indexes = m_browseTrackIndexes[snapshot->device.isLibrary ? 0 : 1];
        indexes.clear();
        indexes.reserve(snapshot->tracks.size());
        for (int i = 0; i < snapshot->tracks.size(); ++i) indexes.insert(snapshot->tracks.at(i).id, i);
    }
    source = snapshot;
    m_onDeviceTrackIds.clear();
    if (m_librarySnapshot && m_deviceSnapshot) {
        QHash<QString, QList<DuplicateTrackIdentity>> copied;
        for (const auto& track : m_deviceSnapshot->tracks) {
            if (track.missing) continue;
            const DuplicateTrackIdentity identity(track);
            if (!identity.key.isEmpty()) copied[identity.key].append(identity);
        }
        for (const auto& track : m_librarySnapshot->tracks) {
            if (track.missing) continue;
            const DuplicateTrackIdentity identity(track);
            const auto candidates = copied.constFind(identity.key);
            if (candidates != copied.cend() && std::any_of(candidates->cbegin(), candidates->cend(),
                    [&identity](const DuplicateTrackIdentity& candidate) { return identity.matches(candidate); }))
                m_onDeviceTrackIds.insert(track.id);
        }
    }
    rebuildSidebar();

    const DeviceInfo& d = snapshot->device;
    if (const int index = m_deviceCombo->findData(d.mountPoint); index >= 0) {
        const QString path = QDir::toNativeSeparators(d.mountPoint);
        m_deviceCombo->setItemText(index, d.name.isEmpty() ? path : tr("%1 (%2)").arg(d.name, path));
    }
}

void MainWindow::buildViewMenu() {
    auto* viewMenu = menuBar()->addMenu(tr("&View"));
    auto* showViews = viewMenu->addMenu(tr("Show Views"));
    for (const auto view : libraryBrowseViews) {
        auto* action = showViews->addAction(browseViewName(view));
        action->setCheckable(true);
        action->setEnabled(view != BrowseView::Songs);
        const auto refresh = [this, action, view] {
            const QSignalBlocker block(action);
            action->setChecked(m_browseSettings.options().visible(view));
        };
        refresh();
        connect(&m_browseSettings, &BrowseSettings::changed, action, refresh);
        connect(action, &QAction::toggled, this, [this, view](bool visible) {
            auto options = m_browseSettings.options();
            options.setVisible(view, visible);
            m_browseSettings.setOptions(options);
        });
    }
    const auto choices = [this, viewMenu](const QString& title, const QStringList& labels, auto member) {
        auto* menu = viewMenu->addMenu(title);
        using Value = decltype(BrowseSettings::Options{}.*member);
        auto* group = new QActionGroup(menu);
        for (int i = 0; i < labels.size(); ++i) {
            auto* action = group->addAction(menu->addAction(labels[i]));
            action->setCheckable(true);
            const auto refresh = [this, action, member, i] {
                action->setChecked(static_cast<int>(m_browseSettings.options().*member) == i);
            };
            refresh();
            connect(&m_browseSettings, &BrowseSettings::changed, action, refresh);
            connect(action, &QAction::triggered, this, [this, member, i] {
                auto options = m_browseSettings.options();
                options.*member = static_cast<std::remove_cvref_t<Value>>(i);
                m_browseSettings.setOptions(options);
            });
        }
    };
    choices(tr("Navigation"), {tr("Sidebar"), tr("Switcher")}, &BrowseSettings::Options::navigation);
    choices(tr("Open Albums"), {tr("Below Row"), tr("Separate Page")}, &BrowseSettings::Options::albumOpen);
    choices(tr("Album Sort"), {tr("Artist"), tr("Title"), tr("Year"), tr("Recently Added")},
            &BrowseSettings::Options::albumSort);
    viewMenu->addSeparator();
    const auto zoom = [this, viewMenu](const QString& title, const QKeySequence& shortcut, int step) {
        auto* action = viewMenu->addAction(title);
        action->setShortcut(shortcut);
        connect(action, &QAction::triggered, this, [this, step] {
            auto options = m_browseSettings.options();
            options.coverSize += step;
            m_browseSettings.setOptions(options);
        });
    };
    zoom(tr("Zoom Covers In"), QKeySequence(Qt::CTRL | Qt::Key_Equal), 10);
    zoom(tr("Zoom Covers Out"), QKeySequence(Qt::CTRL | Qt::Key_Minus), -10);
}

QWidget* MainWindow::createBrowsePage(BrowseView view, bool library) {
    const auto wire = [this, library](auto* page) {
        using Page = std::remove_pointer_t<decltype(page)>;
        connect(page, &Page::selectionChanged, this, &MainWindow::updateActions);
        connect(page, &Page::playRequested, this, &MainWindow::playBrowseTracks);
        connect(page, &Page::addToDeviceRequested, this, [this, library](const auto& ids) {
            if (library) addLibrarySongsToIpod(ids, 0);
        });
        connect(page, &Page::findArtworkRequested, this, [this, library](const auto& ids) {
            if (!library) return;
            const QScopedValueRollback selection(m_browseActionIds, std::optional(ids));
            findArtwork(true);
        });
        connect(page, &Page::contextMenuRequested, this, [this](const auto& ids, QPoint pos) {
            {
                const QScopedValueRollback selection(m_browseActionIds, std::optional(ids));
                updateActions();
                showTrackMenuAt(pos);
            }
            updateActions();
        });
    };
    QWidget* page;
    if (view == BrowseView::Artists || view == BrowseView::Genres) {
        auto* category = new AlbumCategoryPage(m_coverCache, view, m_browseStack);
        wire(category);
        page = category;
    } else {
        auto* grid = new AlbumGridView(m_coverCache, m_browseStack);
        wire(grid);
        const auto apply = [this, grid, view] {
            const auto& options = m_browseSettings.options();
            grid->setCoverSize(options.coverSize);
            grid->setSort(view == BrowseView::RecentlyAdded ? AlbumGridView::Sort::RecentlyAdded
                                                           : static_cast<AlbumGridView::Sort>(options.albumSort));
            grid->setOpenMode(static_cast<AlbumGridView::OpenMode>(options.albumOpen));
        };
        connect(&m_browseSettings, &BrowseSettings::changed, grid, apply);
        apply();
        page = grid;
        if (view == BrowseView::RecentlyAdded) {
            page = new QWidget(m_browseStack);
            auto* layout = new QVBoxLayout(page);
            layout->addWidget(new QLabel(tr("Recently added albums"), page));
            layout->addWidget(grid, 1);
        }
    }
    page->addAction(m_deleteAction);
    page->addAction(m_removeFromPlaylistAction);
    return page;
}

static AlbumGridView* browseGrid(QWidget* page) {
    if (!page) return nullptr;
    if (auto* grid = qobject_cast<AlbumGridView*>(page)) return grid;
    return page->findChild<AlbumGridView*>();
}

void MainWindow::filterBrowsePage(const QString& text) {
    auto* page = m_browseStack->currentWidget();
    if (auto* category = qobject_cast<AlbumCategoryPage*>(page)) category->setFilterText(text);
    else if (auto* grid = browseGrid(page)) grid->setFilterText(text);
}

bool MainWindow::songsViewActive() const {
    return m_browseStack && m_browseStack->currentWidget() == m_table;
}

void MainWindow::refreshSummaryOptions() {
    if (!m_deviceSnapshot || !m_librarySnapshot || !m_library) return;
    const QString key = m_deviceSnapshot->device.backupKey;
    QMetaObject::invokeMethod(m_library, [library = m_library, key] { library->readSyncSettings(key, true); });
}

void MainWindow::showBrowseView(BrowseView view, bool playlist) {
    const bool library = m_snapshot->device.isLibrary;
    const auto& options = m_browseSettings.options();
    if (!playlist) {
        if (library) m_libraryView = view;
        else m_deviceView = view;
        if (!m_rebuildingSidebar) m_browseSettings.rememberView(view);
    }

    QWidget* page = m_table;
    if (view == BrowseView::DeviceSummary) {
        m_summaryPage->setDevice(*m_snapshot);
        m_summaryPage->setSoundCheck(Preferences::load().addOptions.setSoundCheck);
        refreshSummaryOptions();
        page = m_summaryPage;
    } else if (view != BrowseView::Songs) {
        auto*& browsePage = m_browsePages[library ? 0 : 1][static_cast<int>(view)];
        if (!browsePage) {
            browsePage = createBrowsePage(view, library);
            m_browseStack->addWidget(browsePage);
        }
        page = browsePage;
        const int source = library ? 0 : 1;
        auto& displayed = m_browsePageSnapshots[source][static_cast<int>(view)];
        if (displayed != m_snapshot) {
            if (m_groupedSnapshots[source] != m_snapshot) {
                m_groupedAlbums[source] = groupAlbums(*m_snapshot);
                m_groupedSnapshots[source] = m_snapshot;
            }
            auto albums = m_groupedAlbums[source];
            if (auto* category = qobject_cast<AlbumCategoryPage*>(page)) {
                category->setAlbums(albums, m_snapshot);
            } else if (auto* grid = browseGrid(page)) {
                if (view == BrowseView::RecentlyAdded) {
                    QHash<quint64, QDateTime> added;
                    for (const auto& track : m_snapshot->tracks) added.insert(track.id, track.added);
                    QHash<quint64, QDateTime> dates;
                    for (const auto& album : albums) {
                        QDateTime date;
                        for (quint64 id : album.trackIds) date = qMax(date, added.value(id));
                        dates.insert(album.trackIds.first(), date);
                    }
                    const auto cutoff = QDateTime::currentDateTime().addDays(-90);
                    const auto recent = [&dates, &cutoff](const AlbumGroup& album) {
                        return dates.value(album.trackIds.first()) >= cutoff;
                    };
                    if (std::count_if(albums.cbegin(), albums.cend(), recent) >= 12) {
                        albums.removeIf([&recent](const AlbumGroup& album) { return !recent(album); });
                    } else if (albums.size() > 50) {
                        std::partial_sort(albums.begin(), albums.begin() + 50, albums.end(),
                                          [&dates](const AlbumGroup& a, const AlbumGroup& b) {
                            return dates.value(a.trackIds.first()) > dates.value(b.trackIds.first());
                        });
                        albums.resize(50);
                    }
                }
                grid->setAlbums(std::move(albums), *m_snapshot, library);
            }
            displayed = m_snapshot;
        }
    }
    m_browseStack->setCurrentWidget(page);
    m_playlistHeader->hide();
    if (!library && !playlist && view == BrowseView::Songs) {
        const auto& lists = m_snapshot->playlists;
        const auto master = std::find_if(lists.cbegin(), lists.cend(), [](const Playlist& list) {
            return list.kind == Playlist::Kind::Master;
        });
        if (master != lists.cend()) {
            updatePlaylistHeader(*master);
            m_playlistTitle->setText(tr("Songs"));
        }
    }
    m_artwork->setVisible(selectionArtworkVisible());
    filterBrowsePage(m_search->text());
    updateActions();

    const QSignalBlocker block(m_browseTabs);
    const bool switcher = !playlist && options.navigation == BrowseNavigation::Switcher;
    m_browseTabs->setVisible(switcher);
    if (switcher) {
        QList<BrowseView> entries;
        const auto addTab = [&entries, &options, view](BrowseView entry) {
            if (options.visible(entry) || entry == view) entries.append(entry);
        };
        if (library) {
            for (const auto entry : libraryBrowseViews) addTab(entry);
        } else {
            for (const auto entry : {BrowseView::DeviceSummary, BrowseView::Albums, BrowseView::Artists,
                                    BrowseView::Songs, BrowseView::Genres, BrowseView::RecentlyAdded}) addTab(entry);
        }
        bool sameTabs = m_browseTabs->count() == entries.size();
        for (int i = 0; sameTabs && i < entries.size(); ++i)
            sameTabs = m_browseTabs->tabData(i).toInt() == static_cast<int>(entries[i]);
        if (!sameTabs) {
            while (m_browseTabs->count()) m_browseTabs->removeTab(0);
            for (const auto entry : entries) {
                const int tab = m_browseTabs->addTab(browseViewName(entry));
                m_browseTabs->setTabData(tab, static_cast<int>(entry));
            }
        }
        m_browseTabs->setCurrentIndex(entries.indexOf(view));
    }
    updateStatus();
}

void MainWindow::rebuildSidebar() {
    using Icon = PlaylistSidebar::Icon;
    const auto& options = m_browseSettings.options();
    const auto* previous = m_playlists->currentItem();
    const auto previousPlaylist = previous && !previous->data(PlaylistSidebar::BrowseViewRole).isValid() &&
                                  m_snapshot && previous->data(PlaylistSidebar::LibraryRole).toBool() ==
                                                    m_snapshot->device.isLibrary
                                  ? previous->data(PlaylistSidebar::PlaylistIndexRole) : QVariant{};
    const auto previousIdentity = previousPlaylist.isValid() ? previous->data(PlaylistSidebar::PlaylistIdRole)
                                                             : QVariant{};
    const auto previousKind = previousPlaylist.isValid() ? previous->data(PlaylistSidebar::PlaylistKindRole)
                                                         : QVariant{};
    int selected = -1;
    int playlistSelection = -1;
    {
        const QSignalBlocker block(m_playlists);
        m_playlists->clear();
        const auto add = [this, &selected, &playlistSelection, &options, &previousIdentity, &previousKind](
                             const SnapshotPtr& source, int index, const QString& text, Icon icon,
                             bool indent, QVariant browse = {}, bool deviceRow = false) {
            const auto& playlist = source->playlists[index];
            const auto& device = source->device;
            const bool master = playlist.kind == Playlist::Kind::Master;
            auto* item = new QListWidgetItem(text, m_playlists);
            item->setData(PlaylistSidebar::DeviceChildRole, indent);
            item->setData(PlaylistSidebar::IconRole, static_cast<int>(icon));
            item->setData(PlaylistSidebar::PlaylistIndexRole, index);
            item->setData(PlaylistSidebar::PlaylistIdRole, QVariant::fromValue(playlist.id));
            item->setData(PlaylistSidebar::PlaylistKindRole, static_cast<int>(playlist.kind));
            const bool deviceSongs = !source->device.isLibrary && !deviceRow && browse.isValid() &&
                                     browse.toInt() == static_cast<int>(BrowseView::Songs);
            item->setData(PlaylistSidebar::PlayableRole, deviceSongs || playlist.kind == Playlist::Kind::Normal ||
                                                                       playlist.kind == Playlist::Kind::Smart);
            item->setData(PlaylistSidebar::EditableRole, playlist.isEditable());
            item->setData(PlaylistSidebar::LibraryRole, device.isLibrary);
            item->setData(PlaylistSidebar::MasterRole, master);
            item->setData(PlaylistSidebar::WritableRole, device.canWrite);
            item->setData(PlaylistSidebar::MountPointRole, device.mountPoint);
            item->setData(PlaylistSidebar::BrowseViewRole, browse);
            item->setData(PlaylistSidebar::DeviceRowRole, deviceRow);
            item->setToolTip(deviceRow ? tr("%1 · Eject using the button on this row").arg(text)
                                       : playlist.kind == Playlist::Kind::Smart
                                             ? tr("Smart playlist · %1").arg(songs(static_cast<int>(playlist.trackIndexes.size())))
                                             : songs(static_cast<int>(playlist.trackIndexes.size())));
            auto font = item->font().resolve(m_playlists->font());
            font.setBold(deviceRow || (master && options.navigation == BrowseNavigation::Switcher));
            font.setItalic(playlist.kind == Playlist::Kind::Duplicates);
            item->setFont(font);

            if (source != m_snapshot) return;
            if (!browse.isValid() && previousIdentity.isValid() && previousIdentity.toULongLong() == playlist.id &&
                previousKind.toInt() == static_cast<int>(playlist.kind)) {
                playlistSelection = m_playlists->row(item);
            }
            if (browse.isValid()) {
                const auto preferred = device.isLibrary ? m_libraryView : m_deviceView;
                if (browse.toInt() == static_cast<int>(preferred) ||
                    (options.navigation == BrowseNavigation::Switcher && master) ||
                    (deviceRow && m_deviceRootSelected)) {
                    selected = m_playlists->row(item);
                }
            }
        };
        const auto masterIndex = [](const SnapshotPtr& source) {
            if (!source) return -1;
            for (int i = 0; i < source->playlists.size(); ++i)
                if (source->playlists[i].kind == Playlist::Kind::Master) return i;
            return -1;
        };
        const auto addBrowse = [&add, &options](const SnapshotPtr& source, int index, BrowseView view, bool indent) {
            if (!options.visible(view)) return;
            auto icon = Icon::Note;
            switch (view) {
            case BrowseView::RecentlyAdded: icon = Icon::Clock; break;
            case BrowseView::Artists: icon = Icon::Person; break;
            case BrowseView::Albums: icon = Icon::Albums; break;
            case BrowseView::Genres: icon = Icon::Tag; break;
            default: break;
            }
            add(source, index, browseViewName(view), icon, indent, static_cast<int>(view));
        };

        const auto library = m_librarySnapshot;
        const int libraryMaster = masterIndex(library);
        const bool switcher = options.navigation == BrowseNavigation::Switcher;
        if (!options.visible(m_libraryView)) m_libraryView = BrowseView::Songs;
        if (m_deviceRootSelected && options.navigation == BrowseNavigation::Sidebar)
            m_deviceView = options.deviceSummary ? BrowseView::DeviceSummary : BrowseView::Songs;
        if (!options.visible(m_deviceView)) m_deviceView = BrowseView::Songs;
        if (libraryMaster >= 0) {
            m_playlists->addSection(tr("Library"), QStringLiteral("browse/librarySectionExpanded"));
            if (switcher) {
                add(library, libraryMaster, tr("Library"), Icon::Note, false,
                    static_cast<int>(m_libraryView));
            } else {
                for (const auto view : libraryBrowseViews) addBrowse(library, libraryMaster, view, false);
            }
            for (int i = 0; i < library->playlists.size(); ++i) {
                const auto& playlist = library->playlists[i];
                if (playlist.kind == Playlist::Kind::Duplicates)
                    add(library, i, playlist.name, Icon::Duplicates, false);
            }
        }

        const auto device = m_deviceSnapshot;
        const int deviceMaster = masterIndex(device);
        if (deviceMaster >= 0) {
            m_playlists->addSection(tr("Devices"), QStringLiteral("browse/devicesSectionExpanded"));
            const QString name = device->device.name.isEmpty() ? tr("iPod") : device->device.name;
            const auto root = options.deviceSummary ? BrowseView::DeviceSummary : BrowseView::Songs;
            const int rootRow = m_playlists->count();
            add(device, deviceMaster, name, Icon::Device, false, static_cast<int>(root), true);
            m_playlists->setDeviceRoot(m_playlists->item(rootRow));
            if (!switcher) {
                for (const auto view : {BrowseView::Albums, BrowseView::Artists, BrowseView::Songs,
                                        BrowseView::Genres, BrowseView::RecentlyAdded})
                    addBrowse(device, deviceMaster, view, true);
                if (m_snapshot == device && m_deviceRootSelected)
                    selected = rootRow;
            }
            for (int i = 0; i < device->playlists.size(); ++i) {
                const auto& playlist = device->playlists[i];
                if (i == deviceMaster) continue;
                const auto icon = playlist.kind == Playlist::Kind::Duplicates ? Icon::Duplicates
                                : playlist.kind == Playlist::Kind::Smart ? Icon::Smart : Icon::Playlist;
                add(device, i, playlist.name, icon, true);
            }
        }

        if (library) {
            m_playlists->addSection(tr("Playlists"), QStringLiteral("browse/playlistsSectionExpanded"));
            for (int i = 0; i < library->playlists.size(); ++i) {
                const auto& playlist = library->playlists[i];
                if (i == libraryMaster || playlist.kind == Playlist::Kind::Duplicates) continue;
                add(library, i, playlist.name,
                    playlist.kind == Playlist::Kind::Smart ? Icon::Smart : Icon::Playlist, false);
            }
        }

        if (playlistSelection >= 0) selected = playlistSelection;
        m_playlists->setCurrentRow(selected);
        m_playlists->applyExpansion();
    }
    if (selected >= 0) {
        const QScopedValueRollback rebuilding(m_rebuildingSidebar, true);
        selectPlaylist(selected);
    }
}

void MainWindow::showEmptyState(const QString& message) {
    m_emptyLabel->setText(message);
    m_stack->setCurrentIndex(0);
    m_statusLabel->clear();
    m_modeLabel->clear();
    m_artwork->clear();
    m_artwork->hide();
    setWindowTitle(QStringLiteral("mamPod"));
}

// --- Selection helpers --------------------------------------------------------

const Playlist* MainWindow::currentPlaylist() const {
    if (!m_snapshot || !songsViewActive()) return nullptr;
    const QListWidgetItem* item = m_playlists->currentItem();
    if (!item) return nullptr;
    const int index = item->data(PlaylistSidebar::PlaylistIndexRole).toInt();
    return index >= 0 && index < m_snapshot->playlists.size() ? &m_snapshot->playlists[index] : nullptr;
}

QVector<Track> MainWindow::selectedTracks() const {
    QVector<Track> result;
    if (!m_snapshot) return result;
    if (m_browseActionIds) return tracksForIds(*m_browseActionIds);
    if (!songsViewActive()) {
        auto* page = m_browseStack->currentWidget();
        if (auto* category = qobject_cast<AlbumCategoryPage*>(page)) return tracksForIds(category->selectedTrackIds());
        if (auto* grid = browseGrid(page)) return tracksForIds(grid->selectedTrackIds());
        return result;
    }
    QModelIndexList rows = m_table->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    for (const QModelIndex& index : rows) {
        if (const Track* t = m_model->trackAt(m_proxy->mapToSource(index).row())) result.append(*t);
    }
    return result;
}

QVector<Track> MainWindow::tracksForIds(const QList<quint64>& trackIds) const {
    QVector<Track> tracks;
    if (!m_snapshot) return tracks;
    tracks.reserve(trackIds.size());
    for (quint64 id : trackIds) {
        const int index = m_browseTrackIndexes[m_snapshot->device.isLibrary ? 0 : 1].value(id, -1);
        if (index >= 0) tracks.append(m_snapshot->tracks.at(index));
    }
    return tracks;
}

void MainWindow::playBrowseTracks(const QList<quint64>& trackIds, int start, bool shuffle) {
    auto tracks = tracksForIds(trackIds);
    if (tracks.isEmpty()) return;
    m_player->playQueue(tracks, qBound(0, start, int(tracks.size()) - 1), m_snapshot->device.mountPoint, shuffle);
}

QVector<Track> MainWindow::visibleTracks() const {
    QVector<Track> result;
    const int rows = m_proxy->rowCount();
    result.reserve(rows);
    for (int r = 0; r < rows; ++r) {
        if (const Track* t = m_model->trackAt(m_proxy->mapToSource(m_proxy->index(r, 0)).row())) result.append(*t);
    }
    return result;
}

QList<quint64> MainWindow::ids(const QVector<Track>& tracks) const {
    QList<quint64> out;
    out.reserve(tracks.size());
    for (const Track& t : tracks) out << t.id;
    return out;
}

// --- Actions -----------------------------------------------------------------

void MainWindow::goToCurrentSong() {
    const auto id = m_player->currentTrackId();
    if (!id) return;
    const auto mountPoint = m_player->mountPoint();
    const bool library = mountPoint.isEmpty();
    const auto source = library ? m_librarySnapshot : m_deviceSnapshot;
    if (!library && (!source || source->device.mountPoint != mountPoint)) {
        const int device = m_deviceCombo->findData(mountPoint);
        if (device >= 0 && !m_busy && m_loadingMountPoint.isEmpty()) {
            m_revealAfterDeviceLoad = id;
            m_revealBrowseView = BrowseView::Songs;
            m_deviceCombo->setCurrentIndex(device);
            loadDevice(mountPoint);
        }
        return;
    }
    if (!source) return;

    const auto selectTrack = [this, id] {
        for (int row = 0; row < m_model->rowCount(); ++row) {
            const auto* track = m_model->trackAt(row);
            if (!track || track->id != id) continue;
            const auto sourceIndex = m_model->index(row, 0);
            auto index = m_proxy->mapFromSource(sourceIndex);
            if (!index.isValid()) {
                m_search->clear();
                index = m_proxy->mapFromSource(sourceIndex);
            }
            if (!index.isValid()) return false;
            m_table->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            m_table->scrollTo(index, QAbstractItemView::PositionAtCenter);
            m_table->setFocus();
            return true;
        }
        return false;
    };
    if (m_snapshot == source && songsViewActive() && selectTrack()) return;
    if (selectSourceBrowseView(library, BrowseView::Songs)) selectTrack();
}

bool MainWindow::selectSourceBrowseView(bool library, BrowseView view) {
    const bool switcher = m_browseSettings.options().navigation == BrowseNavigation::Switcher;
    int selected = -1;
    for (int row = 0; row < m_playlists->count(); ++row) {
        const auto* item = m_playlists->item(row);
        if (!item->data(PlaylistSidebar::MasterRole).toBool() ||
            item->data(PlaylistSidebar::LibraryRole).toBool() != library) continue;
        const auto entry = item->data(PlaylistSidebar::BrowseViewRole);
        if (!entry.isValid()) continue;
        const bool root = item->data(PlaylistSidebar::DeviceRowRole).toBool();
        if (switcher || (!root && entry.toInt() == int(view))) {
            selected = row;
            break;
        }
        if (root || entry.toInt() == int(BrowseView::Songs)) selected = row;
    }
    if (selected < 0) return false;
    const auto entry = m_playlists->item(selected)->data(PlaylistSidebar::BrowseViewRole);
    if (m_playlists->currentRow() != selected) m_playlists->setCurrentRow(selected);
    if ((library ? m_libraryView : m_deviceView) != view || entry.toInt() != int(view)) {
        if (!library) m_deviceRootSelected = false;
        showBrowseView(view, false);
    }
    m_playlists->scrollToItem(m_playlists->item(selected));
    return true;
}

void MainWindow::revealTrackInBrowseView(bool library, const QString& mountPoint, quint64 id, BrowseView view) {
    const auto source = library ? m_librarySnapshot : m_deviceSnapshot;
    if (!library && (!source || source->device.mountPoint != mountPoint)) {
        const int device = m_deviceCombo->findData(mountPoint);
        if (device >= 0 && !m_busy && m_loadingMountPoint.isEmpty() && id == m_player->currentTrackId() &&
            mountPoint == m_player->mountPoint()) {
            m_revealAfterDeviceLoad = id;
            m_revealBrowseView = view;
            m_deviceCombo->setCurrentIndex(device);
            loadDevice(mountPoint);
        }
        return;
    }
    if (!source) return;
    const int index = m_browseTrackIndexes[library ? 0 : 1].value(id, -1);
    if (index < 0) return;
    const auto& track = source->tracks.at(index);
    if (taggedAlbumKey(track).isEmpty() || !selectSourceBrowseView(library, view)) return;
    auto* page = m_browseStack->currentWidget();
    if (auto* grid = qobject_cast<AlbumGridView*>(page)) {
        if (grid->revealTrackAlbum(id)) return;
        m_search->clear();
        grid->revealTrackAlbum(id);
    } else if (auto* category = qobject_cast<AlbumCategoryPage*>(page)) {
        const QString artist = AlbumCategoryPage::artistName(track);
        if (category->revealArtist(artist)) return;
        m_search->clear();
        category->revealArtist(artist);
    }
}

void MainWindow::playSidebarPlaylist(int row, bool shuffle) {
    const auto* item = m_playlists->item(row);
    if (!item || !item->data(PlaylistSidebar::PlaylistIndexRole).isValid()) return;
    const auto source = item->data(PlaylistSidebar::LibraryRole).toBool() ? m_librarySnapshot : m_deviceSnapshot;
    const int index = item->data(PlaylistSidebar::PlaylistIndexRole).toInt();
    if (!source || index < 0 || index >= source->playlists.size()) return;
    const auto& playlist = source->playlists.at(index);
    QVector<Track> tracks;
    tracks.reserve(playlist.trackIndexes.size());
    for (int trackIndex : playlist.trackIndexes) tracks.append(source->tracks.at(trackIndex));
    if (!tracks.isEmpty()) m_player->playQueue(tracks, 0, source->device.mountPoint, shuffle);
}

void MainWindow::updatePlaylistHeader(const Playlist& playlist) {
    qint64 duration = 0;
    for (int index : playlist.trackIndexes) duration += m_snapshot->tracks.at(index).lengthMs;
    m_playlistTitle->setText(playlist.name);
    m_playlistCount->setText(tr("%1, %2 min").arg(songs(int(playlist.trackIndexes.size())))
                                             .arg(duration / 60000));
    m_playlistPlay->setEnabled(!playlist.trackIndexes.isEmpty());
    m_playlistShuffle->setEnabled(m_playlistPlay->isEnabled());
    m_playlistHeader->show();
}

void MainWindow::selectPlaylist(int row) {
    const QListWidgetItem* item = m_playlists->item(row);
    if (!item || !item->data(PlaylistSidebar::PlaylistIndexRole).isValid()) return;
    const bool library = item->data(PlaylistSidebar::LibraryRole).toBool();
    m_snapshot = library ? m_librarySnapshot : m_deviceSnapshot;
    if (!m_snapshot) return;
    const DeviceInfo& d = m_snapshot->device;
    const int index = item->data(PlaylistSidebar::PlaylistIndexRole).toInt();
    const Playlist& pl = m_snapshot->playlists[index];
    const auto browse = item->data(PlaylistSidebar::BrowseViewRole);
    const bool deviceRoot = item->data(PlaylistSidebar::DeviceRowRole).toBool();
    if (!library) m_deviceRootSelected = deviceRoot;
    auto view = browse.isValid() ? static_cast<BrowseView>(browse.toInt()) : BrowseView::Songs;
    if (deviceRoot && m_rebuildingSidebar && m_browseSettings.options().navigation == BrowseNavigation::Switcher)
        view = m_deviceView;
    showBrowseView(view, !browse.isValid());
    if (songsViewActive() && !browse.isValid()) updatePlaylistHeader(pl);
    if (m_displayedSnapshot != m_snapshot || m_displayedPlaylist != index) {
        // A newer version of the list on screen (after an edit, an add or a
        // scan): keep the selection, the current song and the scroll position.
        const SnapshotPtr& old = m_displayedSnapshot;
        const bool sameList = old && m_displayedPlaylist >= 0 && m_displayedPlaylist < old->playlists.size() &&
                              old->device.isLibrary == d.isLibrary && old->device.mountPoint == d.mountPoint &&
                              old->playlists[m_displayedPlaylist].kind == pl.kind &&
                              old->playlists[m_displayedPlaylist].id == pl.id;
        QSet<quint64> selectedIds;
        quint64 currentId = 0;
        int currentColumn = 0;
        const int scrollY = m_table->verticalScrollBar()->value();
        const int scrollX = m_table->horizontalScrollBar()->value();
        if (sameList) {
            for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) {
                if (const Track* t = m_model->trackAt(m_proxy->mapToSource(i).row())) selectedIds.insert(t->id);
            }
            if (const QModelIndex current = m_table->currentIndex(); current.isValid()) {
                if (const Track* t = m_model->trackAt(m_proxy->mapToSource(current).row())) currentId = t->id;
                currentColumn = current.column();
            }
        }

        if (m_displayedSnapshot != m_snapshot) {
            m_displayedSnapshot = m_snapshot;
            m_model->setSnapshot(m_snapshot);
        }
        m_displayedPlaylist = index;
        m_model->showPlaylist(index);

        if (sameList && (!selectedIds.isEmpty() || currentId != 0)) {
            QItemSelection selection;
            QModelIndex current;
            for (int r = 0; r < m_model->rowCount(); ++r) {
                const Track* t = m_model->trackAt(r);
                if (!t) continue;
                if (selectedIds.contains(t->id)) {
                    const QModelIndex i = m_proxy->mapFromSource(m_model->index(r, 0));
                    if (i.isValid()) selection.select(i, i);
                }
                if (t->id == currentId) current = m_proxy->mapFromSource(m_model->index(r, currentColumn));
            }
            if (current.isValid()) m_table->selectionModel()->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
            m_table->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        } else if (!sameList) {
            showArtworkFor(m_player->mountPoint() == d.mountPoint ? m_player->currentTrackId() : 0);
        }
        if (sameList) {
            m_table->verticalScrollBar()->setValue(scrollY);
            m_table->horizontalScrollBar()->setValue(scrollX);
        }
    }

    if (!d.canWrite) {
        m_modeLabel->setText(tr("Read-only: %1").arg(d.writeBlocker));
    } else if (library) {
        m_modeLabel->clear();
    } else if (!d.isDrive) {
        m_modeLabel->setText(tr("Editing a copied iPod folder · changes are backed up automatically"));
    } else {
        m_modeLabel->setText(tr("Changes are backed up automatically"));
    }
    setWindowTitle(tr("%1 — mamPod").arg(library ? tr("Library") : (d.name.isEmpty() ? tr("iPod") : d.name)));
    m_stack->setCurrentIndex(1);
    updateStatus();
    updateActions();
}

void MainWindow::updateStatus() {
    if (!m_snapshot || !songsViewActive()) {
        m_statusLabel->clear();
        return;
    }
    qint64 ms = 0;
    qint64 bytes = 0;
    const int rows = m_proxy->rowCount();
    for (int r = 0; r < rows; ++r) {
        if (const Track* t = m_model->trackAt(m_proxy->mapToSource(m_proxy->index(r, 0)).row())) {
            ms += t->lengthMs;
            bytes += t->sizeBytes;
        }
    }
    const QLocale locale;
    const double hours = double(ms) / 3'600'000.0;
    const QString duration = hours >= 24 ? tr("%1 days").arg(locale.toString(hours / 24.0, 'f', 1))
                                         : tr("%1 hours").arg(locale.toString(hours, 'f', 1));
    m_statusLabel->setText(tr("%1 · %2 · %3").arg(songs(rows), duration, locale.formattedDataSize(bytes, 1)));
}

void MainWindow::updateActions() {
    const bool library = m_snapshot && m_snapshot->device.isLibrary;
    const bool songsActive = songsViewActive();
    const bool open = m_snapshot && (library || !m_busy);
    const bool deviceOpen = m_deviceSnapshot && !m_busy;
    const bool deviceWritable = deviceOpen && m_deviceSnapshot->device.canWrite;
    const bool syncAvailable = m_librarySnapshot && !m_libraryBusy && m_loadingMountPoint.isEmpty();
    m_syncAction->setEnabled(deviceWritable && syncAvailable && !m_syncSettingsDevice);
    m_syncSettingsAction->setEnabled(deviceOpen && syncAvailable && !m_syncSettingsDevice);
    m_summaryPage->setOptionsAvailable(m_syncSettingsAction->isEnabled() && !m_summarySettingsKey.isEmpty());
    const bool writable = open && m_snapshot->device.canWrite && (!library || !m_libraryBusy);
    m_addFolderAction->setVisible(!library);
    m_addLibraryFolderAction->setEnabled(m_librarySnapshot && !m_libraryBusy);
    m_rescanLibraryAction->setEnabled(m_librarySnapshot && !m_libraryBusy && !m_libraryFolders.isEmpty());
    m_organizeLibraryAction->setEnabled(m_rescanLibraryAction->isEnabled());
    m_importITunesAction->setEnabled(m_librarySnapshot && !m_libraryBusy);
    m_importPlaylistAction->setEnabled(m_librarySnapshot && !m_libraryBusy);
    const bool selected = songsActive ? m_table->selectionModel()->hasSelection() : !selectedTracks().isEmpty();
    m_addToIpodAction->setEnabled(library && deviceWritable && selected);
    if (auto* page = m_browseStack->currentWidget(); page && !songsActive) {
        const bool canAdd = library && deviceWritable;
        const auto deviceIds = library ? m_onDeviceTrackIds : QSet<quint64>{};
        if (auto* category = qobject_cast<AlbumCategoryPage*>(page)) category->setDeviceState(canAdd, deviceIds);
        else if (auto* grid = browseGrid(page)) {
            grid->setCanAddToDevice(canAdd);
            grid->setOnDeviceTrackIds(deviceIds);
        }
    }
    m_deleteAction->setText(library ? tr("&Remove from Library…") : tr("&Delete from iPod…"));
    m_exportSelectedAction->setText(library ? tr("Copy Selected Songs to Folder…") : tr("Copy Selected Songs to Computer…"));
    m_exportAllAction->setText(library ? tr("Copy All Songs to Folder…") : tr("Copy All Songs to Computer…"));
    const bool hasSelection = open && selected;
    const Playlist* pl = open ? currentPlaylist() : nullptr;
    m_removeExtraCopiesAction->setEnabled(writable && library && pl && pl->kind == Playlist::Kind::Duplicates);
    m_analyzeVolumeAction->setEnabled(m_snapshot && m_snapshot == m_librarySnapshot &&
                                      m_librarySnapshot->device.canWrite && !m_libraryBusy);
    m_findArtworkAction->setEnabled(canApplyAlbumLookup(m_snapshot));
    m_albumInfoAction->setEnabled(m_findArtworkAction->isEnabled());
    m_identifySongsAction->setEnabled(m_identifySongsAction->isVisible() && library && writable && selected);
    const bool inEditablePlaylist = writable && pl && pl->isEditable();
    // Smart playlists can be renamed and deleted like normal ones, but their
    // songs come from the rules.
    const bool inOwnPlaylist = inEditablePlaylist || (writable && pl && pl->kind == Playlist::Kind::Smart);

    m_reloadAction->setEnabled(deviceOpen || (!m_busy && m_deviceCombo && m_deviceCombo->count() > 0));
    m_renameDeviceAction->setEnabled(deviceWritable);
    m_model->setEditingEnabled(writable);
    m_addFilesAction->setEnabled(writable);
    m_addFolderAction->setEnabled(writable);
    m_exportSelectedAction->setEnabled(hasSelection);
    m_exportAllAction->setEnabled(open && !m_snapshot->tracks.isEmpty());
    m_exportPlaylistAction->setEnabled(open && pl);
    m_exportPlaysAction->setEnabled(open);
    m_playAction->setEnabled(hasSelection);
    m_editAction->setEnabled(writable && hasSelection);
    m_deleteAction->setEnabled(writable && hasSelection);
    m_removeFromPlaylistAction->setEnabled(inEditablePlaylist && hasSelection);
    m_newPlaylistAction->setEnabled(writable);
    m_newPlaylistFromSelectionAction->setEnabled(writable && hasSelection);
    m_newSmartPlaylistAction->setEnabled(writable);
    m_editSmartPlaylistAction->setEnabled(writable && pl && pl->isSmartEditable());
    m_renamePlaylistAction->setEnabled(inOwnPlaylist);
    m_deletePlaylistAction->setEnabled(inOwnPlaylist);
    m_backupAction->setEnabled(deviceOpen);
    m_backupsAction->setEnabled(deviceOpen);
    m_rebuildAction->setEnabled(deviceWritable || (!m_busy && !m_deviceSnapshot && !m_unreadableMountPoint.isEmpty()));
    m_ejectAction->setEnabled(deviceOpen && m_deviceSnapshot->device.isDrive && Ejector::isSupported());

    // Inside a playlist, Delete removes from the playlist and Shift+Delete removes from the source.
    if (inEditablePlaylist) {
        m_removeFromPlaylistAction->setShortcut(QKeySequence::Delete);
        m_deleteAction->setShortcut(QKeySequence(tr("Shift+Del")));
    } else {
        m_removeFromPlaylistAction->setShortcut({});
        m_deleteAction->setShortcuts({QKeySequence(QKeySequence::Delete), QKeySequence(tr("Shift+Del"))});
    }
}

void MainWindow::showArtworkFor(quint64 trackId) {
    m_artworkTrackId = trackId;
    if (!m_snapshot || trackId == 0) {
        m_artwork->clear();
        m_artwork->hide();  // give the sidebar its space back
        return;
    }
    if (m_snapshot->device.isLibrary) {
        QMetaObject::invokeMethod(m_library, [s = m_library, trackId] { s->requestArtwork(trackId, kArtworkSize); });
    } else {
        QMetaObject::invokeMethod(m_session, [s = m_session, trackId] { s->requestArtwork(trackId, kArtworkSize); });
    }
}

void MainWindow::updateArtwork(bool library, quint64 trackId, const QImage& image) {
    if (!m_snapshot || m_snapshot->device.isLibrary != library || trackId != m_artworkTrackId) return;
    if (image.isNull()) {
        m_artwork->setPixmap({});
        m_artwork->setText(tr("No artwork"));
    } else {
        m_artwork->setPixmap(QPixmap::fromImage(image));
    }
    m_artwork->setVisible(selectionArtworkVisible());
}

bool MainWindow::selectionArtworkVisible() const {
    // The album views show covers themselves; the panel is for the song list,
    // and only while nothing plays (the now-playing card has its own cover).
    return m_artworkTrackId && m_browseStack->currentWidget() == m_table && m_player && m_player->currentTrackId() == 0;
}

void MainWindow::playSelected() {
    if (!m_snapshot) return;
    if (!songsViewActive()) {
        playBrowseTracks(ids(selectedTracks()), 0, false);
        return;
    }
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid()) return;
    m_player->playQueue(visibleTracks(), current.row(), m_snapshot->device.mountPoint);
}

// --- Writing -----------------------------------------------------------------

bool MainWindow::confirmFirstWrite() {
    QSettings settings;
    if (settings.value(QStringLiteral("confirmedWrites")).toBool()) return true;
    QMessageBox box(QMessageBox::Information, tr("Changing Your iPod"),
                    tr("mamPod is about to change your iPod for the first time.\n\n"
                       "Before every change, mamPod backs up the iPod's database (song list, playlists, play counts "
                       "and artwork) to this computer. You can restore any backup from Device → Backups.\n\n"
                       "Music files are not included in these backups."),
                    QMessageBox::Ok | QMessageBox::Cancel, this);
    box.button(QMessageBox::Ok)->setText(tr("Continue"));
    if (box.exec() != QMessageBox::Ok) return false;
    settings.setValue(QStringLiteral("confirmedWrites"), true);
    return true;
}

void MainWindow::apply(const ChangeSet& changes, const QString& description) {
    applyTo(m_snapshot, changes, description);
}

bool MainWindow::applyTo(const SnapshotPtr& target, const ChangeSet& changes, const QString& description,
                         const std::shared_ptr<QTemporaryDir>& artworkFiles) {
    const SnapshotPtr snapshot = target;
    if (!snapshot || changes.isEmpty()) return false;
    const auto artworkEdits = [&changes] {
        QList<quint64> edited;
        for (const auto& edit : changes.edits)
            if (!edit.artworkFile.isEmpty() || edit.removeArtwork || !edit.artworkFromSong.isEmpty())
                edited.append(edit.trackIds);
        return edited;
    };
    if (snapshot->device.isLibrary) {
        if (snapshot != m_librarySnapshot || m_libraryBusy || !snapshot->device.canWrite) return false;
        m_libraryCoverEdits = artworkEdits();
        startLibraryJob(description, !changes.addFiles.isEmpty());
        const bool organize = Preferences::load().organizeLibrary;
        QMetaObject::invokeMethod(m_library, [s = m_library, changes, description, organize, artworkFiles] {
            s->applyChanges(changes, description, organize);
        });
        return true;
    }
    if (snapshot != m_deviceSnapshot || m_busy || !m_loadingMountPoint.isEmpty()) return false;
    if (!snapshot->device.canWrite) {
        QMessageBox::information(this, tr("Read-Only"), snapshot->device.writeBlocker);
        return false;
    }
    if (!confirmFirstWrite() || snapshot != m_deviceSnapshot) return false;

    // Plays recorded on the iPod are merged into total play counts by the
    // next database write; offer to export them first.
    int recentPlays = 0;
    for (const Track& t : snapshot->tracks) recentPlays += t.recentPlayCount;
    static QSet<QString> offeredFor;
    const QString key = snapshot->device.serial + snapshot->device.mountPoint;
    if (recentPlays > 0 && !offeredFor.contains(key)) {
        offeredFor.insert(key);
        const auto answer = QMessageBox::question(
            this, tr("Export Recent Plays?"),
            tr("Your iPod has recorded %1 since it was last synced. They are added to the total play counts "
               "when mamPod saves changes, after which they can no longer be exported separately.\n\n"
               "Export them for Last.fm or ListenBrainz first?")
                .arg(plural(recentPlays, "play", "plays")),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Cancel || snapshot != m_deviceSnapshot) return false;
        if (answer == QMessageBox::Yes) exportPlays(snapshot);
    }

    if (std::any_of(changes.addFiles.begin(), changes.addFiles.end(),
                    [](const QString& f) { return !Transcoder::isNativeFormat(f); }) &&
        Transcoder::ffmpegPath().isEmpty()) {
        QMessageBox::warning(this, tr("Converter Missing"),
                             tr("Some files need converting, but ffmpeg was not found next to mamPod or on the PATH. "
                                "Those files will be skipped."));
    }

    if (snapshot != m_deviceSnapshot || m_busy || !m_loadingMountPoint.isEmpty()) return false;
    // Release any file the player holds that might be deleted.
    if (m_player->mountPoint() == snapshot->device.mountPoint &&
        changes.deleteTracks.contains(m_player->currentTrackId())) m_player->stop();

    m_deviceCoverEdits = artworkEdits();
    beginBusy(description, !changes.addFiles.isEmpty());
    m_saveTimer.start();
    if (!changes.addFiles.isEmpty()) {
        QMetaObject::invokeMethod(m_library, [library = m_library, session = m_session,
                                              key = snapshot->device.backupKey,
                                              transfer = ChangeSet(changes), description]() mutable {
            transfer.addOptions = library->deviceAddOptions(key, transfer.addOptions);
            QMetaObject::invokeMethod(session, [session, transfer = std::move(transfer), description] {
                session->applyChanges(transfer, description);
            });
        });
    } else {
        QMetaObject::invokeMethod(m_session, [s = m_session, changes, description, artworkFiles] {
            s->applyChanges(changes, description);
        });
    }
    return true;
}

void MainWindow::beginBusy(const QString& message, bool cancellable) {
    m_busy = true;
    updateActions();
    m_progress = new QProgressDialog(message, cancellable ? tr("Stop") : QString(), 0, 0, this);
    m_progress->setWindowTitle(tr("mamPod"));
    m_progress->setWindowModality(Qt::WindowModal);
    m_progress->setMinimumDuration(300);
    m_progress->setAutoClose(false);
    m_progress->setAutoReset(false);
    m_progress->setMinimumWidth(420);
    if (cancellable) {
        connect(m_progress, &QProgressDialog::canceled, this, [this] {
            m_session->requestCancel();
            m_progress->setLabelText(tr("Stopping after the current song…"));
        });
    }
}

void MainWindow::endBusy() {
    m_busy = false;
    if (m_progress) {
        m_progress->close();
        m_progress->deleteLater();
        m_progress = nullptr;
    }
    updateActions();
}

void MainWindow::addSongs(const QStringList& paths, const SnapshotPtr& target, quint64 playlistId) {
    if (!target || paths.isEmpty() || !target->device.canWrite) return;
    ChangeSet set;
    set.addFiles = target->device.isLibrary ? paths : expandAudioFiles(paths);
    if (set.addFiles.isEmpty()) {
        QMessageBox::information(this, tr("Add Songs"), tr("No supported audio files were found."));
        return;
    }
    set.addOptions = Preferences::load().addOptions;
    set.addToPlaylist = playlistId;
    applyTo(target, set, tr("Adding songs…"));
}

void MainWindow::addLibrarySongsToIpod(const QList<quint64>& trackIds, quint64 playlistId) {
    if (!m_librarySnapshot || !m_deviceSnapshot || !m_deviceSnapshot->device.canWrite ||
        m_busy || trackIds.isEmpty()) return;
    const QSet<quint64> wanted(trackIds.begin(), trackIds.end());
    QHash<quint64, const Track*> files;
    for (const Track& track : m_librarySnapshot->tracks) {
        if (!track.missing && !track.localPath.isEmpty() && wanted.contains(track.id)) files.insert(track.id, &track);
    }
    ChangeSet set;
    for (quint64 id : trackIds) {
        if (const auto file = files.constFind(id); file != files.cend()) {
            set.addFiles << (*file)->localPath;
            set.addLibraryIds << id;
            set.addVolumeGains << (*file)->volumeGainDb;
        }
    }
    if (set.addFiles.isEmpty()) {
        statusBar()->showMessage(tr("The selected songs are missing from disk."), 8000);
        return;
    }
    set.addOptions = Preferences::load().addOptions;
    set.addToPlaylist = playlistId;
    applyTo(m_deviceSnapshot, set, tr("Add %1 to iPod").arg(songs(static_cast<int>(set.addFiles.size()))));
}

void MainWindow::populateIpodPlaylists(QMenu* menu) {
    menu->clear();
    if (m_addToIpodAction->isEnabled()) {
        for (const Playlist& pl : m_deviceSnapshot->playlists) {
            if (!pl.isEditable()) continue;
            menu->addAction(pl.name, this, [this, id = pl.id, device = m_deviceSnapshot] {
                if (m_snapshot == m_librarySnapshot && device == m_deviceSnapshot) {
                    addLibrarySongsToIpod(ids(selectedTracks()), id);
                }
            });
        }
    }
    menu->setEnabled(!menu->isEmpty());
}

void MainWindow::chooseFilesToAdd() {
    if (!m_snapshot) return;
    const SnapshotPtr target = m_snapshot;
    const Playlist* pl = currentPlaylist();
    const quint64 playlistId = pl && pl->isEditable() ? pl->id : 0;
    QSettings settings;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, target->device.isLibrary ? tr("Add Songs to Library") : tr("Add Songs to iPod"), settings.value(QStringLiteral("lastAddDir")).toString(),
        Transcoder::inputFilters().join(QStringLiteral(";;")));
    if (files.isEmpty()) return;
    settings.setValue(QStringLiteral("lastAddDir"), QFileInfo(files.first()).absolutePath());
    addSongs(files, target, playlistId);
}

void MainWindow::chooseFolderToAdd() {
    if (!m_snapshot) return;
    const SnapshotPtr target = m_snapshot;
    const Playlist* pl = currentPlaylist();
    const quint64 playlistId = pl && pl->isEditable() ? pl->id : 0;
    QSettings settings;
    const QString dir = QFileDialog::getExistingDirectory(
        this, target->device.isLibrary ? tr("Add Songs from Folder") : tr("Add Folder to iPod"),
        settings.value(QStringLiteral("lastAddDir")).toString());
    if (dir.isEmpty()) return;
    settings.setValue(QStringLiteral("lastAddDir"), dir);
    addSongs({dir}, target, playlistId);
}

void MainWindow::removeExtraCopies() {
    if (!m_removeExtraCopiesAction->isEnabled()) return;
    const SnapshotPtr target = m_librarySnapshot;
    auto tracks = target->tracks;
    const auto groups = findDuplicateGroups(tracks);

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Remove Extra Copies"));
    dialog.setSizeGripEnabled(true);
    dialog.resize(850, 520);
    auto* layout = new QVBoxLayout(&dialog);
    auto* instructions = new QLabel(tr("The extra files are moved to the Recycle Bin. "
                                       "Uncheck a group to skip it, or double-click a copy to keep it."), &dialog);
    instructions->setWordWrap(true);
    layout->addWidget(instructions);
    auto* tree = new QTreeWidget(&dialog);
    tree->setHeaderLabels({tr("Group / Action"), tr("Path"), tr("Format"), tr("Bitrate")});
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    tree->setColumnWidth(0, 220);
    tree->setColumnWidth(2, 150);
    layout->addWidget(tree, 1);

    const auto selectKeeper = [this](QTreeWidgetItem* copy) {
        auto* group = copy ? copy->parent() : nullptr;
        if (!group) return;
        group->setData(0, Qt::UserRole, group->indexOfChild(copy));
        for (int i = 0; i < group->childCount(); ++i) {
            auto* row = group->child(i);
            row->setText(0, row == copy ? tr("Keep") : tr("Remove"));
        }
    };
    for (const auto& indexes : groups) {
        // Older library rows may have guessed the MP4 codec from the bitrate.
        for (int index : indexes) {
            Track& track = tracks[index];
            if (track.missing) continue;
            if (const QString type = TagReader::mp4AudioType(track.localPath); !type.isEmpty())
                track.fileType = type;
        }
        const int keeper = preferredDuplicate(tracks, indexes);
        const Track& song = tracks[keeper];
        auto* group = new QTreeWidgetItem(tree, {tr("%1 \u2014 %2").arg(song.artist, song.title)});
        group->setCheckState(0, Qt::Checked);
        group->setExpanded(true);
        for (int index : indexes) {
            const Track& track = tracks[index];
            const QString path = QDir::toNativeSeparators(track.localPath);
            auto* copy = new QTreeWidgetItem(group, {QString(), path, track.fileType,
                track.bitrateKbps > 0 ? tr("%1 kbps").arg(track.bitrateKbps) : QString()});
            copy->setToolTip(1, track.missing ? tr("Missing file: %1").arg(path) : path);
            copy->setData(0, Qt::UserRole, track.id);
        }
        selectKeeper(group->child(static_cast<int>(indexes.indexOf(keeper))));
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* remove = buttons->addButton(tr("Remove Extra Copies"), QDialogButtonBox::AcceptRole);
    auto* keep = buttons->addButton(tr("Keep Selected Copy"), QDialogButtonBox::ActionRole);
    keep->setEnabled(false);
    layout->addWidget(buttons);
    connect(tree, &QTreeWidget::itemDoubleClicked, &dialog, selectKeeper);
    connect(tree, &QTreeWidget::currentItemChanged, &dialog, [keep](QTreeWidgetItem* item) {
        keep->setEnabled(item && item->parent());
    });
    connect(keep, &QPushButton::clicked, &dialog, [tree, selectKeeper] { selectKeeper(tree->currentItem()); });
    connect(tree, &QTreeWidget::itemChanged, &dialog, [tree, remove] {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            if (tree->topLevelItem(i)->checkState(0) != Qt::Checked) continue;
            remove->setEnabled(true);
            return;
        }
        remove->setEnabled(false);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || m_libraryBusy || m_librarySnapshot != target) return;

    QList<DuplicateRemoval> removals;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        const auto* group = tree->topLevelItem(i);
        if (group->checkState(0) != Qt::Checked) continue;
        const int keeper = group->data(0, Qt::UserRole).toInt();
        DuplicateRemoval removal;
        for (int j = 0; j < group->childCount(); ++j) {
            const quint64 id = group->child(j)->data(0, Qt::UserRole).toULongLong();
            if (j == keeper) removal.keeper = id;
            else removal.extras << id;
        }
        removals << removal;
    }
    if (removals.isEmpty()) return;
    startLibraryJob(tr("Removing extra copies\u2026"));
    QMetaObject::invokeMethod(m_library, [session = m_library, removals] { session->removeExtraCopies(removals); });
}

bool MainWindow::canApplyAlbumLookup(const SnapshotPtr& source) const {
    if (!source || !source->device.canWrite || m_libraryBusy) return false;
    if (source->device.isLibrary) return source == m_librarySnapshot;
    return source == m_deviceSnapshot && !m_busy && m_loadingMountPoint.isEmpty();
}

void MainWindow::applyAlbumLookup(const SnapshotPtr& source, const ChangeSet& changes, const QString& description,
                                  const std::shared_ptr<QTemporaryDir>& artworkFiles) {
    if (changes.isEmpty() || !canApplyAlbumLookup(source)) return;
    const SnapshotPtr library = m_librarySnapshot;
    if (source->device.isLibrary || !library) {
        applyTo(source, changes, description, artworkFiles);
        return;
    }

    QMetaObject::invokeMethod(m_library, [this, library, source, changes, description, artworkFiles] {
        QString error;
        const auto links = m_library->linkedLibraryTracks(source->device.backupKey, &error);
        QMetaObject::invokeMethod(this, [this, library, source, changes, description, artworkFiles, links, error] {
            if (library != m_librarySnapshot || !canApplyAlbumLookup(source)) return;
            if (!error.isEmpty()) {
                QMessageBox::warning(this, tr("Could Not Check iPod Links"), error);
                return;
            }

            ChangeSet deviceChanges, libraryChanges;
            for (const TrackEdit& edit : changes.edits) {
                TrackEdit forDevice = edit;
                TrackEdit forLibrary = edit;
                forDevice.trackIds.clear();
                forLibrary.trackIds.clear();
                for (quint64 id : edit.trackIds) {
                    const quint64 linked = links.value(id);
                    if (linked && m_browseTrackIndexes[0].contains(linked)) forLibrary.trackIds.append(linked);
                    else forDevice.trackIds.append(id);
                }
                if (!forDevice.trackIds.isEmpty()) deviceChanges.edits.append(forDevice);
                if (!forLibrary.trackIds.isEmpty()) libraryChanges.edits.append(forLibrary);
            }
            if (!deviceChanges.isEmpty() && !applyTo(source, deviceChanges, description, artworkFiles)) return;
            applyTo(library, libraryChanges, description, artworkFiles);
        });
    });
}

void MainWindow::findArtwork(bool selectedAlbums) {
    const SnapshotPtr source = m_snapshot;
    if (!canApplyAlbumLookup(source)) return;
    const QList<quint64> trackIds = selectedAlbums ? ids(selectedTracks()) : QList<quint64>{};
    const QSet<quint64> selected(trackIds.begin(), trackIds.end());
    // Songs scanned by older versions don't know yet whether they have
    // artwork; check them once. The iPod database already has this information.
    const bool unchecked = source->device.isLibrary &&
        std::any_of(source->tracks.begin(), source->tracks.end(),
                    [](const Track& t) { return !t.missing && !t.artworkChecked; });
    if (!unchecked) {
        showArtworkDialog(source, selected);
        return;
    }
    m_pendingArtworkSelection = selected;
    startLibraryJob(tr("Checking which songs have artwork…"));
    QMetaObject::invokeMethod(m_library, &LibrarySession::checkArtwork);
}

void MainWindow::showArtworkDialog(SnapshotPtr source, const QSet<quint64>& selected) {
    if (!canApplyAlbumLookup(source)) return;
    ArtworkDialog dialog(source, selected, this, m_coverCache);
    if (dialog.exec() != QDialog::Accepted || !canApplyAlbumLookup(source)) return;
    const auto choices = dialog.choices();
    if (choices.isEmpty()) return;

    // Keep the images available until both workers have applied their edits.
    const auto artworkFiles = std::make_shared<QTemporaryDir>();
    if (!artworkFiles->isValid()) {
        QMessageBox::warning(this, tr("Album Artwork"), tr("Could not create a folder for the selected covers."));
        return;
    }
    ChangeSet changes;
    QStringList failed;
    for (int i = 0; i < choices.size(); ++i) {
        const QString file = artworkFiles->filePath(QStringLiteral("cover-%1.jpg").arg(i));
        if (!saveArtworkJpeg(choices[i].image, file)) {
            failed << choices[i].album;
            continue;
        }
        TrackEdit edit;
        edit.trackIds = choices[i].trackIds;
        edit.artworkFile = file;
        changes.edits << edit;
    }
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, tr("Album Artwork"),
                             tr("Could not prepare the artwork for %1.").arg(failed.join(QStringLiteral(", "))));
    }
    applyAlbumLookup(source, changes, tr("Apply album artwork"), artworkFiles);
}

void MainWindow::showAlbumInfoDialog(bool selectedAlbums) {
    const SnapshotPtr source = m_snapshot;
    if (!canApplyAlbumLookup(source)) return;
    QSet<quint64> selected;
    if (selectedAlbums) {
        for (const Track& t : selectedTracks()) selected.insert(t.id);
    }
    AlbumInfoDialog dialog(source, selected, this);
    if (dialog.exec() != QDialog::Accepted) return;
    ChangeSet changes;
    changes.edits = dialog.edits();
    if (changes.edits.isEmpty()) return;
    applyAlbumLookup(source, changes, tr("Update the info of %1").arg(plural(dialog.albumsToChange(), "album", "albums")));
}

void MainWindow::identifySelectedSongs() {
    if (!m_identifySongsAction->isEnabled()) return;
    const SnapshotPtr library = m_librarySnapshot;
    const auto tracks = selectedTracks();
    if (tracks.isEmpty()) return;

    QSettings settings;
    const auto keySetting = QStringLiteral("acoustId/userKey");
    QString userKey = settings.value(keySetting).toString();
    while (library == m_librarySnapshot && !m_libraryBusy) {
        startLibraryJob(tr("Identifying selected songs…"), false, true);
        IdentifySongsDialog dialog(m_library, tracks, userKey, this);
        const int result = dialog.exec();
        finishLibraryJob();
        if (result == QDialog::Accepted) {
            QStringList changedFiles;
            ChangeSet changes;
            changes.edits = dialog.edits(changedFiles);
            if (!changedFiles.isEmpty()) {
                QMessageBox::information(this, tr("Identify by Sound"),
                    tr("These song files changed during identification and were skipped:\n%1")
                        .arg(changedFiles.join(u'\n')));
            }
            applyTo(library, changes, tr("Update tags for %1").arg(songs(int(changes.edits.size()))));
            return;
        }
        if (!dialog.needsUserKey()) return;
        bool accepted = false;
        const QString prompt = userKey.isEmpty()
            ? tr("AcoustID requires a user key. Copy yours from https://acoustid.org/api-key.")
            : tr("AcoustID rejected your user key. Copy an updated key from https://acoustid.org/api-key.");
        userKey = QInputDialog::getText(this, tr("AcoustID User Key"), prompt, QLineEdit::Password, {}, &accepted)
                      .trimmed();
        if (!accepted || userKey.isEmpty()) return;
        settings.setValue(keySetting, userKey);
    }
}

void MainWindow::deleteSelected() {
    const QVector<Track> tracks = selectedTracks();
    if (tracks.isEmpty()) return;
    const QString what = tracks.size() == 1 ? QStringLiteral("“%1”").arg(tracks.first().title)
                                            : songs(static_cast<int>(tracks.size()));
    const SnapshotPtr target = m_snapshot;
    const bool library = target->device.isLibrary;
    const auto answer = QMessageBox::warning(
        this, library ? tr("Remove from Library") : tr("Delete from iPod"),
        library ? tr("Remove %1 from the library? The files will stay on disk and will be skipped during library scans.").arg(what) :
        tr("Delete %1 from the iPod?\n\nThe music files are removed from the iPod. Make sure you have a copy "
           "elsewhere if you want to keep them.")
            .arg(what),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes) return;
    ChangeSet set;
    set.deleteTracks = ids(tracks);
    applyTo(target, set, (library ? tr("Remove %1 from the library") : tr("Delete %1"))
                             .arg(songs(static_cast<int>(tracks.size()))));
}

void MainWindow::editSelected() {
    const QVector<Track> tracks = selectedTracks();
    if (tracks.isEmpty()) return;
    const SnapshotPtr target = m_snapshot;
    TrackEditDialog dialog(tracks, this);
    if (dialog.exec() != QDialog::Accepted) return;
    const TrackEdit edit = dialog.edit();
    if (edit.trackIds.isEmpty()) return;
    ChangeSet set;
    set.edits << edit;
    applyTo(target, set, tr("Edit %1").arg(songs(static_cast<int>(tracks.size()))));
}

QString MainWindow::askPlaylistName(const SnapshotPtr& target, const QString& title, const QString& initial,
                                   quint64 renaming) {
    QStringList taken;
    for (const Playlist& pl : target->playlists) {
        if (pl.kind != Playlist::Kind::Master && pl.kind != Playlist::Kind::Duplicates && pl.id != renaming)
            taken << pl.name;
    }
    QString text = renaming ? initial : uniquePlaylistName(initial, taken);
    for (;;) {
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, title, tr("Name:"), QLineEdit::Normal, text, &ok).trimmed();
        if (!ok || name.isEmpty()) return {};
        const QString unique = uniquePlaylistName(name, taken);
        if (unique == name) return name;
        QMessageBox::warning(this, title, tr("There's already a playlist called “%1”. Choose another name.").arg(name));
        text = unique;
    }
}

void MainWindow::newPlaylist(bool fromSelection) {
    const SnapshotPtr target = m_snapshot;
    const QList<quint64> tracks = fromSelection ? ids(selectedTracks()) : QList<quint64>{};
    const QString name = askPlaylistName(target, tr("New Playlist"), tr("Untitled Playlist"));
    if (name.isEmpty()) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Create;
    change.name = name;
    change.trackIds = tracks;
    ChangeSet set;
    set.playlists << change;
    applyTo(target, set, tr("Create playlist “%1”").arg(name));
}

QList<SmartPlaylistDialog::PlaylistChoice> MainWindow::smartRuleChoices(const IpodSnapshot& target,
                                                                        quint64 editing) const {
    QList<SmartPlaylistDialog::PlaylistChoice> choices;
    for (const Playlist& pl : target.playlists) {
        if (pl.id == editing) continue;
        if (pl.kind == Playlist::Kind::Normal || pl.kind == Playlist::Kind::Smart) choices.append({pl.id, pl.name});
    }
    return choices;
}

void MainWindow::newSmartPlaylist() {
    if (!m_newSmartPlaylistAction->isEnabled()) return;
    const SnapshotPtr target = m_snapshot;
    QStringList taken;
    for (const Playlist& pl : target->playlists) {
        if (pl.kind != Playlist::Kind::Master && pl.kind != Playlist::Kind::Duplicates) taken << pl.name;
    }
    SmartRules rules;
    // Start from something useful: the selected songs' artist.
    const QVector<Track> selected = selectedTracks();
    SmartRule first;
    first.field = SmartField::Artist;
    first.op = SmartOp::Is;
    if (!selected.isEmpty()) first.text = selected.front().artist;
    rules.rules << first;
    SmartPlaylistDialog dialog(tr("New Smart Playlist"), uniquePlaylistName(tr("Smart Playlist"), taken), rules,
                               smartRuleChoices(*target), taken, this);
    dialog.setPreviewLibrary(target);
    if (dialog.exec() != QDialog::Accepted || m_snapshot != target) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Create;
    change.name = dialog.name();
    change.rules = dialog.rules();
    ChangeSet set;
    set.playlists << change;
    applyTo(target, set, tr("Create smart playlist “%1”").arg(change.name));
}

void MainWindow::editSmartPlaylist() {
    const Playlist* pl = currentPlaylist();
    if (!pl || !pl->isSmartEditable() || !m_editSmartPlaylistAction->isEnabled()) return;
    const SnapshotPtr target = m_snapshot;
    const quint64 id = pl->id;
    QStringList taken;
    for (const Playlist& other : target->playlists) {
        if (other.id != id && other.kind != Playlist::Kind::Master && other.kind != Playlist::Kind::Duplicates)
            taken << other.name;
    }
    SmartPlaylistDialog dialog(tr("Edit Smart Playlist"), pl->name, *pl->rules, smartRuleChoices(*target, id), taken,
                               this);
    dialog.setPreviewLibrary(target);
    if (dialog.exec() != QDialog::Accepted || m_snapshot != target) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::SetRules;
    change.playlistId = id;
    change.name = dialog.name();
    change.rules = dialog.rules();
    ChangeSet set;
    set.playlists << change;
    applyTo(target, set, tr("Edit smart playlist “%1”").arg(change.name));
}

void MainWindow::renamePlaylist() {
    const Playlist* pl = currentPlaylist();
    if (!pl || (!pl->isEditable() && pl->kind != Playlist::Kind::Smart)) return;
    const SnapshotPtr target = m_snapshot;
    const QString name = askPlaylistName(target, tr("Rename Playlist"), pl->name, pl->id);
    if (name.isEmpty() || name == pl->name) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Rename;
    change.playlistId = pl->id;
    change.name = name;
    ChangeSet set;
    set.playlists << change;
    applyTo(target, set, tr("Rename playlist to “%1”").arg(name));
}

void MainWindow::deletePlaylist() {
    const Playlist* pl = currentPlaylist();
    if (!pl || (!pl->isEditable() && pl->kind != Playlist::Kind::Smart)) return;
    const SnapshotPtr target = m_snapshot;
    QString text = (target->device.isLibrary ? tr("Delete the playlist “%1”? The songs stay in the library.")
                                             : tr("Delete the playlist “%1”?\n\nThe songs stay on the iPod."))
                       .arg(pl->name);
    // Smart playlists whose rules use this one would quietly lose those songs.
    QStringList dependents;
    for (const Playlist& other : target->playlists) {
        if (!other.rules || other.id == pl->id) continue;
        for (const SmartRule& rule : other.rules->rules) {
            if (rule.field == SmartField::Playlist && static_cast<quint64>(rule.value) == pl->id) {
                dependents << QStringLiteral("“%1”").arg(other.name);
                break;
            }
        }
    }
    if (!dependents.isEmpty()) {
        text += QStringLiteral("\n\n") + tr("These smart playlists have a rule that uses it, and that rule will match no songs: %1")
                                .arg(dependents.join(QStringLiteral(", ")));
    }
    const auto answer = QMessageBox::question(this, tr("Delete Playlist"), text, QMessageBox::Yes | QMessageBox::Cancel,
                                              QMessageBox::Cancel);
    if (answer != QMessageBox::Yes) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Delete;
    change.playlistId = pl->id;
    ChangeSet set;
    set.playlists << change;
    applyTo(target, set, tr("Delete playlist “%1”").arg(pl->name));
}

void MainWindow::addSelectionToPlaylist(quint64 playlistId) {
    const QVector<Track> tracks = selectedTracks();
    if (tracks.isEmpty()) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::AddTracks;
    change.playlistId = playlistId;
    change.trackIds = ids(tracks);
    ChangeSet set;
    set.playlists << change;
    apply(set, tr("Add %1 to a playlist").arg(songs(static_cast<int>(tracks.size()))));
}

void MainWindow::removeSelectionFromPlaylist() {
    const Playlist* pl = currentPlaylist();
    const QVector<Track> tracks = selectedTracks();
    if (!pl || !pl->isEditable() || tracks.isEmpty()) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::RemoveTracks;
    change.playlistId = pl->id;
    change.trackIds = ids(tracks);
    ChangeSet set;
    set.playlists << change;
    apply(set, tr("Remove %1 from “%2”").arg(songs(static_cast<int>(tracks.size())), pl->name));
}

// --- Exporting ---------------------------------------------------------------

void MainWindow::exportSongs(bool selectionOnly) {
    if (!m_snapshot) return;
    const QString mountPoint = m_snapshot->device.mountPoint;
    const QVector<Track> tracks = selectionOnly ? selectedTracks() : m_snapshot->tracks;
    if (tracks.isEmpty()) return;
    QSettings settings;
    const QString folder = QFileDialog::getExistingDirectory(
        this, tr("Copy %1 to Folder").arg(songs(static_cast<int>(tracks.size()))),
        settings.value(QStringLiteral("lastExportDir"),
                       QStandardPaths::writableLocation(QStandardPaths::MusicLocation))
            .toString());
    if (folder.isEmpty()) return;
    settings.setValue(QStringLiteral("lastExportDir"), folder);

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto* progress = new QProgressDialog(tr("Copying songs…"), tr("Stop"), 0, static_cast<int>(tracks.size()), this);
    progress->setWindowTitle(tr("mamPod"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setMinimumWidth(460);
    connect(progress, &QProgressDialog::canceled, this, [cancel] { *cancel = true; });

    QPointer<QProgressDialog> guard(progress);
    auto report = [guard](int done, int total, const QString& current) {
        QMetaObject::invokeMethod(guard, [guard, done, total, current] {
            if (!guard) return;
            guard->setMaximum(total);
            guard->setValue(done);
            if (!current.isEmpty()) guard->setLabelText(QDir::toNativeSeparators(current));
        });
    };

    auto* watcher = new QFutureWatcher<Exporter::Result>(this);
    connect(watcher, &QFutureWatcher<Exporter::Result>::finished, this, [this, watcher, progress, folder] {
        const Exporter::Result r = watcher->result();
        watcher->deleteLater();
        progress->deleteLater();
        const QString text = tr("Copied %1 to %2.").arg(songs(r.copied), QDir::toNativeSeparators(folder)) +
                             (r.skipped ? tr("\n%1 already there were skipped.").arg(songs(r.skipped)) : QString());
        showResultDetails(this, tr("Copy Finished"), text, r.errors,
                          r.errors.isEmpty() ? QMessageBox::Information : QMessageBox::Warning);
    });
    watcher->setFuture(QtConcurrent::run([tracks, mountPoint, folder, report, cancel] {
        return Exporter::exportTracks(tracks, mountPoint, folder, report, *cancel);
    }));
}

void MainWindow::exportPlaylist() {
    const Playlist* pl = currentPlaylist();
    if (!pl || !m_snapshot) return;
    const QString name = pl->name;
    const QString mountPoint = m_snapshot->device.mountPoint;
    QVector<Track> tracks;
    for (int i : pl->trackIndexes) tracks.append(m_snapshot->tracks[i]);
    const QString folder = QFileDialog::getExistingDirectory(
        this, tr("Export “%1” to Folder").arg(name),
        QSettings().value(QStringLiteral("lastExportDir"),
                          QStandardPaths::writableLocation(QStandardPaths::MusicLocation))
            .toString());
    if (folder.isEmpty()) return;
    QString error;
    if (!Exporter::writeM3u(name, tracks, folder, &error)) {
        QMessageBox::warning(this, tr("Export Playlist"), tr("Could not write the playlist: %1").arg(error));
        return;
    }
    const auto answer = QMessageBox::question(
        this, tr("Export Playlist"),
        tr("Saved the playlist file. Also copy its %1 into the same folder so the playlist works?")
            .arg(songs(static_cast<int>(tracks.size()))),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer != QMessageBox::Yes) return;
    QSettings().setValue(QStringLiteral("lastExportDir"), folder);

    // Reuse the copy flow with an explicit track list.
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto* progress = new QProgressDialog(tr("Copying songs…"), tr("Stop"), 0, static_cast<int>(tracks.size()), this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    connect(progress, &QProgressDialog::canceled, this, [cancel] { *cancel = true; });
    QPointer<QProgressDialog> guard(progress);
    auto report = [guard](int done, int total, const QString&) {
        QMetaObject::invokeMethod(guard, [guard, done, total] {
            if (!guard) return;
            guard->setMaximum(total);
            guard->setValue(done);
        });
    };
    auto* watcher = new QFutureWatcher<Exporter::Result>(this);
    connect(watcher, &QFutureWatcher<Exporter::Result>::finished, this, [this, watcher, progress, folder] {
        const Exporter::Result r = watcher->result();
        watcher->deleteLater();
        progress->deleteLater();
        showResultDetails(this, tr("Playlist Exported"),
                          tr("Exported the playlist and %1 to %2.").arg(songs(r.copied + r.skipped),
                                                                        QDir::toNativeSeparators(folder)),
                          r.errors, r.errors.isEmpty() ? QMessageBox::Information : QMessageBox::Warning);
    });
    watcher->setFuture(QtConcurrent::run([tracks, mountPoint, folder, report, cancel] {
        return Exporter::exportTracks(tracks, mountPoint, folder, report, *cancel);
    }));
}

void MainWindow::exportPlays(const SnapshotPtr& target) {
    const SnapshotPtr snapshot = target;
    if (!snapshot) return;
    int plays = 0;
    for (const Track& t : snapshot->tracks) plays += t.recentPlayCount;
    if (plays == 0) {
        QMessageBox::information(this, tr("Export Plays"),
                                 snapshot->device.isLibrary ? tr("The library has no recent plays to export.")
                                                            : tr("The iPod has not recorded any plays since it was last synced."));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export Plays"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            .filePath(QStringLiteral(".scrobbler.log")),
        tr("Scrobbler log (*.log);;All files (*)"));
    if (path.isEmpty()) return;
    QString error;
    const int written = Exporter::writeScrobblerLog(snapshot->tracks, path, &error);
    if (written < 0) {
        QMessageBox::warning(this, tr("Export Plays"), tr("Could not write the file: %1").arg(error));
        return;
    }
    QMessageBox::information(this, tr("Plays Exported"),
                             tr("Saved %1 to %2.\n\nUpload this .scrobbler.log file with a Last.fm or "
                                "ListenBrainz scrobble-log importer.")
                                 .arg(plural(written, "play", "plays"), QDir::toNativeSeparators(path)));
}

// --- Device --------------------------------------------------------------------

void MainWindow::renameDevice() {
    if (!m_deviceSnapshot || !m_deviceSnapshot->device.canWrite || m_busy) return;
    const SnapshotPtr snapshot = m_deviceSnapshot;
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("Rename iPod"), tr("Name:"), QLineEdit::Normal,
                                              snapshot->device.name, &accepted).trimmed();
    if (!accepted || name.isEmpty() || snapshot != m_deviceSnapshot || name == snapshot->device.name) return;
    ChangeSet set;
    set.deviceName = name;
    applyTo(snapshot, set, tr("Rename iPod"));
}

void MainWindow::showBackups() {
    if (!m_deviceSnapshot) return;
    const DeviceInfo& d = m_deviceSnapshot->device;
    // Restoring only copies backed-up files back, so it stays available even
    // when saving changes is blocked (that is often when it is needed most).
    auto* dialog = new BackupsDialog(d.backupKey, true, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &BackupsDialog::backupRequested, this, [this] {
        beginBusy(tr("Backing up the iPod database…"), false);
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->createBackup(tr("Manual backup")); });
    });
    connect(m_session, &DeviceSession::backupFinished, dialog, &BackupsDialog::reload);
    connect(dialog, &BackupsDialog::restoreRequested, this, [this, dialog](const QString& path, const QString& when) {
        dialog->close();
        m_player->stop();
        beginBusy(tr("Restoring the backup from %1…").arg(when), false);
        QMetaObject::invokeMethod(m_session, [s = m_session, path, when] { s->restoreBackup(path, when); });
    });
    dialog->show();
}

void MainWindow::rebuildDatabase() {
    if (m_busy) return;
    const QString mountPoint = m_deviceSnapshot ? m_deviceSnapshot->device.mountPoint : m_unreadableMountPoint;
    if (mountPoint.isEmpty()) return;
    m_player->stop();
    beginBusy(tr("Looking at the music files on the iPod…"), false);
    QMetaObject::invokeMethod(m_session, [s = m_session, mountPoint] { s->scanForRebuild(mountPoint); });
}

void MainWindow::confirmRebuild(const RebuildPlan& plan) {
    endBusy();
    if (!plan.blocker.isEmpty()) {
        QMessageBox::warning(this, tr("Rebuild Database"), tr("The database can't be rebuilt.\n\n%1").arg(plan.blocker));
        return;
    }
    if (!plan.hasWork()) {
        QMessageBox::information(this, tr("Rebuild Database"),
                                 tr("The database already lists all %1 on the iPod. Nothing needs to be rebuilt.")
                                     .arg(plural(plan.filesOnIpod, "music file", "music files")));
        return;
    }

    const int toAdd = static_cast<int>(plan.filesToAdd.size());
    const int copies = static_cast<int>(plan.copies.size());
    const QString copiesSize = QLocale().formattedDataSize(plan.copiesBytes);
    QStringList lines;
    QString details;
    if (plan.fromScratch) {
        lines << tr("\u2022 A new database will be built from the %1 on this iPod.").arg(plural(toAdd, "song", "songs"));
        if (copies > 0) {
            lines << tr("\u2022 %1 (%2) %3 duplicates of other files and won't be added.")
                         .arg(plural(copies, "file", "files"), copiesSize, copies == 1 ? tr("is") : tr("are"));
        }
        details = tr("Song information and artwork come from the files' own tags. Playlists, play counts and "
                     "ratings were stored in the old database and can't be recovered.");
    } else {
        if (toAdd > 0) {
            lines << tr("\u2022 %1 on the iPod %2 missing from its database and will be added.")
                         .arg(plural(toAdd, "song", "songs"), toAdd == 1 ? tr("is") : tr("are"));
        }
        if (copies > 0) {
            lines << tr("\u2022 %1 (%2) %3 leftover copies of songs already on the iPod and won't be added.")
                         .arg(plural(copies, "file", "files"), copiesSize, copies == 1 ? tr("is") : tr("are"));
        }
        if (plan.missingFiles > 0) {
            lines << tr("\u2022 %1 in the database %2 no file and will be removed.")
                         .arg(plural(plan.missingFiles, "song", "songs"), plan.missingFiles == 1 ? tr("has") : tr("have"));
        }
        details = tr("Everything else, including playlists, play counts and ratings, is kept.");
    }
    QMessageBox box(QMessageBox::Question, tr("Rebuild Database"),
                    tr("Rebuilding will repair the iPod's database:\n\n%1").arg(lines.join(u'\n')), QMessageBox::Cancel,
                    this);
    box.setInformativeText(details + u' ' +
                           tr("The current database is backed up first, so this can be undone from Device \u2192 Backups."));
    if (copies > 0) {
        box.setCheckBox(new QCheckBox(tr("Also delete the %1 to free %2 (can't be undone)")
                                          .arg(plural(copies, "duplicate file", "duplicate files"), copiesSize)));
    }
    QPushButton* rebuild = box.addButton(tr("Rebuild"), QMessageBox::AcceptRole);
    box.setDefaultButton(rebuild);
    box.exec();
    if (box.clickedButton() != rebuild) return;

    RebuildPlan chosen = plan;
    chosen.deleteCopies = box.checkBox() && box.checkBox()->isChecked();
    if (!chosen.fromScratch && chosen.filesToAdd.isEmpty() && chosen.missingFiles == 0 && !chosen.deleteCopies) {
        return;  // only copies were found, and they are to be kept
    }
    m_saveTimer.start();
    beginBusy(tr("Rebuilding the database…"), true);
    QMetaObject::invokeMethod(m_session, [s = m_session, chosen] { s->rebuildDatabase(chosen); });
}

void MainWindow::ejectDevice() {
    if (!m_deviceSnapshot || m_busy) return;
    if (m_player->usesMountPoint(m_deviceSnapshot->device.mountPoint)) m_player->stop();
    beginBusy(tr("Ejecting…"), false);
    QMetaObject::invokeMethod(m_session, [s = m_session] { s->eject(); });
}

void MainWindow::requestSyncSettings() {
    if (!m_syncSettingsAction->isEnabled()) return;
    m_syncSettingsDevice = m_deviceSnapshot;
    const QString key = m_syncSettingsDevice->device.backupKey;
    updateActions();
    QMetaObject::invokeMethod(m_library, [library = m_library, key] { library->readSyncSettings(key); });
}

void MainWindow::editSyncSettings(const SnapshotPtr& ipod, const SyncSettings& settings) {
    if (!m_syncSettingsAction->isEnabled() || ipod != m_deviceSnapshot) return;
    SyncSettingsDialog dialog(ipod->device.name, *m_librarySnapshot, settings, this);
    if (dialog.exec() != QDialog::Accepted || ipod != m_deviceSnapshot) return;
    QMetaObject::invokeMethod(m_library, [library = m_library, ipod, settings = dialog.settings()] {
        library->setSyncSettings(ipod->device.backupKey, ipod->device.name, settings);
        library->readSyncSettings(ipod->device.backupKey, true);
    });
}

void MainWindow::planSync() {
    if (m_syncAction->isEnabled()) requestSyncPlan(false);
}

void MainWindow::planSyncOnConnect() {
    if (m_syncOnConnectDevice && m_syncOnConnectDevice == m_deviceSnapshot && m_syncAction->isEnabled())
        requestSyncPlan(true);
}

void MainWindow::requestSyncPlan(bool onConnect) {
    m_syncOnConnectDevice.reset();
    const auto ipod = m_deviceSnapshot;
    if (!ipod) return;
    m_syncPlanningOnConnect = onConnect;
    m_syncPlanningDevice = ipod;
    const QString message = tr("Preparing to sync…");
    beginBusy(message, false);
    startLibraryJob(message, false, true);
    const AddOptions options = Preferences::load().addOptions;
    QMetaObject::invokeMethod(m_library, [library = m_library, ipod, options, onConnect] {
        library->planSync(ipod, options, onConnect);
    });
}

void MainWindow::previewSync(const SyncSettings& settings, const SyncPlan& plan, const SyncJob& job,
                             const QList<SyncLink>& adoptedLinks) {
    const auto ipod = std::exchange(m_syncPlanningDevice, {});
    if (!ipod) return;
    finishLibraryJob();
    endBusy();
    const bool onConnect = std::exchange(m_syncPlanningOnConnect, false);
    if (ipod != m_deviceSnapshot || job.deviceKey != ipod->device.backupKey) return;
    if (plan.isEmpty()) {
        if (onConnect) return;
        QMessageBox::information(this, tr("Sync iPod"), tr("The iPod is already in sync."));
        return;
    }

    const auto library = m_librarySnapshot;
    int answer = QDialog::Rejected;
    bool review = true;
    if (onConnect && plan.removeUnknown.isEmpty() && plan.conversionUpdates.isEmpty() && plan.addAsAac.isEmpty() &&
        !plan.conversionBytesSaved) {
        QString summary = tr("%1 to add, %2 to remove")
                              .arg(plan.add.size()).arg(plan.remove.size());
        if (!plan.updateFiles.isEmpty() || !plan.updateInfo.isEmpty())
            summary += tr(", %1 to update").arg(plan.updateFiles.size() + plan.updateInfo.size());
        if (!plan.updateStats.isEmpty())
            summary += tr(", %1 play count and rating updates").arg(plan.updateStats.size());
        if (!plan.adopt.isEmpty()) summary += tr(", %1 to link").arg(plan.adopt.size());
        if (!plan.playlists.isEmpty()) summary += tr(", %1 playlist changes").arg(plan.playlists.size());

        QMessageBox prompt(QMessageBox::Question, tr("Sync %1").arg(ipod->device.name), summary,
                           QMessageBox::NoButton, this);
        auto* sync = prompt.addButton(tr("Sync"), QMessageBox::AcceptRole);
        sync->setEnabled(plan.fits());
        auto* details = prompt.addButton(tr("Review…"), QMessageBox::ActionRole);
        auto* later = prompt.addButton(tr("Not now"), QMessageBox::RejectRole);
        prompt.setDefaultButton(later);
        prompt.setEscapeButton(later);
        prompt.exec();
        review = prompt.clickedButton() == details;
        if (prompt.clickedButton() == sync) answer = QDialog::Accepted;
    }
    if (review) {
        if (ipod != m_deviceSnapshot || library != m_librarySnapshot) return;
        SyncPreviewDialog dialog(*library, *ipod, plan, this);
        answer = dialog.exec();
    }
    if (answer == SyncPreviewDialog::OpenSettings) {
        editSyncSettings(ipod, settings);
        return;
    }
    if (answer != QDialog::Accepted || !plan.fits() || ipod != m_deviceSnapshot ||
        library != m_librarySnapshot || !m_syncAction->isEnabled()) return;
    if (!job.isEmpty() && !confirmFirstWrite()) return;
    if (ipod != m_deviceSnapshot || library != m_librarySnapshot || !m_syncAction->isEnabled()) return;

    const quint64 playing = m_player->currentTrackId();
    if (m_player->mountPoint() == ipod->device.mountPoint &&
        (job.removeTracks.contains(playing) ||
         std::any_of(job.replacements.begin(), job.replacements.end(), [playing](const SyncReplacement& replacement) {
             return replacement.link.ipodTrackId == playing;
         }))) m_player->stop();
    m_syncRunning = true;
    const QString message = tr("Syncing iPod…");
    beginBusy(message, true);
    startLibraryJob(message, false, true);
    m_saveTimer.start();
    QMetaObject::invokeMethod(m_library, [library = m_library, session = m_session, job, adoptedLinks] {
        library->recordSyncLinks(job.deviceKey, adoptedLinks, {});
        QMetaObject::invokeMethod(session, [session, job] { session->sync(job); });
    });
}

void MainWindow::chooseLibraryFolder() {
    if (!m_librarySnapshot || m_libraryBusy) return;
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Add Folder to Library"));
    if (folder.isEmpty() || m_libraryBusy) return;
    startLibraryJob(tr("Scanning library folder…"));
    QMetaObject::invokeMethod(m_library, [s = m_library, folder] { s->addFolder(folder); });
}

void MainWindow::startLibraryJob(const QString& message, bool cancellable, bool quiet) {
    m_libraryBusy = true;
    m_quietLibraryMessage = quiet ? message : QString();
    if (quiet) {
        statusBar()->showMessage(message);
        updateActions();
        Q_EMIT libraryStateChanged();
        return;
    }
    m_libraryProgress = new QProgressDialog(message, cancellable ? tr("Stop") : QString(), 0, 0, this);
    m_libraryProgress->setWindowTitle(tr("Library"));
    m_libraryProgress->setMinimumDuration(300);
    m_libraryProgress->setAutoClose(false);
    m_libraryProgress->setAutoReset(false);
    m_libraryProgress->setMinimumWidth(420);
    if (cancellable) {
        connect(m_libraryProgress, &QProgressDialog::canceled, this, [this] { m_library->requestCancel(); });
    }
    updateActions();
    Q_EMIT libraryStateChanged();
}

void MainWindow::finishLibraryJob() {
    if (m_libraryProgress) {
        m_libraryProgress->hide();
        m_libraryProgress->deleteLater();
        m_libraryProgress = nullptr;
    }
    m_libraryBusy = false;
    const QString quietMessage = std::exchange(m_quietLibraryMessage, {});
    if (!quietMessage.isEmpty() && statusBar()->currentMessage() == quietMessage)
        statusBar()->clearMessage();
    updateActions();
    Q_EMIT libraryStateChanged();
}

void MainWindow::showPreferences() {
    if (m_preferencesDialog) {
        m_preferencesDialog->raise();
        m_preferencesDialog->activateWindow();
        return;
    }
    auto* dialog = new PreferencesDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_preferencesDialog = dialog;
    auto* group = new QGroupBox(tr("Library Folders"), dialog);
    auto* layout = new QVBoxLayout(group);
    auto* folders = new QListWidget(group);
    folders->setObjectName(QStringLiteral("libraryFolders"));
    folders->setFixedHeight(80);
    folders->setTextElideMode(Qt::ElideMiddle);
    folders->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(folders);

    auto* buttons = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add…"), group);
    auto* remove = new QPushButton(tr("Remove…"), group);
    auto* rescan = new QPushButton(tr("Rescan"), group);
    for (auto* button : {add, remove, rescan}) {
        button->setAutoDefault(false);
        buttons->addWidget(button);
    }
    buttons->addStretch();
    layout->addLayout(buttons);
    dialog->addLibraryFolders(group);

    auto updateRemove = [this, folders, remove] {
        remove->setEnabled(!m_libraryBusy && folders->currentItem());
    };
    auto refresh = [this, folders, add, rescan, updateRemove] {
        const QString current = folders->currentItem() ? folders->currentItem()->data(Qt::UserRole).toString()
                                                       : QString();
        folders->clear();
        for (const QString& path : m_libraryFolders) {
            auto* item = new QListWidgetItem(QDir::toNativeSeparators(path), folders);
            item->setToolTip(item->text());
            item->setData(Qt::UserRole, path);
            if (path == current) folders->setCurrentItem(item);
        }
        add->setEnabled(m_addLibraryFolderAction->isEnabled());
        rescan->setEnabled(m_rescanLibraryAction->isEnabled());
        updateRemove();
    };
    connect(this, &MainWindow::libraryStateChanged, dialog, refresh);
    connect(folders, &QListWidget::currentItemChanged, dialog, updateRemove);
    connect(add, &QPushButton::clicked, m_addLibraryFolderAction, &QAction::trigger);
    connect(rescan, &QPushButton::clicked, m_rescanLibraryAction, &QAction::trigger);
    connect(remove, &QPushButton::clicked, dialog, [this, dialog, folders] {
        if (!folders->currentItem() || m_libraryBusy) return;
        const QString folder = folders->currentItem()->data(Qt::UserRole).toString();
        if (QMessageBox::question(dialog, tr("Remove Library Folder"),
                                  tr("Remove this folder and its songs from the library? The files will stay on disk."),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes ||
            m_libraryBusy || !m_libraryFolders.contains(folder)) return;
        startLibraryJob(tr("Removing library folder…"), false);
        QMetaObject::invokeMethod(m_library, [s = m_library, folder] { s->removeFolder(folder); });
    });
    refresh();
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const Preferences p = dialog->preferences();
        p.save();
        m_browseSettings.setOptions(dialog->browseOptions());
        p.applyTheme();
        m_summaryPage->setSoundCheck(p.addOptions.setSoundCheck);
        if (!p.checkForUpdatesAutomatically) dismissUpdateNotice();
    });
    dialog->show();
}

void MainWindow::dismissUpdateNotice() {
    if (!m_updateNotice) return;
    statusBar()->removeWidget(m_updateNotice);
    m_updateNotice->deleteLater();
    m_updateNotice.clear();
}

void MainWindow::checkForUpdates(bool manual) {
    if (!m_checkUpdatesAction->isEnabled()) return;
    QSettings settings;
    if (!manual && !UpdateChecker::automaticCheckDue(
                       settings, Preferences::load().checkForUpdatesAutomatically,
                       QDateTime::currentDateTimeUtc())) {
        return;
    }

    m_checkUpdatesAction->setEnabled(false);
    m_updateChecker->check(settings, [this, manual](const UpdateChecker::Result& result) {
        using Status = UpdateChecker::Status;
        m_checkUpdatesAction->setEnabled(true);
        if (manual) {
            if (result.status != Status::Error) dismissUpdateNotice();
            auto* message = new QMessageBox(this);
            message->setAttribute(Qt::WA_DeleteOnClose);
            message->setWindowTitle(tr("Check for Updates"));
            message->setTextFormat(Qt::PlainText);
            if (result.status == Status::Available) {
                message->setText(tr("mamPod %1 is available").arg(result.release.version));
                auto* download = message->addButton(tr("Download"), QMessageBox::ActionRole);
                connect(download, &QPushButton::clicked, message, [url = result.release.url] {
                    QDesktopServices::openUrl(url);
                });
                auto* skip = message->addButton(tr("Skip This Version"), QMessageBox::ActionRole);
                connect(skip, &QPushButton::clicked, message, [version = result.release.version] {
                    QSettings settings;
                    UpdateChecker::skipVersion(settings, version);
                });
                message->setStandardButtons(QMessageBox::Close);
                message->setDefaultButton(QMessageBox::Close);
            } else if (result.status == Status::UpToDate) {
                message->setText(tr("mamPod is up to date."));
                message->setInformativeText(tr("Installed version: %1").arg(QStringLiteral(MAMPOD_VERSION)));
            } else {
                message->setIcon(QMessageBox::Warning);
                message->setText(tr("Couldn't check for updates."));
                message->setInformativeText(result.reason);
            }
            message->open();
            return;
        }

        if (result.status != Status::Available ||
            !Preferences::load().checkForUpdatesAutomatically ||
            UpdateChecker::isSkipped(QSettings(), result.release.version)) {
            return;
        }

        dismissUpdateNotice();
        auto* notice = new QWidget(statusBar());
        m_updateNotice = notice;
        auto* row = new QHBoxLayout(notice);
        row->setContentsMargins(0, 0, 0, 0);
        auto* label = new QLabel(tr("mamPod %1 is available").arg(result.release.version), notice);
        label->setTextFormat(Qt::PlainText);
        row->addWidget(label);

        auto* download = new QPushButton(tr("Download"), notice);
        auto* skip = new QPushButton(tr("Skip This Version"), notice);
        auto* close = new QPushButton(tr("Close"), notice);
        row->addWidget(download);
        row->addWidget(skip);
        row->addWidget(close);
        connect(download, &QPushButton::clicked, notice, [url = result.release.url] {
            QDesktopServices::openUrl(url);
        });
        connect(skip, &QPushButton::clicked, this, [this, version = result.release.version] {
            QSettings settings;
            UpdateChecker::skipVersion(settings, version);
            dismissUpdateNotice();
        });
        connect(close, &QPushButton::clicked, this, &MainWindow::dismissUpdateNotice);
        statusBar()->addPermanentWidget(notice);
    });
}

void MainWindow::showAbout() {
    QMessageBox::about(
        this, tr("About mamPod"),
        tr("<h3>mamPod %1</h3>"
           "<p>A free and open-source iPod manager.</p>"
           "<p>Copyright © 2026 Matt Marana<br>"
           "Licensed under the GNU General Public License v3.0 or later.</p>"
           "<p>Uses libgpod, Qt, FFmpeg, Chromaprint, TagLib, GLib, gdk-pixbuf, libplist, libxml2, SQLite and zlib. "
           "See <a href=\"https://github.com/matmar2134/mamPod/blob/main/THIRD_PARTY_NOTICES.md\">"
           "third-party notices</a> for details.</p>"
           "<p><a href=\"https://github.com/matmar2134/mamPod\">mamPod on GitHub</a></p>"
           "<p>mamPod is not affiliated with Apple Inc. iPod and iTunes are trademarks of Apple Inc.</p>")
            .arg(QStringLiteral(MAMPOD_VERSION)));
}

// --- Context menus -------------------------------------------------------------

void MainWindow::showTrackMenu(const QPoint& pos) {
    const auto index = m_table->indexAt(pos);
    if (!m_snapshot || !index.isValid()) return;
    if (!m_table->selectionModel()->isRowSelected(index.row(), {})) {
        m_table->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    showTrackMenuAt(m_table->viewport()->mapToGlobal(pos));
}

void MainWindow::addTrackNavigationActions(QMenu& menu, const QVector<Track>& tracks, bool library,
                                          const QString& mountPoint) {
    const quint64 id = tracks.isEmpty() ? 0 : tracks.first().id;
    const QString album = id ? taggedAlbumKey(tracks.first()) : QString();
    const QString artist = id ? AlbumCategoryPage::artistName(tracks.first()) : QString();
    const bool canGoToAlbum = !album.isEmpty() && std::all_of(tracks.cbegin(), tracks.cend(), [&](const Track& track) {
        return taggedAlbumKey(track) == album;
    });
    const bool canGoToArtist = !artist.isEmpty() && std::all_of(tracks.cbegin(), tracks.cend(), [&](const Track& track) {
        return !taggedAlbumKey(track).isEmpty() &&
               AlbumCategoryPage::artistName(track).compare(artist, Qt::CaseInsensitive) == 0;
    });
    const auto add = [&](const QString& text, BrowseView view, bool enabled) {
        auto* action = menu.addAction(text);
        connect(action, &QAction::triggered, this, [this, library, mountPoint, id, view] {
            // Finish the context menu before changing the widget that opened it.
            QTimer::singleShot(0, this, [this, library, mountPoint, id, view] {
                revealTrackInBrowseView(library, mountPoint, id, view);
            });
        });
        action->setEnabled(enabled);
    };
    add(tr("Go to Album"), BrowseView::Albums, canGoToAlbum);
    add(tr("Go to Artist"), BrowseView::Artists, canGoToArtist);
}

void MainWindow::showPlayingTrackMenu(const QPoint& globalPos) {
    const auto* playing = m_player->currentTrack();
    if (!playing) return;
    const QString mountPoint = m_player->mountPoint();
    const bool library = mountPoint.isEmpty();
    const auto source = library ? m_librarySnapshot : m_deviceSnapshot;
    QVector<Track> tracks;
    if (source && source->device.mountPoint == mountPoint) {
        const int index = m_browseTrackIndexes[library ? 0 : 1].value(playing->id, -1);
        if (index >= 0) tracks.append(source->tracks.at(index));
    } else if (!library && m_deviceCombo->findData(mountPoint) >= 0) {
        tracks.append(*playing);
    }
    QMenu menu(this);
    menu.addAction(tr("Go to Current Song"), this, &MainWindow::goToCurrentSong);
    addTrackNavigationActions(menu, tracks, library, mountPoint);
    menu.exec(globalPos);
}

void MainWindow::showTrackMenuAt(const QPoint& globalPos) {
    if (!m_snapshot) return;
    QMenu menu(this);
    menu.addAction(m_playAction);
    const auto tracks = selectedTracks();
    const auto mountPoint = m_snapshot->device.mountPoint;
    menu.addAction(tr("Play Next"), this, [this, tracks, mountPoint] {
        m_player->enqueue(tracks, mountPoint, true);
    })->setEnabled(!tracks.isEmpty());
    menu.addAction(tr("Add to Up Next"), this, [this, tracks, mountPoint] {
        m_player->enqueue(tracks, mountPoint, false);
    })->setEnabled(!tracks.isEmpty());
    menu.addAction(m_editAction);
    addTrackNavigationActions(menu, tracks, m_snapshot->device.isLibrary, mountPoint);
    menu.addSeparator();

    QMenu* addTo = menu.addMenu(tr("Add to Playlist"));
    addTo->setEnabled(m_newPlaylistAction->isEnabled());
    addTo->addAction(m_newPlaylistFromSelectionAction);
    bool any = false;
    const SnapshotPtr source = m_snapshot;
    for (const Playlist& pl : source->playlists) {
        if (!pl.isEditable()) continue;
        if (!any) addTo->addSeparator();
        any = true;
        const quint64 id = pl.id;
        addTo->addAction(pl.name, this, [this, source, id] {
            if (source == m_snapshot) addSelectionToPlaylist(id);
        });
    }
    if (m_snapshot->device.isLibrary) menu.addAction(m_addToIpodAction);
    menu.addAction(tr("Find Artwork for These Albums…"), this, [this] { findArtwork(true); })
        ->setEnabled(m_findArtworkAction->isEnabled());
    menu.addAction(tr("Look Up Info for These Albums…"), this, [this] { showAlbumInfoDialog(true); })
        ->setEnabled(m_albumInfoAction->isEnabled());
    if (m_snapshot->device.isLibrary) {
        menu.addAction(m_identifySongsAction);
        populateIpodPlaylists(menu.addMenu(tr("Add to iPod Playlist")));
    }
    menu.addAction(m_removeFromPlaylistAction);
    menu.addSeparator();
    menu.addAction(m_exportSelectedAction);
    menu.addAction(tr("Show in Folder"), this, [this] {
        const auto tracks = selectedTracks();
        if (tracks.isEmpty() || !m_snapshot) return;
        const QFileInfo file(tracks.first().filePath(m_snapshot->device.mountPoint));
        if (file.exists()) QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath()));
    })->setEnabled(!selectedTracks().isEmpty());
    menu.addSeparator();
    menu.addAction(m_deleteAction);
    menu.exec(globalPos);
}

void MainWindow::showPlaylistMenu(const QPoint& pos) {
    if (!m_snapshot) return;
    if (QListWidgetItem* item = m_playlists->itemAt(pos)) {
        if (item->data(PlaylistSidebar::SectionRole).toBool()) return;
        m_playlists->setCurrentItem(item);
    }
    QMenu menu(this);
    const auto* current = m_playlists->currentItem();
    if (current && current->data(PlaylistSidebar::PlayableRole).toBool()) {
        const int row = m_playlists->currentRow();
        menu.addAction(tr("Play"), this, [this, row] { playSidebarPlaylist(row, false); });
        menu.addAction(tr("Shuffle"), this, [this, row] { playSidebarPlaylist(row, true); });
        menu.addSeparator();
    }
    if (current && current->data(PlaylistSidebar::DeviceRowRole).toBool())
        menu.addAction(m_ejectAction);
    menu.addAction(m_newPlaylistAction);
    menu.addAction(m_newSmartPlaylistAction);
    if (m_editSmartPlaylistAction->isEnabled()) menu.addAction(m_editSmartPlaylistAction);
    menu.addAction(m_renamePlaylistAction);
    menu.addAction(m_deletePlaylistAction);
    menu.addSeparator();
    menu.addAction(m_exportPlaylistAction);
    if (m_removeExtraCopiesAction->isEnabled()) menu.addAction(m_removeExtraCopiesAction);
    menu.exec(m_playlists->viewport()->mapToGlobal(pos));
}

// --- Window events -------------------------------------------------------------

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls() && m_snapshot && m_snapshot->device.canWrite &&
        (m_snapshot->device.isLibrary ? !m_libraryBusy : !m_busy)) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) paths << url.toLocalFile();
    }
    if (paths.isEmpty()) return;
    event->acceptProposedAction();
    const Playlist* pl = currentPlaylist();
    addSongs(paths, m_snapshot, pl && pl->isEditable() ? pl->id : 0);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // A library scan or edit can stop between files at any time (the
    // destructor asks it to); an iPod write must finish.
    if (m_busy) {
        QMessageBox::information(this, tr("Please Wait"),
                                 tr("Wait for the current operation to finish before closing mamPod."));
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

}  // namespace mampod
