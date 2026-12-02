#pragma once

#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QElapsedTimer>
#include <QMainWindow>

#include <atomic>
#include <memory>

class QAction;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressDialog;
class QStackedWidget;
class QTableView;
class QThread;

namespace mampod {

class DeviceInfoPanel;
class DeviceSession;
struct RebuildPlan;
class DeviceWatcher;
class NowPlayingBar;
class PlaylistSidebar;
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

private:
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
    void loadDevice(const QString& mountPoint);
    void showSnapshot(const SnapshotPtr& snapshot);
    void showEmptyState(const QString& message);

    // Selection helpers
    const Playlist* currentPlaylist() const;
    QVector<Track> selectedTracks() const;
    QVector<Track> visibleTracks() const;
    QList<quint64> ids(const QVector<Track>& tracks) const;

    // Actions
    void selectPlaylist(int row);
    void updateStatus();
    void updateActions();
    void showArtworkFor(quint64 trackId);
    void playSelected();
    void addSongs(const QStringList& files);
    void chooseFilesToAdd();
    void chooseFolderToAdd();
    void deleteSelected();
    void editSelected();
    void newPlaylist(bool fromSelection);
    void renamePlaylist();
    void deletePlaylist();
    void addSelectionToPlaylist(quint64 playlistId);
    void removeSelectionFromPlaylist();
    void exportSongs(bool selectionOnly);
    void exportPlaylist();
    void exportPlays();
    void renameDevice();
    void showBackups();
    void rebuildDatabase();
    void confirmRebuild(const mampod::RebuildPlan& plan);
    void ejectDevice();
    void showPreferences();
    void showAbout();
    void showTrackMenu(const QPoint& pos);
    void showPlaylistMenu(const QPoint& pos);

    // Writing
    bool confirmFirstWrite();
    void apply(const ChangeSet& changes, const QString& description);
    void beginBusy(const QString& message, bool cancellable);
    void endBusy();

    QThread* m_thread;
    DeviceSession* m_session;
    DeviceWatcher* m_watcher;
    TrackTableModel* m_model;
    TrackFilterProxy* m_proxy;

    QComboBox* m_deviceCombo = nullptr;
    QLineEdit* m_search = nullptr;
    QStackedWidget* m_stack = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QLabel* m_macIpodWarning = nullptr;
    DeviceInfoPanel* m_infoPanel = nullptr;
    QLabel* m_artwork = nullptr;
    PlaylistSidebar* m_playlists = nullptr;
    QTableView* m_table = nullptr;
    NowPlayingBar* m_player = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_modeLabel = nullptr;
    QProgressDialog* m_progress = nullptr;

    // Actions
    QAction* m_openAction = nullptr;
    QAction* m_reloadAction = nullptr;
    QAction* m_renameDeviceAction = nullptr;
    QAction* m_addFilesAction = nullptr;
    QAction* m_addFolderAction = nullptr;
    QAction* m_exportSelectedAction = nullptr;
    QAction* m_exportAllAction = nullptr;
    QAction* m_exportPlaylistAction = nullptr;
    QAction* m_exportPlaysAction = nullptr;
    QAction* m_playAction = nullptr;
    QAction* m_editAction = nullptr;
    QAction* m_deleteAction = nullptr;
    QAction* m_newPlaylistAction = nullptr;
    QAction* m_newPlaylistFromSelectionAction = nullptr;
    QAction* m_renamePlaylistAction = nullptr;
    QAction* m_deletePlaylistAction = nullptr;
    QAction* m_removeFromPlaylistAction = nullptr;
    QAction* m_backupAction = nullptr;
    QAction* m_backupsAction = nullptr;
    QAction* m_rebuildAction = nullptr;
    QAction* m_ejectAction = nullptr;
    QAction* m_preferencesAction = nullptr;

    QString m_loadingMountPoint;
    QString m_unreadableMountPoint;   // last iPod whose database could not be read
    SnapshotPtr m_snapshot;
    quint64 m_restorePlaylistId = 0;
    int m_restorePlaylistKind = -1;
    quint64 m_artworkTrackId = 0;
    bool m_busy = false;
    QElapsedTimer m_saveTimer;
    std::shared_ptr<std::atomic<bool>> m_exportCancel;
};

}  // namespace mampod
