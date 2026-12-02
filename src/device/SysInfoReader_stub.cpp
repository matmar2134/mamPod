// macOS / Linux: not implemented yet. On Linux, libgpod's udev callout
// normally writes iPod_Control/Device/SysInfoExtended, which libgpod reads.

#include "device/SysInfoReader.h"

namespace mampod {

QByteArray SysInfoReader::readFromDevice(const QString&, QString* error, bool* accessDenied) {
    if (error) *error = QStringLiteral("reading device information is not implemented on this platform yet");
    if (accessDenied) *accessDenied = false;
    return {};
}

QString SysInfoReader::storageSerial(const QString&) {
    return {};
}

}  // namespace mampod
