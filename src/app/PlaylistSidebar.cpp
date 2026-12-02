#include "app/PlaylistSidebar.h"

#include "library/TrackTableModel.h"

#include <QDragEnterEvent>
#include <QMimeData>
#include <QUrl>

namespace mampod {
namespace {

bool hasTracks(const QMimeData* mime) {
    return mime->hasFormat(QString::fromLatin1(TrackTableModel::kTrackIdsMime));
}

bool acceptsDrop(const QListWidgetItem* target, const QMimeData* mime) {
    if (!target || !target->data(PlaylistSidebar::WritableRole).toBool()) return false;
    const bool playlist = target->data(PlaylistSidebar::EditableRole).toBool();
    const bool master = target->data(PlaylistSidebar::MasterRole).toBool();
    if (mime->hasUrls()) return playlist || master;
    if (!hasTracks(mime)) return false;
    const QString source = TrackTableModel::dragMountPoint(mime);
    const QString destination = target->data(PlaylistSidebar::MountPointRole).toString();
    if (source == destination) return playlist;
    return source.isEmpty() && (playlist || master);
}

}  // namespace

PlaylistSidebar::PlaylistSidebar(QWidget* parent) : QListWidget(parent) {
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DropOnly);
}

void PlaylistSidebar::dragEnterEvent(QDragEnterEvent* event) {
    if (hasTracks(event->mimeData()) || event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void PlaylistSidebar::dragMoveEvent(QDragMoveEvent* event) {
    if (acceptsDrop(itemAt(event->position().toPoint()), event->mimeData())) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void PlaylistSidebar::dropEvent(QDropEvent* event) {
    const QListWidgetItem* target = itemAt(event->position().toPoint());
    const QMimeData* mime = event->mimeData();
    if (!acceptsDrop(target, mime)) return;
    const bool toLibrary = target->data(LibraryRole).toBool();
    const quint64 playlistId = target->data(MasterRole).toBool() ? 0 : target->data(PlaylistIdRole).toULongLong();
    if (mime->hasUrls()) {
        QStringList paths;
        for (const QUrl& url : mime->urls()) {
            if (url.isLocalFile()) paths << url.toLocalFile();
        }
        if (paths.isEmpty()) return;
        Q_EMIT filesDropped(toLibrary, playlistId, paths);
    } else {
        const auto ids = TrackTableModel::decodeTrackIds(mime);
        if (ids.isEmpty()) return;
        Q_EMIT tracksDropped(TrackTableModel::dragMountPoint(mime).isEmpty(), toLibrary, playlistId, ids);
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

}  // namespace mampod
