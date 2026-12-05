#include "app/LineIcons.h"

#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>

namespace mampod {

QPixmap lineIconPixmap(LineIcon icon, const QColor& color, int size, qreal dpr) {
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    // Draw on a 16-unit grid and scale, so every icon shares one stroke weight.
    p.scale(size / 16.0, size / 16.0);
    const QPen pen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const auto arrowHead = [&p](QPointF tip, QPointF a, QPointF b) { p.drawPolyline(QPolygonF{a, tip, b}); };

    switch (icon) {
    case LineIcon::Reload:
        p.drawArc(QRectF(2.5, 2.5, 11, 11), 60 * 16, 290 * 16);
        arrowHead({10.9, 3.2}, {8.2, 1.8}, {10.4, 5.9});
        break;
    case LineIcon::Eject:
        p.drawPolygon(QPolygonF{{8, 3}, {13, 9}, {3, 9}});
        p.drawLine(QPointF(3, 12.5), QPointF(13, 12.5));
        break;
    case LineIcon::Add:
        p.drawLine(QPointF(8, 3), QPointF(8, 13));
        p.drawLine(QPointF(3, 8), QPointF(13, 8));
        break;
    case LineIcon::Sync:
        p.drawArc(QRectF(2.5, 2.5, 11, 11), 20 * 16, 140 * 16);
        arrowHead({13.2, 6.1}, {13.6, 3.3}, {10.8, 5.6});
        p.drawArc(QRectF(2.5, 2.5, 11, 11), 200 * 16, 140 * 16);
        arrowHead({2.8, 9.9}, {2.4, 12.7}, {5.2, 10.4});
        break;
    case LineIcon::Search:
        p.drawEllipse(QRectF(2.5, 2.5, 8, 8));
        p.drawLine(QPointF(9.4, 9.4), QPointF(13.5, 13.5));
        break;
    case LineIcon::Previous:
    case LineIcon::Next: {
        if (icon == LineIcon::Next) {
            p.translate(16, 0);
            p.scale(-1, 1);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(2.5, 3.5, 1.8, 9), 0.6, 0.6);
        p.drawPolygon(QPolygonF{{13.5, 3.5}, {13.5, 12.5}, {5, 8}});
        break;
    }
    case LineIcon::Play:
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPolygon(QPolygonF{{4.5, 2.5}, {13.5, 8}, {4.5, 13.5}});
        break;
    case LineIcon::Pause:
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(4, 3, 3, 10), 0.8, 0.8);
        p.drawRoundedRect(QRectF(9, 3, 3, 10), 0.8, 0.8);
        break;
    case LineIcon::Shuffle:
        p.drawPolyline(QPolygonF{QPointF{2, 4}, {5, 4}, {11, 12}, {14, 12}});
        p.drawPolyline(QPolygonF{QPointF{2, 12}, {5, 12}, {11, 4}, {14, 4}});
        p.drawPolyline(QPolygonF{QPointF{12, 2}, {14, 4}, {12, 6}});
        p.drawPolyline(QPolygonF{QPointF{12, 10}, {14, 12}, {12, 14}});
        break;
    case LineIcon::Repeat:
    case LineIcon::RepeatOne:
        p.drawPolyline(QPolygonF{QPointF{2, 7}, {2, 4}, {14, 4}});
        p.drawPolyline(QPolygonF{QPointF{12, 2}, {14, 4}, {12, 6}});
        p.drawPolyline(QPolygonF{QPointF{14, 9}, {14, 12}, {2, 12}});
        p.drawPolyline(QPolygonF{QPointF{4, 10}, {2, 12}, {4, 14}});
        if (icon == LineIcon::RepeatOne)
            p.drawPolyline(QPolygonF{QPointF{7, 7}, {8.5, 6}, {8.5, 10}});
        break;
    case LineIcon::Queue:
        for (int y : {4, 8, 12}) {
            p.drawPoint(QPointF(2, y));
            p.drawLine(QPointF(5, y), QPointF(14, y));
        }
        break;
    case LineIcon::Volume:
        p.drawPolygon(QPolygonF{{2.5, 6}, {5, 6}, {8.5, 3}, {8.5, 13}, {5, 10}, {2.5, 10}});
        p.drawArc(QRectF(7, 5, 5, 6), -60 * 16, 120 * 16);
        p.drawArc(QRectF(7, 2.5, 8, 11), -60 * 16, 120 * 16);
        break;
    }
    p.end();
    return pixmap;
}

QIcon lineIcon(LineIcon icon, const QPalette& palette, int size) {
    QIcon result;
    const QColor normal = palette.color(QPalette::Active, QPalette::WindowText);
    QColor disabled = normal;
    disabled.setAlphaF(0.32);
    for (qreal dpr : {1.0, 2.0}) {
        result.addPixmap(lineIconPixmap(icon, normal, size, dpr), QIcon::Normal);
        result.addPixmap(lineIconPixmap(icon, disabled, size, dpr), QIcon::Disabled);
    }
    return result;
}

}  // namespace mampod
