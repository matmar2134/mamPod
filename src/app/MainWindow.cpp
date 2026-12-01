#include "app/MainWindow.h"

#include "app/DeviceInfoPanel.h"
#include "device/DeviceWatcher.h"
#include "library/TrackFilterProxy.h"
#include "library/TrackTableModel.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace mampod {

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      m_watcher(new DeviceWatcher(this)),
      m_model(new TrackTableModel(this)),
      m_proxy(new TrackFilterProxy(this)),
      m_loader(new QFutureWatcher<LoadResult>(this)) {
    m_proxy->setSourceModel(m_model);
    buildUi();

    connect(m_watcher, &DeviceWatcher::ipodConnected, this, &MainWindow::onIpodConnected);
    connect(m_watcher, &DeviceWatcher::ipodDisconnected, this, &MainWindow::onIpodDisconnected);
    connect(m_loader, &QFutureWatcher<LoadResult>::finished, this, &MainWindow::onLoadFinished);

    showEmptyState(tr("Connect an iPod to get started.\n\n"
                      "Make sure disk use is enabled so it appears as a drive,\n"
                      "or use File → Open iPod Folder… to browse a copied iPod_Control folder."));
    m_watcher->start();
}

MainWindow::~MainWindow() {
    m_loader->waitForFinished();
}

void MainWindow::buildUi() {
    setWindowTitle(QStringLiteral("mamPod"));
    resize(1280, 760);

    // --- Menus -------------------------------------------------------------
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    QAction* openAction = fileMenu->addAction(tr("&Open iPod Folder…"), this, &MainWindow::openFolder);
    openAction->setShortcut(QKeySequence::Open);
    QAction* reloadAction = fileMenu->addAction(tr("&Reload"), this, [this] {
        if (m_snapshot) loadDevice(m_snapshot->device.mountPoint);
    });
    reloadAction->setShortcut(QKeySequence::Refresh);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("E&xit"), this, &QWidget::close)->setShortcut(QKeySequence::Quit);

    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));
    helpMenu->addAction(tr("&About mamPod"), this, &MainWindow::showAbout);
    helpMenu->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);

    // --- Toolbar -----------------------------------------------------------
    QToolBar* toolbar = addToolBar(tr("Main"));
    toolbar->setMovable(false);
    toolbar->addWidget(new QLabel(tr(" Device: "), toolbar));
    m_deviceCombo = new QComboBox(toolbar);
    m_deviceCombo->setMinimumContentsLength(16);
    m_deviceCombo->setPlaceholderText(tr("No iPod connected"));
    toolbar->addWidget(m_deviceCombo);
    toolbar->addAction(reloadAction);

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

    // --- Sidebar: device info + playlists ---------------------------------
    auto* sidebar = new QWidget(this);
    auto* sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    m_infoPanel = new DeviceInfoPanel(sidebar);
    m_playlists = new QListWidget(sidebar);
    m_playlists->setFrameShape(QFrame::NoFrame);
    sidebarLayout->addWidget(m_infoPanel);
    sidebarLayout->addWidget(new QLabel(tr("  Playlists"), sidebar));
    sidebarLayout->addWidget(m_playlists, 1);
    connect(m_playlists, &QListWidget::currentRowChanged, this, &MainWindow::selectPlaylist);

    // --- Track table -------------------------------------------------------
    m_table = new QTableView(this);
    m_table->setModel(m_proxy);
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(TrackTableModel::Artist, Qt::AscendingOrder);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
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

    // Fusion's default alternate row colour is very strong in dark mode.
    QPalette tablePalette = m_table->palette();
    const QColor base = tablePalette.color(QPalette::Base);
    tablePalette.setColor(QPalette::AlternateBase, base.lightness() < 128 ? base.lighter(125) : base.darker(104));
    m_table->setPalette(tablePalette);

    auto* splitter = new QSplitter(this);
    splitter->addWidget(sidebar);
    splitter->addWidget(m_table);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({260, 1020});

    // --- Empty state ---------------------------------------------------------
    m_emptyLabel = new QLabel(this);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setForegroundRole(QPalette::PlaceholderText);

    m_stack = new QStackedWidget(this);
    m_stack->addWidget(m_emptyLabel);
    m_stack->addWidget(splitter);
    setCentralWidget(m_stack);

    m_statusLabel = new QLabel(this);
    statusBar()->addWidget(m_statusLabel, 1);
    auto* readOnly = new QLabel(tr("Read-only preview — mamPod will not modify your iPod"), this);
    readOnly->setForegroundRole(QPalette::PlaceholderText);
    statusBar()->addPermanentWidget(readOnly);
}

void MainWindow::onIpodConnected(const QString& mountPoint) {
    m_deviceCombo->addItem(QDir::toNativeSeparators(mountPoint), mountPoint);
    // Auto-open the first iPod; others can be chosen from the combo box.
    if (!m_snapshot && m_loadingMountPoint.isEmpty()) {
        m_deviceCombo->setCurrentIndex(m_deviceCombo->count() - 1);
        loadDevice(mountPoint);
    }
}

