#include "app/LineIcons.h"
#include "app/PlaylistSidebar.h"

#include "library/TrackTableModel.h"

#include <QAction>
#include <QDragEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <cmath>
#include <QStyle>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QMimeData>
#include <QUrl>

namespace mampod {
namespace {

QRect ejectRect(const QRect& row, Qt::LayoutDirection direction) {
    const int width = 28;
    return QStyle::visualRect(direction, row, QRect(row.right() - width + 1, row.top(), width, row.height()));
}

QRect disclosureRect(const QRect& row, Qt::LayoutDirection direction, bool device) {
    const int offset = device ? 28 : 0;
    return QStyle::visualRect(direction, row, QRect(row.right() - offset - 23, row.top(), 24, row.height()));
}

void drawDisclosure(QPainter* painter, const QStyleOptionViewItem& option, bool device, bool expanded) {
    const auto center = disclosureRect(option.rect, option.direction, device).center();
    const auto role = option.state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText
                    : device ? QPalette::Text : QPalette::PlaceholderText;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(option.palette.color(role), 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const int side = option.direction == Qt::RightToLeft ? -1 : 1;
    painter->drawPolyline(expanded
        ? QPolygon{center + QPoint(-3, -2), center + QPoint(0, 1), center + QPoint(3, -2)}
        : QPolygon{center + QPoint(-side, -3), center + QPoint(2 * side, 0), center + QPoint(-side, 3)});
    painter->restore();
}

constexpr int kDeviceIndent = 18;

QIcon sidebarIcon(PlaylistSidebar::Icon icon, const QColor& color, qreal scale,
                  int indent, Qt::LayoutDirection direction) {
    QPixmap pixmap(qRound((16 + indent) * scale), qRound(16 * scale));
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    if (direction == Qt::LeftToRight) p.translate(indent, 0);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    using Icon = PlaylistSidebar::Icon;
    const auto note = [&p](int x, int y) {
        p.drawEllipse(QRectF(x, y + 7, 4, 3));
        p.drawPolyline(QPolygon{{x + 4, y + 8}, {x + 4, y}, {x + 7, y + 2}});
    };
    switch (icon) {
    case Icon::Clock:
        p.drawEllipse(QRectF(2, 2, 12, 12));
        p.drawPolyline(QPolygon{{8, 4}, {8, 8}, {11, 9}});
        break;
    case Icon::Person:
        p.drawEllipse(QRectF(5.5, 1.5, 5, 5));
        p.drawArc(QRectF(2, 8, 12, 12), 0, 180 * 16);
        break;
    case Icon::Albums:
        for (int x : {2, 9})
            for (int y : {2, 9})
                p.drawRoundedRect(QRectF(x, y, 5, 5), 0.8, 0.8);
        break;
    case Icon::Note:
        note(4, 3);
        break;
    case Icon::Tag:
        p.drawPolygon(QPolygon{{2, 2}, {8, 2}, {14, 8}, {8, 14}, {2, 8}});
        p.drawEllipse(QRectF(4, 4, 1.5, 1.5));
        break;
    case Icon::Device:
        p.drawRoundedRect(QRectF(4, 1, 8, 14), 1.5, 1.5);
        p.drawRect(QRectF(6, 3, 4, 3));
        p.drawEllipse(QRectF(6, 9, 4, 4));
        break;
    case Icon::Playlist:
        for (int y : {4, 7, 10}) p.drawLine(2, y, 6, y);
        note(7, 4);
        break;
    case Icon::Smart: {
        QPolygonF gear;
        for (int i = 0; i < 32; ++i) {
            const qreal angle = i * 6.283185307 / 32;
            const qreal radius = (i % 4 == 0 || i % 4 == 3) ? 5 : 6.5;
            gear << QPointF(8 + radius * std::cos(angle), 8 + radius * std::sin(angle));
        }
        p.drawPolygon(gear);
        p.drawEllipse(QRectF(6, 6, 4, 4));
        break;
    }
    case Icon::Duplicates:
        p.drawRoundedRect(QRectF(2, 5, 8, 9), 1, 1);
        p.drawPolyline(QPolygon{{5, 3}, {5, 2}, {12, 2}, {14, 4}, {14, 11}, {12, 11}});
        break;
    }
    p.end();
    return QIcon(pixmap);
}

class SidebarDelegate : public QStyledItemDelegate {
public:
    SidebarDelegate(QAction* eject, QObject* parent) : QStyledItemDelegate(parent), m_eject(eject) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        // Roomier rows: section headings get space above them, items a comfortable click target.
        const bool section = index.data(PlaylistSidebar::SectionRole).toBool();
        size.setHeight(qMax(size.height(), section ? 28 : 26));
        if (index.data(PlaylistSidebar::DeviceChildRole).toBool()) size.rwidth() += kDeviceIndent;
        return size;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (index.data(PlaylistSidebar::SectionRole).toBool()) {
            QStyleOptionViewItem heading(option);
            initStyleOption(&heading, index);
            heading.palette.setColor(QPalette::Text, heading.palette.color(QPalette::PlaceholderText));
            option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &heading, painter, option.widget);
            drawDisclosure(painter, option, false, index.data(PlaylistSidebar::ExpandedRole).toBool());
            return;
        }
        const auto role = option.state.testFlag(QStyle::State_Selected) ? QPalette::HighlightedText : QPalette::Text;
        QStyleOptionViewItem label(option);
        initStyleOption(&label, index);
        const auto icon = index.data(PlaylistSidebar::IconRole);
        if (icon.isValid()) {
            label.features |= QStyleOptionViewItem::HasDecoration;
            // Pad the decoration so the style still paints the full row background.
            const int indent = index.data(PlaylistSidebar::DeviceChildRole).toBool() ? kDeviceIndent : 0;
            label.decorationSize = QSize(16 + indent, 16);
            label.icon = sidebarIcon(static_cast<PlaylistSidebar::Icon>(icon.toInt()),
                                     option.palette.color(role), painter->device()->devicePixelRatioF(),
                                     indent, option.direction);
        }
        const bool device = index.data(PlaylistSidebar::DeviceRowRole).toBool();
        const QRect button = ejectRect(option.rect, option.direction);
        const bool play = index.data(PlaylistSidebar::PlayableRole).toBool() &&
                          (option.state & QStyle::State_MouseOver);
        if (device || play) {
            const int width = option.rect.width() - button.width() - 24 - label.decorationSize.width() - 12;
            label.text = label.fontMetrics.elidedText(label.text, Qt::ElideRight, width);
        }
        option.widget->style()->drawControl(QStyle::CE_ItemViewItem, &label, painter, option.widget);
        if (play) {
            const auto icon = lineIconPixmap(LineIcon::Play, option.palette.color(role), 14,
                                             painter->device()->devicePixelRatioF());
            painter->drawPixmap(button.center() - QPoint(7, 7), icon);
        }
        if (!device) return;
        drawDisclosure(painter, option, true, index.data(PlaylistSidebar::ExpandedRole).toBool());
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
    setMouseTracking(true);
    setIconSize(QSize(16, 16));
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DropOnly);
}

QListWidgetItem* PlaylistSidebar::addSection(const QString& title, const QString& key) {
    auto* item = new QListWidgetItem(title.toUpper(), this);
    item->setFlags(Qt::ItemIsEnabled);
    item->setData(SectionRole, true);
    item->setData(ExpansionKeyRole, key);
    item->setData(ExpandedRole, QSettings().value(key, true));
    QFont font = item->font().resolve(this->font());
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 0.85);
    item->setFont(font);
    return item;
}

