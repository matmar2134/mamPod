#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

namespace mampod {

// Watches mounted volumes and reports iPods appearing and disappearing.
//
// Polling QStorageInfo is portable and cheap (a couple of seconds' latency is
// fine for a device that takes longer than that to mount). Platform-specific
// notifications (WM_DEVICECHANGE, IOKit, udev) can replace this later.
class DeviceWatcher : public QObject {
    Q_OBJECT
public:
    explicit DeviceWatcher(QObject* parent = nullptr);

    void start();
    QSet<QString> connected() const { return m_connected; }

Q_SIGNALS:
    void ipodConnected(const QString& mountPoint);
    void ipodDisconnected(const QString& mountPoint);
    void macIpodDetected(bool detected);

private:
    void scan();

    QTimer m_timer;
    QSet<QString> m_connected;
    QFutureWatcher<bool> m_macScan;
    bool m_macIpodDetected = false;
};

}  // namespace mampod
