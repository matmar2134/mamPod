#include "app/PlaylistSidebar.h"

#include "library/TrackTableModel.h"

#include <QAction>
#include <QDragEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QMimeData>
#include <QUrl>

namespace mampod {
namespace {

QRect ejectRect(const QRect& row, Qt::LayoutDirection direction) {
    const int width = 28;
    return QStyle::visualRect(direction, row, QRect(row.right() - width + 1, row.top(), width, row.height()));
}

class SidebarDelegate : public QStyledItemDelegate {
public:
    SidebarDelegate(QAction* eject, QObject* parent) : QStyledItemDelegate(parent), m_eject(eject) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (index.data(PlaylistSidebar::SectionRole).toBool()) {
            QStyleOptionViewItem heading(option);
            initStyleOption(&heading, index);
            heading.palette.setColor(QPalette::Text, heading.palette.color(QPalette::PlaceholderText));
            option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &heading, painter, option.widget);
            return;
        }
        if (!index.data(PlaylistSidebar::DeviceRowRole).toBool()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        const QRect button = ejectRect(option.rect, option.direction);
        QStyleOptionViewItem label(option);
        initStyleOption(&label, index);
        const int width = option.rect.width() - button.width() - label.decorationSize.width() - 12;
        label.text = label.fontMetrics.elidedText(label.text, Qt::ElideRight, width);
        option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &label, painter, option.widget);
        const auto role = option.state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text;
        const auto group = m_eject->isEnabled() ? QPalette::Active : QPalette::Disabled;
        const QPoint center = button.center();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(option.palette.color(group, role));
        painter->drawPolygon(QPolygon({center + QPoint(-5, 1), center + QPoint(0, -5), center + QPoint(5, 1)}));
        painter->drawRect(QRect(center + QPoint(-5, 3), QSize(10, 2)));
        painter->restore();
    }

private:
    QAction* m_eject;
};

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

QListWidgetItem* PlaylistSidebar::addSection(const QString& title) {
    auto* item = new QListWidgetItem(title.toUpper(), this);
    item->setFlags(Qt::ItemIsEnabled);
    item->setData(SectionRole, true);
    QFont font = item->font().resolve(this->font());
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 0.85);
    item->setFont(font);
    return item;
}

void PlaylistSidebar::setEjectAction(QAction* action) {
    m_ejectAction = action;
    setItemDelegate(new SidebarDelegate(action, this));
    connect(action, &QAction::changed, viewport(), qOverload<>(&QWidget::update));
}

void PlaylistSidebar::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    const auto* item = itemAt(pos);
    if (m_ejectAction && m_ejectAction->isEnabled() && event->button() == Qt::LeftButton &&
        item && item->data(DeviceRowRole).toBool() && ejectRect(visualItemRect(item), layoutDirection()).contains(pos)) {
        m_ejectAction->trigger();
        return;
    }
    QListWidget::mousePressEvent(event);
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