void PlaylistSidebar::setDeviceRoot(QListWidgetItem* item) {
    const auto key = QStringLiteral("browse/deviceExpanded");
    item->setData(ExpansionKeyRole, key);
    item->setData(ExpandedRole, QSettings().value(key, true));
}

void PlaylistSidebar::applyExpansion() {
    bool sectionExpanded = true;
    bool deviceExpanded = true;
    for (int row = 0; row < count(); ++row) {
        auto* entry = item(row);
        if (entry->data(SectionRole).toBool()) {
            sectionExpanded = entry->data(ExpandedRole).toBool();
            deviceExpanded = true;
        } else if (entry->data(DeviceRowRole).toBool()) {
            entry->setHidden(!sectionExpanded);
            deviceExpanded = entry->data(ExpandedRole).toBool();
        } else {
            entry->setHidden(!sectionExpanded || !deviceExpanded);
        }
    }
}

void PlaylistSidebar::setEjectAction(QAction* action) {
    m_ejectAction = action;
    setItemDelegate(new SidebarDelegate(action, this));
    connect(action, &QAction::changed, viewport(), qOverload<>(&QWidget::update));
}

void PlaylistSidebar::mousePressEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    auto* item = itemAt(pos);
    if (item && event->button() == Qt::LeftButton) {
        const auto key = item->data(ExpansionKeyRole);
        const bool device = item->data(DeviceRowRole).toBool();
        if (key.isValid() && (!device || disclosureRect(visualItemRect(item), layoutDirection(), true).contains(pos))) {
            const bool expanded = !item->data(ExpandedRole).toBool();
            item->setData(ExpandedRole, expanded);
            QSettings().setValue(key.toString(), expanded);
            applyExpansion();
            event->accept();
            return;
        }
    }
    if (m_ejectAction && m_ejectAction->isEnabled() && event->button() == Qt::LeftButton &&
        item && item->data(DeviceRowRole).toBool() && ejectRect(visualItemRect(item), layoutDirection()).contains(pos)) {
        m_ejectAction->trigger();
        return;
    }
    if (event->button() == Qt::LeftButton && item && item->data(PlayableRole).toBool() &&
        ejectRect(visualItemRect(item), layoutDirection()).contains(pos)) {
        Q_EMIT playRequested(row(item));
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
