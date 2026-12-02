#include "media/TagWriter.h"

namespace mampod {

bool TagWriter::write(const QString&, const QHash<TrackField, QVariant>&, const QString&, bool, QString* error) {
    if (error) *error = QStringLiteral("Not implemented yet");
    return false;
}

}  // namespace mampod
