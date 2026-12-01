#pragma once

#include <QString>

namespace mampod {

// Safely ejects the drive an iPod is mounted on, so it can be unplugged.
class Ejector {
public:
    static bool isSupported();
    static bool eject(const QString& mountPoint, QString* error);
};

}  // namespace mampod
