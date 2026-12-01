#pragma once

#include "device/IpodDatabase.h"
#include "library/Track.h"

#include <QFutureWatcher>
#include <QMainWindow>

#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QTableView;

namespace mampod {

class DeviceInfoPanel;
class DeviceWatcher;
class TrackFilterProxy;
class TrackTableModel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Opens an iPod mount point or a folder containing a copied iPod_Control.
    void openPath(const QString& path);

private:
    void buildUi();
    void onIpodConnected(const QString& mountPoint);
    void onIpodDisconnected(const QString& mountPoint);
    void openFolder();
    void loadDevice(const QString& mountPoint);
    void onLoadFinished();
    void showSnapshot(std::shared_ptr<const IpodSnapshot> snapshot);
    void showEmptyState(const QString& message);
    void selectPlaylist(int row);
    void updateStatus();
    void showAbout();

    DeviceWatcher* m_watcher;
    TrackTableModel* m_model;
    TrackFilterProxy* m_proxy;

    QComboBox* m_deviceCombo = nullptr;
    QLineEdit* m_search = nullptr;
    QStackedWidget* m_stack = nullptr;
    QLabel* m_emptyLabel = nullptr;
    DeviceInfoPanel* m_infoPanel = nullptr;
    QListWidget* m_playlists = nullptr;
    QTableView* m_table = nullptr;
    QLabel* m_statusLabel = nullptr;

    QFutureWatcher<LoadResult>* m_loader;
    QString m_loadingMountPoint;
    std::shared_ptr<const IpodSnapshot> m_snapshot;
};

}  // namespace mampod
