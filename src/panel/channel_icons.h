#pragma once
#include "../layout.h"
#include "mixer_theme.h"
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <array>

namespace ChannelIcons {
inline void drawOutput(QPainter &pen, bool speaker) {
    if (speaker) {
        QPolygonF cone;
        cone << QPointF(2, 9) << QPointF(6, 9) << QPointF(12, 4) << QPointF(12, 20) << QPointF(6, 15)
             << QPointF(2, 15);
        pen.drawPolygon(cone);
        pen.drawArc(9, 6, 9, 12, -52 * 16, 104 * 16);
        pen.drawArc(4, 2, 18, 20, -46 * 16, 92 * 16);
    } else {
        pen.drawArc(3, 3, 18, 18, 0, 180 * 16);
        pen.drawRoundedRect(3, 12, 5, 8, 2, 2);
        pen.drawRoundedRect(16, 12, 5, 8, 2, 2);
    }
}
inline void drawStream(QPainter &pen) {
    pen.drawRoundedRect(2, 3, 20, 15, 2, 2);
    pen.drawLine(8, 21, 16, 21);
    pen.drawLine(12, 18, 12, 21);
}

inline QIcon routeIcon(bool speaker, bool stream = false) {
    QPixmap pix(48, 48);
    pix.fill(Qt::transparent);
    pix.setDevicePixelRatio(2);
    QPainter pen(&pix);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.setPen(QPen(mixerTheme().icon, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (stream)
        drawStream(pen);
    else
        drawOutput(pen, speaker);
    pen.end();
    return QIcon(pix);
}

inline QPixmap stripIcon(int index, QColor ink = mixerTheme().accent) {
    QPixmap pic(48, 48);
    pic.fill(Qt::transparent);
    pic.setDevicePixelRatio(2);
    QPainter pen(&pic);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.setPen(QPen(ink, 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int x, int y, int a, int b) { pen.drawLine(x, y, a, b); };
    auto dot = [&](int x, int y, int r) {
        pen.setBrush(ink);
        pen.drawEllipse(QPoint(x, y), r, r);
        pen.setBrush(Qt::NoBrush);
    };
    switch (index) {
    case 0:
        pen.drawRoundedRect(9, 2, 6, 12, 3, 3);
        pen.drawArc(5, 4, 14, 14, 180 * 16, 180 * 16);
        line(12, 18, 12, 22);
        break;
    case 1: {
        QPainterPath pad;
        pad.moveTo(5, 6);
        pad.cubicTo(3, 6, 0, 19, 3, 19);
        pad.lineTo(8, 15);
        pad.lineTo(16, 15);
        pad.lineTo(21, 19);
        pad.cubicTo(24, 19, 21, 6, 19, 6);
        pad.closeSubpath();
        pen.drawPath(pad);
        line(5, 11, 9, 11);
        line(7, 9, 7, 13);
        dot(16, 12, 1);
        dot(19, 9, 1);
        break;
    }
    case 2:
        pen.drawRoundedRect(3, 4, 18, 13, 3, 3);
        line(7, 17, 7, 21);
        line(7, 21, 12, 17);
        line(7, 9, 17, 9);
        line(7, 12, 14, 12);
        break;
    case 3:
        line(9, 17, 9, 5);
        line(9, 5, 19, 3);
        line(19, 3, 19, 15);
        dot(6, 17, 3);
        dot(16, 15, 3);
        break;
    case 4:
        for (int k = 0; k < 5; k++) {
            int h = std::array{3, 7, 10, 5, 2}[k];
            line(4 + k * 4, 12 - h, 4 + k * 4, 12 + h);
        }
        break;
    case 8: // Browser
        pen.drawEllipse(2, 2, 20, 20);
        pen.drawEllipse(8, 2, 8, 20);
        line(2, 12, 22, 12);
        break;
    case 9:
        pen.drawRoundedRect(2, 5, 13, 14, 2, 2);
        pen.drawPolygon(QPolygon({{15, 10}, {22, 6}, {22, 18}, {15, 14}}));
        break;
    case 10:
        dot(12, 12, 2);
        for (int r : {6, 10})
            for (int a : {-45, 135})
                pen.drawArc(12 - r, 12 - r, 2 * r, 2 * r, a * 16, 90 * 16);
        break;
    case 11:
        pen.drawArc(5, 4, 14, 14, 0, 180 * 16);
        line(5, 11, 3, 17);
        line(19, 11, 21, 17);
        line(3, 17, 21, 17);
        line(11, 21, 13, 21);
        break;
    case 12:
        pen.drawRoundedRect(1, 5, 22, 14, 2, 2);
        for (int x : {5, 10, 15, 19})
            dot(x, 10, 1);
        line(7, 15, 17, 15);
        break;
    case -1: // Master switch, visually distinct from the individual destinations.
        pen.drawArc(QRectF(3, 3, 18, 18), 125 * 16, 290 * 16);
        line(12, 2, 12, 12);
        break;
    case 7:
        drawStream(pen);
        break;
    case 5:
    case 6:
        drawOutput(pen, index == 6);
        break;
    }
    pen.end();
    return pic;
}

inline QPixmap busIcon(const QString &icon, QColor ink) {
    static constexpr int drawings[] = {1, 2, 3, 4, 8, 9, 0, 5, 6, 10, 11, 12};
    const auto i = MatrixLayout::icons().indexOf(icon);
    return stripIcon(i >= 0 && i < int(std::size(drawings)) ? drawings[i] : 4, ink);
}
inline QPixmap busIcon(const MatrixLayout::Bus &bus) {
    return busIcon(bus.icon, bus.color.isEmpty() ? mixerTheme().accent : QColor(bus.color));
}
} // namespace ChannelIcons
