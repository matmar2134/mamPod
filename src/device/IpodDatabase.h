#pragma once

#include "library/Track.h"

#include <QHash>
#include <QString>

struct _Itdb_iTunesDB;

namespace mampod {

// Helpers around libgpod's database. Not thread-safe: a database must only be
// used from the thread that opened it (see DeviceSession).
class IpodDatabase {
public:
    // True if `mountPoint` looks like an iPod (has iPod_Control/iTunes/iTunesDB).
    static bool looksLikeIpod(const QString& mountPoint);

    // Parses the database and gives libgpod the device's SysInfoExtended data
    // (read straight from the device when no file exists). Never writes.
    // `extended` receives the flattened SysInfoExtended values.
    static _Itdb_iTunesDB* open(const QString& mountPoint, QHash<QString, QString>* extended, QString* error);
    static void close(_Itdb_iTunesDB* db);

    // Copies everything the UI needs out of `db`.
    static IpodSnapshot buildSnapshot(_Itdb_iTunesDB* db, const QString& mountPoint,
                                      const QHash<QString, QString>& extended);
};

}  // namespace mampod
