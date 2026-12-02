#pragma once

#include <QByteArray>
#include <QString>

namespace mampod {

// Remembers each iPod's device information (its SysInfoExtended XML) on this
// computer, by serial number, in %LOCALAPPDATA%\mamPod\devices (or
// MAMPOD_DATA_DIR/devices). Windows only lets mamPod read that information
// from the device for someone signed in at the computer; with it remembered,
// the iPod is still recognized over Remote Desktop.
class DeviceInfoCache {
public:
    static QString directory();
    // Saves the XML for this serial number (replacing an older copy).
    static void save(const QString& serial, const QByteArray& xml);
    // The remembered XML, or empty. Only returned if it describes the same
    // serial number.
    static QByteArray load(const QString& serial);
};

}  // namespace mampod
