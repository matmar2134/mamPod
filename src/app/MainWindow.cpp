#include "app/MainWindow.h"

#include "app/BackupsDialog.h"
#include "app/DeviceInfoPanel.h"
#include "app/NowPlayingBar.h"
#include "app/PlaylistSidebar.h"
#include "app/Preferences.h"
#include "app/TrackEditDialog.h"
#include "device/DeviceSession.h"
#include "device/DeviceWatcher.h"
#include "device/Ejector.h"
#include "device/IpodDatabase.h"
#include "library/Exporter.h"
#include "library/Plural.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"
#include "media/Transcoder.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QUrl>
#include <QDirIterator>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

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
    buildUi();
    connectSession();
    setAcceptDrops(true);

    connect(m_watcher, &DeviceWatcher::ipodConnected, this, &MainWindow::onIpodConnected);
    connect(m_watcher, &DeviceWatcher::ipodDisconnected, this, &MainWindow::onIpodDisconnected);
    connect(m_watcher, &DeviceWatcher::macIpodDetected, m_macIpodWarning, &QWidget::setVisible);

    showEmptyState(tr("Connect an iPod to get started.\n\n"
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
    }
}

MainWindow::~MainWindow() {
    m_player->stop();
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
    m_reloadAction = make(tr("&Reload"), [this] {
        if (m_snapshot) {
            loadDevice(m_snapshot->device.mountPoint);
        } else if (m_deviceCombo->currentIndex() >= 0) {
            loadDevice(m_deviceCombo->currentData().toString());
        }
    }, QKeySequence::Refresh);
    m_reloadAction->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    m_renameDeviceAction = make(tr("&Rename iPod…"), &MainWindow::renameDevice);

    m_addFilesAction = make(tr("&Add Songs…"), &MainWindow::chooseFilesToAdd, QKeySequence(tr("Ctrl+Shift+A")));
    m_addFilesAction->setIcon(style()->standardIcon(QStyle::SP_FileDialogNewFolder));
    m_addFolderAction = make(tr("Add &Folder…"), &MainWindow::chooseFolderToAdd);
    m_exportSelectedAction = make(tr("Copy Selected Songs to Computer…"), [this] { exportSongs(true); });
    m_exportAllAction = make(tr("Copy All Songs to Computer…"), [this] { exportSongs(false); });
    m_exportPlaylistAction = make(tr("Export Playlist…"), &MainWindow::exportPlaylist);
    m_exportPlaysAction = make(tr("Export Plays for Last.fm / ListenBrainz…"), &MainWindow::exportPlays);

    m_playAction = make(tr("&Play"), &MainWindow::playSelected);
    m_editAction = make(tr("Song &Info…"), &MainWindow::editSelected, QKeySequence(tr("Ctrl+I")));
    m_deleteAction = make(tr("&Delete from iPod…"), &MainWindow::deleteSelected);
    m_removeFromPlaylistAction = make(tr("&Remove from Playlist"), &MainWindow::removeSelectionFromPlaylist);

    m_newPlaylistAction = make(tr("&New Playlist…"), [this] { newPlaylist(false); }, QKeySequence::New);
    m_newPlaylistFromSelectionAction =
        make(tr("New Playlist from &Selection…"), [this] { newPlaylist(true); }, QKeySequence(tr("Ctrl+Shift+N")));
    m_renamePlaylistAction = make(tr("Re&name Playlist…"), &MainWindow::renamePlaylist);
    m_deletePlaylistAction = make(tr("De&lete Playlist…"), &MainWindow::deletePlaylist);

    m_backupAction = make(tr("&Back Up Database Now"), [this] {
        beginBusy(tr("Backing up the iPod database…"), false);
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->createBackup(tr("Manual backup")); });
    });
    m_backupsAction = make(tr("Back&ups…"), &MainWindow::showBackups);
    m_rebuildAction = make(tr("Re&build Database…"), &MainWindow::rebuildDatabase);
    m_ejectAction = make(tr("&Eject"), &MainWindow::ejectDevice, QKeySequence(tr("Ctrl+E")));
    m_ejectAction->setIcon(style()->standardIcon(QStyle::SP_DialogCloseButton));
    m_preferencesAction = make(tr("&Preferences…"), &MainWindow::showPreferences, QKeySequence::Preferences);
    if (m_preferencesAction->shortcut().isEmpty()) m_preferencesAction->setShortcut(QKeySequence(tr("Ctrl+,")));
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(m_addFilesAction);
    file->addAction(m_addFolderAction);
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
    edit->addAction(m_removeFromPlaylistAction);
    edit->addAction(m_deleteAction);
    edit->addSeparator();
    edit->addAction(m_preferencesAction);

    QMenu* playlist = menuBar()->addMenu(tr("&Playlist"));
    playlist->addAction(m_newPlaylistAction);
    playlist->addAction(m_newPlaylistFromSelectionAction);
    playlist->addAction(m_renamePlaylistAction);
    playlist->addAction(m_deletePlaylistAction);

    QMenu* device = menuBar()->addMenu(tr("&Device"));
    device->addAction(m_reloadAction);
    device->addAction(m_renameDeviceAction);
    device->addAction(m_backupAction);
    device->addAction(m_backupsAction);
    device->addAction(m_rebuildAction);
    device->addSeparator();
    device->addAction(m_ejectAction);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&Getting Started && Troubleshooting"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/matmar2134/mamPod#getting-started-windows")));
    });
    help->addAction(tr("&Download the Latest Version"), this, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/matmar2134/mamPod/releases")));
    });
    help->addSeparator();
    help->addAction(tr("&About mamPod"), this, &MainWindow::showAbout);
    help->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);
}

