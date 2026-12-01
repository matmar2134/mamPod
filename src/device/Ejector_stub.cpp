#include "device/Ejector.h"

namespace mampod {

bool Ejector::isSupported() {
    return false;
}

bool Ejector::eject(const QString&, QString* error) {
    if (error) *error = QStringLiteral("Ejecting is not implemented on this platform yet.");
    return false;
}

}  // namespace mampod
