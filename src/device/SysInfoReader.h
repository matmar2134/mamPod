#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace mampod {

// Reads an iPod's "SysInfoExtended" device description (an XML plist with the
// model, serial number, firmware version, FireWire GUID and artwork formats)
// directly from the device.
//
// iTunes and Linux udev helpers normally save this as
// iPod_Control/Device/SysInfoExtended, but many iPods never got that file.
// The same XML can be read from the device itself with standard SCSI INQUIRY
// commands (vital product data pages 0xC0-0xFF), which are read-only.
class SysInfoReader {
public:
    // Returns the raw XML, or an empty array if the device could not be
    // queried (not a drive, unsupported platform, or not an iPod).
    static QByteArray readFromDevice(const QString& mountPoint, QString* error = nullptr);

    // Flattens the top-level <dict> of the plist into key -> string value
    // (nested dicts and arrays are skipped).
    static QHash<QString, QString> topLevelValues(const QByteArray& xml);
};

}  // namespace mampod