void MainWindow::buildUi() {
    setWindowTitle(QStringLiteral("mamPod"));
    resize(1320, 800);

    // --- Toolbar -----------------------------------------------------------
    QToolBar* toolbar = addToolBar(tr("Main"));
    toolbar->setMovable(false);
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->addWidget(new QLabel(tr(" Device: "), toolbar));
    m_deviceCombo = new QComboBox(toolbar);
    m_deviceCombo->setMinimumContentsLength(14);
    m_deviceCombo->setPlaceholderText(tr("No iPod connected"));
    toolbar->addWidget(m_deviceCombo);
    toolbar->addAction(m_reloadAction);
    toolbar->addAction(m_ejectAction);
    toolbar->addSeparator();
    toolbar->addAction(m_addFilesAction);

    auto* spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);

    m_search = new QLineEdit(toolbar);
    m_search->setPlaceholderText(tr("Search songs, artists, albums…"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(320);
    toolbar->addWidget(m_search);

    auto* focusSearch = new QAction(this);
    focusSearch->setShortcut(QKeySequence::Find);
    connect(focusSearch, &QAction::triggered, m_search, qOverload<>(&QWidget::setFocus));
    addAction(focusSearch);

    connect(m_search, &QLineEdit::textChanged, m_proxy, &TrackFilterProxy::setSearchText);
    connect(m_search, &QLineEdit::textChanged, this, &MainWindow::updateStatus);
    connect(m_deviceCombo, &QComboBox::activated, this, [this](int index) {
        loadDevice(m_deviceCombo->itemData(index).toString());
    });

    // --- Sidebar: device info, artwork, playlists ---------------------------
    auto* sidebar = new QWidget(this);
    auto* sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    m_infoPanel = new DeviceInfoPanel(sidebar);
    m_artwork = new QLabel(sidebar);
    m_artwork->setAlignment(Qt::AlignCenter);
    m_artwork->setFixedHeight(kArtworkSize);
    m_artwork->setMinimumWidth(1);
    m_artwork->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_artwork->setForegroundRole(QPalette::PlaceholderText);
    m_playlists = new PlaylistSidebar(sidebar);
    m_playlists->setFrameShape(QFrame::NoFrame);
    m_playlists->setContextMenuPolicy(Qt::CustomContextMenu);
    sidebarLayout->addWidget(m_infoPanel);
    sidebarLayout->addWidget(new QLabel(tr("  Playlists"), sidebar));
    sidebarLayout->addWidget(m_playlists, 1);
    sidebarLayout->addWidget(m_artwork);
    connect(m_playlists, &QListWidget::currentRowChanged, this, &MainWindow::selectPlaylist);
    connect(m_playlists, &QWidget::customContextMenuRequested, this, &MainWindow::showPlaylistMenu);
    connect(m_playlists, &PlaylistSidebar::tracksDropped, this, [this](quint64 playlistId, const QList<quint64>& ids) {
        PlaylistChange change;
        change.kind = PlaylistChange::Kind::AddTracks;
        change.playlistId = playlistId;
        change.trackIds = ids;
        ChangeSet set;
        set.playlists << change;
        apply(set, tr("Add %1 to a playlist").arg(songs(static_cast<int>(ids.size()))));
    });

    // --- Track table -------------------------------------------------------
    m_table = new QTableView(this);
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
        const QVector<Track> selected = selectedTracks();
        showArtworkFor(selected.isEmpty() ? m_player->currentTrackId() : selected.first().id);
    });

    // Table-only shortcuts, so typing in the search box is unaffected.
    auto* playPause = new QAction(this);
    playPause->setShortcut(Qt::Key_Space);
    playPause->setShortcutContext(Qt::WidgetShortcut);
    m_table->addAction(playPause);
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
    splitter->addWidget(m_table);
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
    connect(playPause, &QAction::triggered, m_player, &NowPlayingBar::togglePlayPause);
    connect(m_player, &NowPlayingBar::currentTrackChanged, this, [this](quint64 id) {
        if (selectedTracks().isEmpty() && id != 0) showArtworkFor(id);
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
    connect(m_session, &DeviceSession::opened, this, [this](const SnapshotPtr& snapshot) {
        m_loadingMountPoint.clear();
        m_unreadableMountPoint.clear();
        showSnapshot(snapshot);
    });
    connect(m_session, &DeviceSession::openFailed, this, [this](const QString& mountPoint, const QString& error) {
        m_loadingMountPoint.clear();
        m_unreadableMountPoint = mountPoint;
        m_snapshot.reset();
        updateActions();
        showEmptyState(tr("Could not read the iPod's database at %1:\n%2\n\n"
                          "If the iPod shows \u201cNo Music\u201d or its database is damaged, "
                          "Device \u2192 Rebuild Database can recover the songs from the music files on it.")
                           .arg(QDir::toNativeSeparators(mountPoint), error));
    });
    connect(m_session, &DeviceSession::rebuildScanned, this, &MainWindow::confirmRebuild);
    connect(m_session, &DeviceSession::artworkReady, this, [this](quint64 id, const QImage& image) {
        if (id != m_artworkTrackId) return;
        if (image.isNull()) {
            m_artwork->setPixmap({});
            m_artwork->setText(tr("No artwork"));
        } else {
            m_artwork->setPixmap(QPixmap::fromImage(image));
        }
    });
    connect(m_session, &DeviceSession::progress, this, [this](const QString& message, int done, int total) {
        if (!m_progress) return;
        m_progress->setLabelText(message);
        m_progress->setMaximum(std::max(total, 0));
        m_progress->setValue(total > 0 ? done : 0);
    });
    connect(m_session, &DeviceSession::changesApplied, this,
            [this](const ChangeResult& result, const SnapshotPtr& snapshot) {
                endBusy();
                if (snapshot) showSnapshot(snapshot);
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
                    m_snapshot.reset();
                    m_model->clear();
                    m_playlists->clear();
                    m_infoPanel->clear();
                    updateActions();
                    showEmptyState(tr("It is now safe to disconnect your iPod."));
                    statusBar()->showMessage(tr("It is now safe to disconnect the iPod at %1.")
                                                 .arg(QDir::toNativeSeparators(mountPoint)),
                                             10000);
                    // Switch to another connected iPod, if there is one.
                    if (m_deviceCombo->count() > 0) {
                        m_deviceCombo->setCurrentIndex(0);
                        loadDevice(m_deviceCombo->itemData(0).toString());
                    }
                } else {
                    QMessageBox::warning(this, tr("Could Not Eject"), message);
                    loadDevice(mountPoint);
                }
            });
}

