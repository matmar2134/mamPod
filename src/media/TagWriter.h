#pragma once

#include "device/ChangeSet.h"

#include <QHash>
#include <QString>
#include <QVariant>

namespace mampod {

// Writes edited tags into an audio file with TagLib. Rating is not written
// (it stays in the library). artworkFile replaces the embedded front cover;
// removeArtwork removes every embedded picture.
class TagWriter {
public:
    static bool write(const QString& path, const QHash<TrackField, QVariant>& fields, const QString& artworkFile,
                      bool removeArtwork, QString* error = nullptr);
};

}  // namespace mampod
