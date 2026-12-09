#pragma once

#include "app/BrowseSettings.h"
#include "library/AlbumGroups.h"

#include <optional>

#include "app/SmartPlaylistDialog.h"
#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>

#include <atomic>
#include <memory>

class QAction;
class QComboBox;
class QImage;
class QLabel;
class QMenu;
class QPushButton;
class QLineEdit;
class QMenu;
class QProgressDialog;
class QStackedWidget;
class QToolBar;
class QTableView;
class QTabBar;
class QTemporaryDir;
class QThread;

class UiTest;

namespace mampod {

class DeviceSummaryPage;
class DeviceSession;
class CoverCache;
class LibrarySession;
struct RebuildPlan;
struct SyncSettings;
struct SyncPlan;
struct SyncJob;
struct SyncLink;
class DeviceWatcher;
class NowPlayingBar;
class PlaylistSidebar;
class PreferencesDialog;
class UpdateChecker;
class TrackFilterProxy;
class TrackTableModel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Opens an iPod mount point or a folder containing a copied iPod_Control.
    void openPath(const QString& path);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void updateToolbarStyle();

Q_SIGNALS:
    void libraryStateChanged();

private:
    QToolBar* m_toolbar = nullptr;
    QAction* m_searchIcon = nullptr;
    friend class ::UiTest;
    void updateTablePalette();
    // Setup
    void buildActions();
    void buildMenus();
    void buildUi();
    void connectSession();

    // Device lifecycle
    void onIpodConnected(const QString& mountPoint);
    void onIpodDisconnected(const QString& mountPoint);
    void openFolder();
    void loadDevice(const QString& mountPoint, bool selectSource = true);
    void connectLibrary();
    void showSnapshot(const SnapshotPtr& snapshot, bool selectSource = false);
    void rebuildSidebar();
    void buildViewMenu();
    QWidget* createBrowsePage(BrowseView view, bool library);
    void showBrowseView(BrowseView view, bool playlist);
    bool selectSourceBrowseView(bool library, BrowseView view);
    bool songsViewActive() const;
    void refreshSummaryOptions();
    void clearDevice(const QString& message);
    void showEmptyState(const QString& message);

    // Selection helpers
    const Playlist* currentPlaylist() const;
    QVector<Track> selectedTracks() const;
    QVector<Track> tracksForIds(const QList<quint64>& trackIds) const;
    void playBrowseTracks(const QList<quint64>& trackIds, int start, bool shuffle);
    void filterBrowsePage(const QString& text);
    QVector<Track> visibleTracks() const;
    QList<quint64> ids(const QVector<Track>& tracks) const;