// --- Device lifecycle -------------------------------------------------------

void MainWindow::onIpodConnected(const QString& mountPoint) {
    if (m_deviceCombo->findData(mountPoint) < 0) {
        m_deviceCombo->addItem(QDir::toNativeSeparators(mountPoint), mountPoint);
    }
    // Auto-open the first iPod; others can be chosen from the combo box.
    if (!m_snapshot && m_loadingMountPoint.isEmpty() && !m_busy) {
        m_deviceCombo->setCurrentIndex(m_deviceCombo->findData(mountPoint));
        loadDevice(mountPoint);
    }
    updateActions();
}

void MainWindow::onIpodDisconnected(const QString& mountPoint) {
    const int index = m_deviceCombo->findData(mountPoint);
    if (index >= 0) m_deviceCombo->removeItem(index);

    if (m_snapshot && m_snapshot->device.mountPoint == mountPoint) {
        m_player->stop();
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->close(); });
        m_snapshot.reset();
        m_model->clear();
        m_playlists->clear();
        m_infoPanel->clear();
        updateActions();
        showEmptyState(tr("The iPod was disconnected."));
        if (m_deviceCombo->count() > 0) {
            m_deviceCombo->setCurrentIndex(0);
            loadDevice(m_deviceCombo->itemData(0).toString());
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

void MainWindow::loadDevice(const QString& mountPoint) {
    if (mountPoint.isEmpty() || m_busy || !m_loadingMountPoint.isEmpty()) return;
    m_player->stop();
    m_loadingMountPoint = mountPoint;
    m_unreadableMountPoint.clear();
    m_snapshot.reset();
    m_model->clear();
    updateActions();
    showEmptyState(tr("Reading %1…").arg(QDir::toNativeSeparators(mountPoint)));
    QMetaObject::invokeMethod(m_session, [s = m_session, mountPoint] { s->open(mountPoint); });
}

void MainWindow::showSnapshot(const SnapshotPtr& snapshot) {
    // Remember which playlist was showing so it stays selected after a change.
    if (const Playlist* current = currentPlaylist()) {
        m_restorePlaylistId = current->id;
        m_restorePlaylistKind = static_cast<int>(current->kind);
    }

    m_snapshot = snapshot;
    m_model->setSnapshot(m_snapshot);
    m_infoPanel->setDevice(m_snapshot->device, static_cast<int>(m_snapshot->tracks.size()));

    int select = 0;
    {
        const QSignalBlocker block(m_playlists);
        m_playlists->clear();
        for (int i = 0; i < m_snapshot->playlists.size(); ++i) {
            const Playlist& pl = m_snapshot->playlists[i];
            QString label = pl.name;
            if (pl.kind == Playlist::Kind::Smart) label += tr("  (smart)");
            auto* item = new QListWidgetItem(label, m_playlists);
            item->setData(PlaylistSidebar::PlaylistIndexRole, i);
            item->setData(PlaylistSidebar::PlaylistIdRole, QVariant::fromValue(pl.id));
            item->setData(PlaylistSidebar::EditableRole, pl.isEditable() && m_snapshot->device.canWrite);
            item->setToolTip(songs(static_cast<int>(pl.trackIndexes.size())));
            if (pl.kind == Playlist::Kind::Master) {
                QFont f = item->font();
                f.setBold(true);
                item->setFont(f);
            } else if (pl.kind == Playlist::Kind::Duplicates) {
                QFont f = item->font();
                f.setItalic(true);
                item->setFont(f);
            }
            const bool sameId = m_restorePlaylistId != 0 && pl.id == m_restorePlaylistId;
            const bool sameVirtual = m_restorePlaylistId == 0 && static_cast<int>(pl.kind) == m_restorePlaylistKind;
            if (sameId || sameVirtual) select = i;
        }
    }
    m_playlists->setCurrentRow(select);
    selectPlaylist(select);

    const DeviceInfo& d = m_snapshot->device;
    if (!d.canWrite) {
        m_modeLabel->setText(tr("Read-only: %1").arg(d.writeBlocker));
    } else if (!d.isDrive) {
        m_modeLabel->setText(tr("Editing a copied iPod folder · changes are backed up automatically"));
    } else {
        m_modeLabel->setText(tr("Changes are backed up automatically"));
    }

    setWindowTitle(tr("%1 — mamPod").arg(d.name.isEmpty() ? tr("iPod") : d.name));
    if (const int index = m_deviceCombo->findData(d.mountPoint); index >= 0) {
        const QString path = QDir::toNativeSeparators(d.mountPoint);
        m_deviceCombo->setItemText(index, d.name.isEmpty() ? path : tr("%1 (%2)").arg(d.name, path));
    }
    m_stack->setCurrentIndex(1);
    updateActions();
}

void MainWindow::showEmptyState(const QString& message) {
    m_emptyLabel->setText(message);
    m_stack->setCurrentIndex(0);
    m_statusLabel->clear();
    m_modeLabel->clear();
    m_artwork->clear();
    setWindowTitle(QStringLiteral("mamPod"));
}

// --- Selection helpers --------------------------------------------------------

const Playlist* MainWindow::currentPlaylist() const {
    if (!m_snapshot) return nullptr;
    const QListWidgetItem* item = m_playlists->currentItem();
    if (!item) return nullptr;
    const int index = item->data(PlaylistSidebar::PlaylistIndexRole).toInt();
    return index >= 0 && index < m_snapshot->playlists.size() ? &m_snapshot->playlists[index] : nullptr;
}

QVector<Track> MainWindow::selectedTracks() const {
    QVector<Track> result;
    if (!m_snapshot) return result;
    QModelIndexList rows = m_table->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    for (const QModelIndex& index : rows) {
        if (const Track* t = m_model->trackAt(m_proxy->mapToSource(index).row())) result.append(*t);
    }
    return result;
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

void MainWindow::selectPlaylist(int row) {
    if (!m_snapshot) return;
    QListWidgetItem* item = m_playlists->item(row);
    m_model->showPlaylist(item ? item->data(PlaylistSidebar::PlaylistIndexRole).toInt() : -1);
    updateStatus();
    updateActions();
}

void MainWindow::updateStatus() {
    if (!m_snapshot) return;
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
    const bool open = m_snapshot != nullptr && !m_busy;
    const bool writable = open && m_snapshot->device.canWrite;
    const bool hasSelection = open && m_table->selectionModel()->hasSelection();
    const Playlist* pl = open ? currentPlaylist() : nullptr;
    const bool inEditablePlaylist = writable && pl && pl->isEditable();

    m_reloadAction->setEnabled(open || (!m_busy && m_deviceCombo && m_deviceCombo->count() > 0));
    m_renameDeviceAction->setEnabled(writable);
    m_model->setEditingEnabled(writable);
    m_addFilesAction->setEnabled(writable);
    m_addFolderAction->setEnabled(writable);
    m_exportSelectedAction->setEnabled(hasSelection);
    m_exportAllAction->setEnabled(open);
    m_exportPlaylistAction->setEnabled(open && pl);
    m_exportPlaysAction->setEnabled(open);
    m_playAction->setEnabled(hasSelection);
    m_editAction->setEnabled(writable && hasSelection);
    m_deleteAction->setEnabled(writable && hasSelection);
    m_removeFromPlaylistAction->setEnabled(inEditablePlaylist && hasSelection);
    m_newPlaylistAction->setEnabled(writable);
    m_newPlaylistFromSelectionAction->setEnabled(writable && hasSelection);
    m_renamePlaylistAction->setEnabled(inEditablePlaylist);
    m_deletePlaylistAction->setEnabled(inEditablePlaylist);
    m_backupAction->setEnabled(open);
    m_backupsAction->setEnabled(open);
    m_rebuildAction->setEnabled(writable || (!m_busy && !m_snapshot && !m_unreadableMountPoint.isEmpty()));
    m_ejectAction->setEnabled(open && m_snapshot->device.isDrive && Ejector::isSupported());

    // Delete removes from the playlist inside a playlist, and from the iPod in
    // the library (Shift+Delete always deletes from the iPod).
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
        return;
    }
    QMetaObject::invokeMethod(m_session, [s = m_session, trackId] { s->requestArtwork(trackId, kArtworkSize); });
}

void MainWindow::playSelected() {
    if (!m_snapshot) return;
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
    if (!m_snapshot || m_busy || changes.isEmpty()) return;
    const SnapshotPtr snapshot = m_snapshot;
    if (!snapshot->device.canWrite) {
        QMessageBox::information(this, tr("Read-Only"), snapshot->device.writeBlocker);
        return;
    }
    if (!confirmFirstWrite() || snapshot != m_snapshot) return;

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
        if (answer == QMessageBox::Cancel || snapshot != m_snapshot) return;
        if (answer == QMessageBox::Yes) exportPlays();
    }

    if (std::any_of(changes.addFiles.begin(), changes.addFiles.end(),
                    [](const QString& f) { return !Transcoder::isNativeFormat(f); }) &&
        Transcoder::ffmpegPath().isEmpty()) {
        QMessageBox::warning(this, tr("Converter Missing"),
                             tr("Some files need converting, but ffmpeg was not found next to mamPod or on the PATH. "
                                "Those files will be skipped."));
    }

    if (snapshot != m_snapshot || m_busy) return;
    // Release any file the player holds that might be deleted.
    if (!changes.deleteTracks.isEmpty() && changes.deleteTracks.contains(m_player->currentTrackId())) m_player->stop();

    beginBusy(description, !changes.addFiles.isEmpty());
    m_saveTimer.start();
    QMetaObject::invokeMethod(m_session, [s = m_session, changes, description] { s->applyChanges(changes, description); });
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

void MainWindow::addSongs(const QStringList& paths) {
    if (!m_snapshot) return;
    const QStringList files = expandAudioFiles(paths);
    if (files.isEmpty()) {
        QMessageBox::information(this, tr("Add Songs"), tr("No supported audio files were found."));
        return;
    }
    ChangeSet set;
    set.addFiles = files;
    set.addOptions = Preferences::load().addOptions;
    if (const Playlist* pl = currentPlaylist(); pl && pl->isEditable()) set.addToPlaylist = pl->id;
    apply(set, tr("Add %1").arg(songs(static_cast<int>(files.size()))));
}

void MainWindow::chooseFilesToAdd() {
    QSettings settings;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Add Songs to iPod"), settings.value(QStringLiteral("lastAddDir")).toString(),
        Transcoder::inputFilters().join(QStringLiteral(";;")));
    if (files.isEmpty()) return;
    settings.setValue(QStringLiteral("lastAddDir"), QFileInfo(files.first()).absolutePath());
    addSongs(files);
}

