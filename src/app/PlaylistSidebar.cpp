#include "app/PlaylistSidebar.h"

#include "library/TrackTableModel.h"

#include <QDragEnterEvent>
#include <QMimeData>

namespace mampod {

PlaylistSidebar::PlaylistSidebar(QWidget* parent) : QListWidget(parent) {
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DropOnly);
}

void PlaylistSidebar::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasFormat(QString::fromLatin1(TrackTableModel::kTrackIdsMime))) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void PlaylistSidebar::dragMoveEvent(QDragMoveEvent* event) {
    const QListWidgetItem* target = itemAt(event->position().toPoint());
    if (target && target->data(EditableRole).toBool() &&
        event->mimeData()->hasFormat(QString::fromLatin1(TrackTableModel::kTrackIdsMime))) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void PlaylistSidebar::dropEvent(QDropEvent* event) {
    const QListWidgetItem* target = itemAt(event->position().toPoint());
    const QList<quint64> ids = TrackTableModel::decodeTrackIds(event->mimeData());
    if (!target || !target->data(EditableRole).toBool() || ids.isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    Q_EMIT tracksDropped(target->data(PlaylistIdRole).toULongLong(), ids);
}

}  // namespace mampod
