#pragma once

#include "library/Track.h"

#include <QSet>
#include <QStringList>

namespace mampod {

struct LibraryMove {
    quint64 id = 0;
    QString root;
    QString source;
    QString target;
};

namespace LibraryOrganizer {

// The desired relative path, before checking for collisions.
QString relativePath(const Track& track);

// Reserve both database paths and targets picked earlier in the same preview.
LibraryMove planMove(const Track& track, const QStringList& folders, QSet<QString>& occupied);
bool isSafePath(const QString& root, const QString& path);
bool renameFile(const QString& source, const QString& target, QString& error);
void removeEmptyParents(const QString& root, const QString& path);

}  // namespace LibraryOrganizer
}  // namespace mampod

Q_DECLARE_METATYPE(QList<mampod::LibraryMove>)