void MainWindow::chooseFolderToAdd() {
    QSettings settings;
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Add Folder to iPod"),
                                                          settings.value(QStringLiteral("lastAddDir")).toString());
    if (dir.isEmpty()) return;
    settings.setValue(QStringLiteral("lastAddDir"), dir);
    addSongs({dir});
}

void MainWindow::deleteSelected() {
    const QVector<Track> tracks = selectedTracks();
    if (tracks.isEmpty()) return;
    const QString what = tracks.size() == 1 ? QStringLiteral("“%1”").arg(tracks.first().title)
                                            : songs(static_cast<int>(tracks.size()));
    const auto answer = QMessageBox::warning(
        this, tr("Delete from iPod"),
        tr("Delete %1 from the iPod?\n\nThe music files are removed from the iPod. Make sure you have a copy "
           "elsewhere if you want to keep them.")
            .arg(what),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes) return;
    ChangeSet set;
    set.deleteTracks = ids(tracks);
    apply(set, tr("Delete %1").arg(songs(static_cast<int>(tracks.size()))));
}

void MainWindow::editSelected() {
    const QVector<Track> tracks = selectedTracks();
    if (tracks.isEmpty()) return;
    TrackEditDialog dialog(tracks, this);
    if (dialog.exec() != QDialog::Accepted) return;
    const TrackEdit edit = dialog.edit();
    if (edit.trackIds.isEmpty()) return;
    ChangeSet set;
    set.edits << edit;
    apply(set, tr("Edit %1").arg(songs(static_cast<int>(tracks.size()))));
}

