#pragma once

#include "library/Track.h"

#include <QString>

#include <optional>

namespace mampod {

struct LoadResult {
    std::optional<IpodSnapshot> snapshot;
    QString error;
};

// Read-only access to an iPod's iTunesDB through libgpod.
//
// This class never writes to the device: it parses the database, copies what
// it needs into Qt types, and frees the libgpod structures before returning.
// It is safe to call from a worker thread.
class IpodDatabase {
public:
    // True if `mountPoint` looks like an iPod (has iPod_Control/iTunes/iTunesDB).
    static bool looksLikeIpod(const QString& mountPoint);

    static LoadResult load(const QString& mountPoint);
};

}  // namespace mampod