    // Actions
    void selectPlaylist(int row);
    void goToCurrentSong();
    void revealTrackInBrowseView(bool library, const QString& mountPoint, quint64 id, BrowseView view);
    void playSidebarPlaylist(int row, bool shuffle);
    void updatePlaylistHeader(const Playlist& playlist);
    void updateStatus();
    void updateActions();
    void showArtworkFor(quint64 trackId);
    void updateArtwork(bool library, quint64 trackId, const QImage& image);
    bool selectionArtworkVisible() const;
    void playSelected();
    void addSongs(const QStringList& paths, const SnapshotPtr& target, quint64 playlistId);
    void addLibrarySongsToIpod(const QList<quint64>& trackIds, quint64 playlistId);
    void populateIpodPlaylists(QMenu* menu);
    void chooseLibraryFolder();
    // quiet: no progress window or problem report, only the status bar
    // (the automatic scan at startup).
    void startLibraryJob(const QString& message, bool cancellable = true, bool quiet = false);
    void finishLibraryJob();
    void chooseFilesToAdd();
    void chooseFolderToAdd();
    void deleteSelected();
    void editSelected();
    // Asks for a playlist name that no other playlist in the target has yet.
    // Returns an empty string if cancelled.
    QString askPlaylistName(const SnapshotPtr& target, const QString& title, const QString& initial,
                            quint64 renaming = 0);
    void newPlaylist(bool fromSelection);
    void renamePlaylist();
    void newSmartPlaylist();
    void editSmartPlaylist();
    QList<SmartPlaylistDialog::PlaylistChoice> smartRuleChoices(const IpodSnapshot& target,
                                                                quint64 editing = 0) const;
    void deletePlaylist();
    void addSelectionToPlaylist(quint64 playlistId);
    void removeSelectionFromPlaylist();
    void removeExtraCopies();
    void findArtwork(bool selectedAlbums);
    void showArtworkDialog(SnapshotPtr source, const QSet<quint64>& selected);
    void showAlbumInfoDialog(bool selectedAlbums);
    bool canApplyAlbumLookup(const SnapshotPtr& source) const;
    void applyAlbumLookup(const SnapshotPtr& source, const ChangeSet& changes, const QString& description,
                          const std::shared_ptr<QTemporaryDir>& artworkFiles = {});
    void identifySelectedSongs();
    void exportSongs(bool selectionOnly);
    void exportPlaylist();
    void exportPlays(const SnapshotPtr& snapshot);
    void renameDevice();
    void showBackups();
    void rebuildDatabase();
    void confirmRebuild(const mampod::RebuildPlan& plan);
    void ejectDevice();
    void requestSyncSettings();
    void editSyncSettings(const SnapshotPtr& ipod, const SyncSettings& settings);
    void planSync();
    void planSyncOnConnect();
    void requestSyncPlan(bool onConnect);
    void previewSync(const SyncSettings& settings, const SyncPlan& plan, const SyncJob& job,
                     const QList<SyncLink>& adoptedLinks);
    void showPreferences();
    void showAbout();
    void checkForUpdates(bool manual);
    void dismissUpdateNotice();
    void showTrackMenu(const QPoint& pos);
    void showTrackMenuAt(const QPoint& globalPos);
    void showPlayingTrackMenu(const QPoint& globalPos);
    void addTrackNavigationActions(QMenu& menu, const QVector<Track>& tracks, bool library,
                                   const QString& mountPoint);
    void showPlaylistMenu(const QPoint& pos);

    // Writing
    bool confirmFirstWrite();
    void apply(const ChangeSet& changes, const QString& description);
    bool applyTo(const SnapshotPtr& target, const ChangeSet& changes, const QString& description,
                 const std::shared_ptr<QTemporaryDir>& artworkFiles = {});
    void beginBusy(const QString& message, bool cancellable);
    void endBusy();

    QThread* m_thread;
    DeviceSession* m_session;
    CoverCache* m_coverCache;
    QThread* m_libraryThread;
    LibrarySession* m_library;
    DeviceWatcher* m_watcher;
    TrackTableModel* m_model;
    TrackFilterProxy* m_proxy;

    QComboBox* m_deviceCombo = nullptr;
    QLineEdit* m_search = nullptr;
    QStackedWidget* m_stack = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QLabel* m_macIpodWarning = nullptr;
    BrowseSettings m_browseSettings;
    BrowseView m_libraryView = BrowseView::Albums;
    BrowseView m_deviceView = BrowseView::DeviceSummary;
    DeviceSummaryPage* m_summaryPage = nullptr;
    QMenu* m_controlsMenu = nullptr;
    QWidget* m_playlistHeader = nullptr;
    QLabel* m_playlistTitle = nullptr;
    QLabel* m_playlistCount = nullptr;
    QPushButton* m_playlistPlay = nullptr;
    QPushButton* m_playlistShuffle = nullptr;
    QStackedWidget* m_browseStack = nullptr;
    QTabBar* m_browseTabs = nullptr;
    QWidget* m_browsePages[2][5] = {};
    SnapshotPtr m_browsePageSnapshots[2][5];
    SnapshotPtr m_groupedSnapshots[2];
    QList<AlbumGroup> m_groupedAlbums[2];
    QHash<quint64, int> m_browseTrackIndexes[2];
    QSet<quint64> m_onDeviceTrackIds;
    std::optional<QList<quint64>> m_browseActionIds;
    QList<quint64> m_libraryCoverEdits;
    QList<quint64> m_deviceCoverEdits;
    QString m_summarySettingsKey;
    bool m_deviceRootSelected = true;
    bool m_rebuildingSidebar = false;
    QLabel* m_artwork = nullptr;
    PlaylistSidebar* m_playlists = nullptr;
    QTableView* m_table = nullptr;
    NowPlayingBar* m_player = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_modeLabel = nullptr;
    QProgressDialog* m_progress = nullptr;
    QPointer<PreferencesDialog> m_preferencesDialog;
    UpdateChecker* m_updateChecker = nullptr;
    QAction* m_checkUpdatesAction = nullptr;
    QPointer<QWidget> m_updateNotice;