void MainWindow::newPlaylist(bool fromSelection) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("New Playlist"), tr("Name:"), QLineEdit::Normal,
                                               tr("Untitled Playlist"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Create;
    change.name = name;
    if (fromSelection) change.trackIds = ids(selectedTracks());
    ChangeSet set;
    set.playlists << change;
    apply(set, tr("Create playlist “%1”").arg(name));
}

void MainWindow::renamePlaylist() {
    const Playlist* pl = currentPlaylist();
    if (!pl || !pl->isEditable()) return;
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, tr("Rename Playlist"), tr("Name:"), QLineEdit::Normal, pl->name, &ok).trimmed();
    if (!ok || name.isEmpty() || name == pl->name) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Rename;
    change.playlistId = pl->id;
    change.name = name;
    ChangeSet set;
    set.playlists << change;
    apply(set, tr("Rename playlist to “%1”").arg(name));
}

void MainWindow::deletePlaylist() {
    const Playlist* pl = currentPlaylist();
    if (!pl || !pl->isEditable()) return;
    const auto answer =
        QMessageBox::question(this, tr("Delete Playlist"),
                              tr("Delete the playlist “%1”?\n\nThe songs stay on the iPod.").arg(pl->name),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes) return;
    PlaylistChange change;
    change.kind = PlaylistChange::Kind::Delete;
    change.playlistId = pl->id;
    ChangeSet set;
    set.playlists << change;
    m_restorePlaylistId = 0;
    m_restorePlaylistKind = static_cast<int>(Playlist::Kind::Master);
    apply(set, tr("Delete playlist “%1”").arg(pl->name));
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

    const QString mountPoint = m_snapshot->device.mountPoint;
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
    QVector<Track> tracks;
    for (int i : pl->trackIndexes) tracks.append(m_snapshot->tracks[i]);
    const QString folder = QFileDialog::getExistingDirectory(
        this, tr("Export “%1” to Folder").arg(pl->name),
        QSettings().value(QStringLiteral("lastExportDir"),
                          QStandardPaths::writableLocation(QStandardPaths::MusicLocation))
            .toString());
    if (folder.isEmpty()) return;
    QString error;
    if (!Exporter::writeM3u(pl->name, tracks, folder, &error)) {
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
    const QString mountPoint = m_snapshot->device.mountPoint;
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

void MainWindow::exportPlays() {
    if (!m_snapshot) return;
    int plays = 0;
    for (const Track& t : m_snapshot->tracks) plays += t.recentPlayCount;
    if (plays == 0) {
        QMessageBox::information(this, tr("Export Plays"),
                                 tr("The iPod has not recorded any plays since it was last synced."));
        return;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export Plays"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            .filePath(QStringLiteral(".scrobbler.log")),
        tr("Scrobbler log (*.log);;All files (*)"));
    if (path.isEmpty()) return;
    QString error;
    const int written = Exporter::writeScrobblerLog(m_snapshot->tracks, path, &error);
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
    if (!m_snapshot || !m_snapshot->device.canWrite || m_busy) return;
    const SnapshotPtr snapshot = m_snapshot;
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("Rename iPod"), tr("Name:"), QLineEdit::Normal,
                                              snapshot->device.name, &accepted).trimmed();
    if (!accepted || name.isEmpty() || snapshot != m_snapshot || name == snapshot->device.name) return;
    ChangeSet set;
    set.deviceName = name;
    apply(set, tr("Rename iPod"));
}

void MainWindow::showBackups() {
    if (!m_snapshot) return;
    const DeviceInfo& d = m_snapshot->device;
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
    const QString mountPoint = m_snapshot ? m_snapshot->device.mountPoint : m_unreadableMountPoint;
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
    if (!m_snapshot || m_busy) return;
    m_player->stop();
    beginBusy(tr("Ejecting…"), false);
    QMetaObject::invokeMethod(m_session, [s = m_session] { s->eject(); });
}

void MainWindow::showPreferences() {
    PreferencesDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) return;
    const Preferences p = dialog.preferences();
    p.save();
    p.applyTheme();
}

