#include "app/TrackTableView.h"

#include "library/TrackTableModel.h"

#include <QDrag>
#include <QFontMetrics>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QSet>

namespace mampod {

QString TrackTableView::dragLabel(int songCount, const QString& firstTitle) {
    if (songCount == 1 && !firstTitle.isEmpty()) return firstTitle;
    return songCount == 1 ? tr("1 song") : tr("%1 songs").arg(songCount);
}

QPixmap TrackTableView::dragPixmap(const QString& label) const {
    QFont font = this->font();
    font.setBold(true);
    const QFontMetrics metrics(font);
    const QString text = metrics.elidedText(label, Qt::ElideRight, 320);
    const int padX = 10, padY = 5;
    const QSize size(metrics.horizontalAdvance(text) + 2 * padX, metrics.height() + 2 * padY);

    const qreal dpr = devicePixelRatioF();
    QPixmap pixmap(size * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addRoundedRect(QRectF(0.5, 0.5, size.width() - 1, size.height() - 1), 6, 6);
    painter.fillPath(path, palette().color(QPalette::Highlight));
    painter.setPen(palette().color(QPalette::HighlightedText));
    painter.setFont(font);
    painter.drawText(QRect(QPoint(0, 0), size), Qt::AlignCenter, text);
    return pixmap;
}

void TrackTableView::startDrag(Qt::DropActions supportedActions) {
    const QModelIndexList rows = selectionModel() ? selectionModel()->selectedRows() : QModelIndexList();
    if (rows.isEmpty() || !model()) return;
    QMimeData* mime = model()->mimeData(rows);
    if (!mime) return;

    const QString title =
        rows.size() == 1 ? rows.first().siblingAtColumn(TrackTableModel::Title).data().toString() : QString();
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    const QPixmap pixmap = dragPixmap(dragLabel(static_cast<int>(rows.size()), title));
    drag->setPixmap(pixmap);
    // Below and to the right of the pointer, so the drop target stays visible.
    drag->setHotSpot(QPoint(-16, -8));
    drag->exec(supportedActions, defaultDropAction());
}

}  // namespace mampod
