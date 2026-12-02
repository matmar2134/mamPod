#include "library/Track.h"

#include <QDir>

namespace mampod {

QString Track::filePath(const QString& mountPoint) const {
    if (!localPath.isEmpty()) return localPath;
    if (ipodPath.isEmpty()) return {};
    QString relative = ipodPath;
    relative.replace(u':', u'/');
    while (relative.startsWith(u'/')) relative.remove(0, 1);
    return QDir(mountPoint).filePath(relative);
}

int IpodSnapshot::indexOf(quint64 trackId) const {
    for (int i = 0; i < tracks.size(); ++i) {
        if (tracks[i].id == trackId) return i;
    }
    return -1;
}

}  // namespace mampod
