#include "device/DeviceWatcher.h"

#include "device/IpodDatabase.h"
#include "device/MacIpodDetector.h"

#include <QStorageInfo>
#include <QtConcurrentRun>

namespace mampod {

DeviceWatcher::DeviceWatcher(QObject* parent) : QObject(parent) {
    m_timer.setInterval(2000);
    connect(&m_timer, &QTimer::timeout, this, &DeviceWatcher::scan);
    connect(&m_macScan, &QFutureWatcher<bool>::finished, this, [this] {
        const bool detected = m_macScan.result();
        if (detected == m_macIpodDetected) return;
        m_macIpodDetected = detected;
        Q_EMIT macIpodDetected(detected);
    });
}

void DeviceWatcher::start() {
    scan();
    m_timer.start();
}

void DeviceWatcher::scan() {
    QSet<QString> found;
    const auto volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo& volume : volumes) {
        if (!volume.isValid() || !volume.isReady()) continue;
        const QString root = volume.rootPath();
        if (IpodDatabase::looksLikeIpod(root)) found.insert(root);
    }

    for (const QString& mp : std::as_const(m_connected)) {
        if (!found.contains(mp)) Q_EMIT ipodDisconnected(mp);
    }
    const QSet<QString> previous = m_connected;
    m_connected = found;
    for (const QString& mp : std::as_const(found)) {
        if (!previous.contains(mp)) Q_EMIT ipodConnected(mp);
    }
    if (!m_macScan.isRunning()) m_macScan.setFuture(QtConcurrent::run(hasMacFormattedIpod));
}

}  // namespace mampod
