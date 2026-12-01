#pragma once

#include <QString>

namespace mampod {

// "1 song" / "2,345 songs". (Qt's %n plurals need translation files to drop
// the "(s)", so English text is built directly.)
inline QString plural(qsizetype n, const char* one, const char* many) {
    return QStringLiteral("%L1 %2").arg(n).arg(QLatin1String(n == 1 ? one : many));
}

}  // namespace mampod