void MainWindow::showAbout() {
    QMessageBox::about(
        this, tr("About mamPod"),
        tr("<h3>mamPod %1</h3>"
           "<p>A free and open-source iPod manager.</p>"
           "<p>Copyright © 2026 Matt Marana<br>"
           "Licensed under the GNU General Public License v3.0 or later.</p>"
           "<p>Uses libgpod, Qt, FFmpeg, TagLib, GLib, gdk-pixbuf, libplist, libxml2, SQLite and zlib. "
           "See THIRD_PARTY_NOTICES.md for their licenses.</p>"
           "<p>mamPod is not affiliated with Apple Inc. iPod and iTunes are trademarks of Apple Inc.</p>")
            .arg(QStringLiteral(MAMPOD_VERSION)));
}

// --- Context menus -------------------------------------------------------------

void MainWindow::showTrackMenu(const QPoint& pos) {
    if (!m_snapshot || !m_table->indexAt(pos).isValid()) return;
    QMenu menu(this);
    menu.addAction(m_playAction);
    menu.addAction(m_editAction);
    menu.addSeparator();

    QMenu* addTo = menu.addMenu(tr("Add to Playlist"));
    addTo->setEnabled(m_snapshot->device.canWrite && !m_busy);
    addTo->addAction(m_newPlaylistFromSelectionAction);
    bool any = false;
    for (const Playlist& pl : m_snapshot->playlists) {
        if (!pl.isEditable()) continue;
        if (!any) addTo->addSeparator();
        any = true;
        const quint64 id = pl.id;
        addTo->addAction(pl.name, this, [this, id] { addSelectionToPlaylist(id); });
    }
    menu.addAction(m_removeFromPlaylistAction);
    menu.addSeparator();
    menu.addAction(m_exportSelectedAction);
    menu.addSeparator();
    menu.addAction(m_deleteAction);
    menu.exec(m_table->viewport()->mapToGlobal(pos));
}

void MainWindow::showPlaylistMenu(const QPoint& pos) {
    if (!m_snapshot) return;
    if (QListWidgetItem* item = m_playlists->itemAt(pos)) m_playlists->setCurrentItem(item);
    QMenu menu(this);
    menu.addAction(m_newPlaylistAction);
    menu.addAction(m_renamePlaylistAction);
    menu.addAction(m_deletePlaylistAction);
    menu.addSeparator();
    menu.addAction(m_exportPlaylistAction);
    menu.exec(m_playlists->viewport()->mapToGlobal(pos));
}

// --- Window events -------------------------------------------------------------

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls() && m_snapshot && m_snapshot->device.canWrite && !m_busy) {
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
    addSongs(paths);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_busy) {
        QMessageBox::information(this, tr("Please Wait"),
                                 tr("mamPod is still saving changes to the iPod. Close it when it has finished."));
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

}  // namespace mampod