void MainWindow::onIpodDisconnected(const QString& mountPoint) {
    const int index = m_deviceCombo->findData(mountPoint);
    if (index >= 0) m_deviceCombo->removeItem(index);

    if (m_snapshot && m_snapshot->device.mountPoint == mountPoint) {
        m_snapshot.reset();
        m_model->clear();
        m_playlists->clear();
        m_infoPanel->clear();
        showEmptyState(tr("The iPod was disconnected."));
        if (m_deviceCombo->count() > 0) {
            m_deviceCombo->setCurrentIndex(0);
            loadDevice(m_deviceCombo->itemData(0).toString());
        }
    }
}

void MainWindow::openFolder() {
    const QString dir = QFileDialog::getExistingDirectory(
        this, tr("Choose the folder that contains iPod_Control"));
    if (!dir.isEmpty()) openPath(dir);
}

void MainWindow::openPath(const QString& path) {
    const QString dir = QDir::fromNativeSeparators(path);
    if (!IpodDatabase::looksLikeIpod(dir)) {
        QMessageBox::warning(this, tr("Not an iPod"),
                             tr("No iPod_Control/iTunes/iTunesDB file was found in\n%1")
                                 .arg(QDir::toNativeSeparators(dir)));
        return;
    }
    loadDevice(dir);
}

void MainWindow::loadDevice(const QString& mountPoint) {
    if (mountPoint.isEmpty() || m_loader->isRunning()) return;
    m_loadingMountPoint = mountPoint;
    showEmptyState(tr("Reading %1…").arg(QDir::toNativeSeparators(mountPoint)));
    m_loader->setFuture(QtConcurrent::run([mountPoint] { return IpodDatabase::load(mountPoint); }));
}

void MainWindow::onLoadFinished() {
    const QString mountPoint = std::exchange(m_loadingMountPoint, QString());
    LoadResult result = m_loader->result();
    if (!result.snapshot) {
        showEmptyState(tr("Could not read the iPod at %1:\n\n%2")
                           .arg(QDir::toNativeSeparators(mountPoint), result.error));
        return;
    }
    showSnapshot(std::make_shared<const IpodSnapshot>(std::move(*result.snapshot)));
}

void MainWindow::showSnapshot(std::shared_ptr<const IpodSnapshot> snapshot) {
    m_snapshot = std::move(snapshot);
    m_model->setSnapshot(m_snapshot);
    m_infoPanel->setDevice(m_snapshot->device, static_cast<int>(m_snapshot->tracks.size()));

    const QSignalBlocker block(m_playlists);
    m_playlists->clear();
    int master = 0;
    for (int i = 0; i < m_snapshot->playlists.size(); ++i) {
        const Playlist& pl = m_snapshot->playlists[i];
        QString label = pl.name;
        if (pl.isSmart) label += tr("  (smart)");
        auto* item = new QListWidgetItem(label, m_playlists);
        item->setData(Qt::UserRole, i);
        item->setToolTip(tr("%n song(s)", nullptr, static_cast<int>(pl.trackIndexes.size())));
        if (pl.isMaster) {
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
            master = i;
        }
    }
    m_playlists->setCurrentRow(master);
    selectPlaylist(master);

    const QString name = m_snapshot->device.name.isEmpty() ? tr("iPod") : m_snapshot->device.name;
    setWindowTitle(tr("%1 — mamPod").arg(name));
    m_stack->setCurrentIndex(1);
}

void MainWindow::showEmptyState(const QString& message) {
    m_emptyLabel->setText(message);
    m_stack->setCurrentIndex(0);
    m_statusLabel->clear();
    setWindowTitle(QStringLiteral("mamPod"));
}

void MainWindow::selectPlaylist(int row) {
    if (!m_snapshot) return;
    QListWidgetItem* item = m_playlists->item(row);
    m_model->showPlaylist(item ? item->data(Qt::UserRole).toInt() : -1);
    updateStatus();
}

void MainWindow::updateStatus() {
    if (!m_snapshot) return;
    qint64 ms = 0;
    qint64 bytes = 0;
    const int rows = m_proxy->rowCount();
    for (int r = 0; r < rows; ++r) {
        const QModelIndex src = m_proxy->mapToSource(m_proxy->index(r, 0));
        ms += m_model->index(src.row(), TrackTableModel::Length).data(TrackTableModel::SortRole).toLongLong();
        bytes += m_model->index(src.row(), TrackTableModel::Size).data(TrackTableModel::SortRole).toLongLong();
    }
    const QLocale locale;
    const double hours = double(ms) / 3'600'000.0;
    const QString duration = hours >= 24 ? tr("%1 days").arg(locale.toString(hours / 24.0, 'f', 1))
                                         : tr("%1 hours").arg(locale.toString(hours, 'f', 1));
    m_statusLabel->setText(tr("%1 songs · %2 · %3")
                               .arg(locale.toString(rows), duration, locale.formattedDataSize(bytes, 1)));
}

void MainWindow::showAbout() {
    QMessageBox::about(
        this, tr("About mamPod"),
        tr("<h3>mamPod %1</h3>"
           "<p>A free and open-source iPod manager.</p>"
           "<p>Copyright © 2026 Matt Marana<br>"
           "Licensed under the GNU General Public License v3.0 or later.</p>"
           "<p>Uses libgpod, GLib, gdk-pixbuf, libplist, SQLite, zlib and Qt. "
           "See THIRD_PARTY_NOTICES.md for their licenses.</p>"
           "<p>mamPod is not affiliated with Apple Inc. iPod and iTunes are trademarks of Apple Inc.</p>")
            .arg(QStringLiteral(MAMPOD_VERSION)));
}

}  // namespace mampod
