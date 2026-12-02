// Placeholder so the interface builds; the real implementation follows.
#include "library/LibrarySession.h"

#include "library/LibraryDatabase.h"

#include <QDir>
#include <QStandardPaths>

namespace mampod {

LibrarySession::LibrarySession(QObject* parent) : QObject(parent) {}
LibrarySession::~LibrarySession() = default;

QString LibrarySession::defaultPath() {
    QString dir = qEnvironmentVariable("MAMPOD_DATA_DIR");
    if (dir.isEmpty()) dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/mamPod");
    return QDir(dir).filePath(QStringLiteral("library.sqlite"));
}

void LibrarySession::open(const QString&) { Q_EMIT openFailed(QStringLiteral("Not implemented yet")); }
void LibrarySession::close() {}
void LibrarySession::addFolder(const QString&) {}
void LibrarySession::removeFolder(const QString&) {}
void LibrarySession::rescan() {}
void LibrarySession::requestArtwork(quint64, int) {}
void LibrarySession::applyChanges(const ChangeSet&, const QString&) {}
void LibrarySession::publish() {}

}  // namespace mampod