    // Actions
    QAction* m_openAction = nullptr;
    QAction* m_reloadAction = nullptr;
    QAction* m_renameDeviceAction = nullptr;
    QAction* m_syncAction = nullptr;
    QAction* m_syncSettingsAction = nullptr;
    QAction* m_addFilesAction = nullptr;
    QAction* m_addFolderAction = nullptr;
    QAction* m_addLibraryFolderAction = nullptr;
    QAction* m_rescanLibraryAction = nullptr;
    QAction* m_organizeLibraryAction = nullptr;
    QAction* m_importITunesAction = nullptr;
    QAction* m_importPlaylistAction = nullptr;
    QAction* m_addToIpodAction = nullptr;
    QAction* m_exportSelectedAction = nullptr;
    QAction* m_exportAllAction = nullptr;
    QAction* m_exportPlaylistAction = nullptr;
    QAction* m_exportPlaysAction = nullptr;
    QAction* m_playAction = nullptr;
    QAction* m_editAction = nullptr;
    QAction* m_deleteAction = nullptr;
    QAction* m_newPlaylistAction = nullptr;
    QAction* m_newPlaylistFromSelectionAction = nullptr;
    QAction* m_newSmartPlaylistAction = nullptr;
    QAction* m_editSmartPlaylistAction = nullptr;
    QAction* m_renamePlaylistAction = nullptr;
    QAction* m_deletePlaylistAction = nullptr;
    QAction* m_removeExtraCopiesAction = nullptr;
    QAction* m_analyzeVolumeAction = nullptr;
    QAction* m_findArtworkAction = nullptr;
    QAction* m_albumInfoAction = nullptr;
    QAction* m_identifySongsAction = nullptr;
    QAction* m_removeFromPlaylistAction = nullptr;
    QAction* m_backupAction = nullptr;
    QAction* m_backupsAction = nullptr;
    QAction* m_rebuildAction = nullptr;
    QAction* m_ejectAction = nullptr;
    QAction* m_preferencesAction = nullptr;

    QString m_loadingMountPoint;
    QString m_unreadableMountPoint;   // last iPod whose database could not be read
    SnapshotPtr m_snapshot;
    SnapshotPtr m_displayedSnapshot;
    int m_displayedPlaylist = -1;
    SnapshotPtr m_deviceSnapshot;
    SnapshotPtr m_librarySnapshot;
    SnapshotPtr m_syncPlanningDevice;
    SnapshotPtr m_syncOnConnectDevice;
    bool m_syncPlanningOnConnect = false;
    SnapshotPtr m_syncSettingsDevice;
    bool m_syncRunning = false;
    QStringList m_libraryFolders;
    quint64 m_revealAfterDeviceLoad = 0;
    BrowseView m_revealBrowseView = BrowseView::Songs;
    bool m_selectDeviceOnOpen = false;
    bool m_libraryBusy = false;
    QString m_quietLibraryMessage;
    QProgressDialog* m_libraryProgress = nullptr;
    quint64 m_artworkTrackId = 0;
    bool m_busy = false;
    QElapsedTimer m_saveTimer;
    std::shared_ptr<std::atomic<bool>> m_exportCancel;
    std::optional<QSet<quint64>> m_pendingArtworkSelection;
};

}  // namespace mampod
