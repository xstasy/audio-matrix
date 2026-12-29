#pragma once

#include <QIcon>
#include <QPainter>
#include <QPainterPath>

namespace NavigationIcons {
inline constexpr QSize size{24, 24};
enum Icon { Mixer, Nodes, Routing, Meters, Settings, Visualizer, Shuffle, Participants };

inline QPixmap draw(Icon icon, QColor ink) {
    QPixmap pix(size * 2);
    pix.fill(Qt::transparent);
    pix.setDevicePixelRatio(2);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(ink, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    switch (icon) {
    case Participants:
        p.drawEllipse(QPointF(9, 8), 3.5, 3.5);
        p.drawArc(QRectF(2, 14, 14, 12), 0, 180 * 16);
        p.drawLine(16, 8, 16, 11);
        p.drawLine(19, 5, 19, 14);
        p.drawLine(22, 7, 22, 12);
        break;
    case Shuffle: {
        QPainterPath paths;
        paths.moveTo(3, 18);
        paths.cubicTo(11, 18, 13, 6, 18, 6);
        paths.lineTo(21, 6);
        paths.moveTo(3, 6);
        paths.cubicTo(6, 6, 8, 8, 9, 9);
        paths.moveTo(14, 15);
        paths.cubicTo(16, 17, 17, 18, 21, 18);
        p.drawPath(paths);
        for (int y : {6, 18}) {
            p.drawLine(18, y - 3, 21, y);
            p.drawLine(18, y + 3, 21, y);
        }
        break;
    }
    case Mixer:
        for (int x : {4, 12, 20}) {
            const int y = x == 12 ? 8 : 15;
            p.drawLine(x, 3, x, y - 2);
            p.drawLine(x, y + 2, x, 21);
            p.drawRoundedRect(QRectF(x - 2.5, y - 2, 5, 4), 1, 1);
        }
        break;
    case Nodes:
        p.drawLine(12, 8, 12, 12);
        p.drawLine(5, 12, 19, 12);
        p.drawRoundedRect(9, 2, 6, 6, 1, 1);
        for (int x : {5, 19}) {
            p.drawLine(x, 12, x, 16);
            p.drawRoundedRect(x - 3, 16, 6, 6, 1, 1);
        }
        break;
    case Routing:
        p.drawEllipse(QPoint(4, 12), 2, 2);
        for (int y : {5, 19}) {
            QPainterPath path(QPointF(6, 12));
            path.cubicTo(12, 12, 9, y, 15, y);
            path.lineTo(21, y);
            p.drawPath(path);
            p.drawLine(18, y - 3, 21, y);
            p.drawLine(18, y + 3, 21, y);
        }
        break;
    case Visualizer: {
        const auto point = [&p](int x, int y, int r) {
            QPainterPath sparkle;
            sparkle.moveTo(x, y-r);
            sparkle.quadTo(x+1, y-1, x+r, y);
            sparkle.quadTo(x+1, y+1, x, y+r);
            sparkle.quadTo(x-1, y+1, x-r, y);
            sparkle.quadTo(x-1, y-1, x, y-r);
            p.drawPath(sparkle);
        };
        point(10, 13, 8);
        point(19, 5, 3);
        break;
    }
    case Meters:
        for (int x : {4, 12, 20}) {
            const int top = x == 12 ? 2 : x == 4 ? 6 : 10;
            for (int y = top; y <= 18; y += 4)
                p.fillRect(x - 2, y, 4, 3, ink);
        }
        break;
    case Settings: {
        p.translate(12, 12);
        QPainterPath gear;
        gear.moveTo(-3, -7);
        for (int tooth = 0; tooth < 8; ++tooth) {
            QTransform rotation;
            rotation.rotate(tooth * 45);
            for (QPointF point : {QPointF(-2, -7.5), QPointF(-1.5, -10), QPointF(1.5, -10),
                                  QPointF(2, -7.5), QPointF(3, -7)})
                gear.lineTo(rotation.map(point));
        }
        gear.closeSubpath();
        p.drawPath(gear);
        p.drawEllipse(QPointF(0, 0), 3, 3);
        break;
    }
    }
    return pix;
}
} // namespace NavigationIcons
