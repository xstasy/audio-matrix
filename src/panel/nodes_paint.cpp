#include "nodes_paint.h"
#include "channel_icons.h"
#include "mixer_theme.h"
#include <QPainterPath>

namespace Nodes {
QColor blend(QColor a, QColor b, qreal k) {
    return QColor::fromRgbF(a.redF() * (1 - k) + b.redF() * k, a.greenF() * (1 - k) + b.greenF() * k,
                            a.blueF() * (1 - k) + b.blueF() * k);
}
void fontSize(QPainter &p, int px, QFont::Weight weight) {
    auto f = p.font();
    f.setPixelSize(px);
    f.setWeight(weight);
    p.setFont(f);
}
void glyph(QPainter &p, Glyph icon, QPointF center, QColor ink, double size) {
    p.save();
    p.translate(center);
    p.scale(size / 24, size / 24);
    p.translate(-12, -12);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int a, int b, int x, int y) { p.drawLine(a, b, x, y); };
    auto box = [&](int x, int y, int w, int h, int r = 2) { p.drawRoundedRect(x, y, w, h, r, r); };
    auto dot = [&](int x, int y) { p.drawEllipse(QPoint(x, y), 2, 2); };
    switch (icon) {
    case Glyph::App:
        for (int a : {3, 14})
            for (int b : {3, 14})
                box(a, b, 7, 7, 1);
        break;
    case Glyph::Game: {
        QPainterPath pad;
        pad.moveTo(6, 5);
        pad.cubicTo(3, 5, -1, 23, 4, 19);
        pad.lineTo(8, 15);
        pad.lineTo(16, 15);
        pad.lineTo(20, 19);
        pad.cubicTo(25, 23, 21, 5, 18, 5);
        pad.closeSubpath();
        p.drawPath(pad);
        line(5, 10, 9, 10);
        line(7, 8, 7, 12);
        line(15, 11, 15, 12);
        line(18, 8, 18, 9);
        break;
    }
    case Glyph::Chat:
        box(2, 4, 15, 11, 4);
        line(5, 15, 5, 19);
        line(5, 19, 10, 15);
        p.drawArc(10, 8, 12, 12, -105 * 16, 180 * 16);
        break;
    case Glyph::Media:
        box(2, 4, 20, 16);
        line(7, 4, 7, 20);
        line(17, 4, 17, 20);
        for (int y : {9, 15}) {
            line(2, y, 7, y);
            line(17, y, 22, y);
        }
        break;
    case Glyph::Bus:
    case Glyph::Aux:
        p.drawPolygon(QPolygonF{{2, 7}, {12, 2}, {22, 7}, {12, 12}});
        for (int y : {12, 17}) {
            line(2, y, 12, y + 5);
            line(12, y + 5, 22, y);
        }
        break;
    case Glyph::Mic:
        box(9, 2, 6, 12, 3);
        p.drawArc(5, 4, 14, 14, 180 * 16, 180 * 16);
        line(12, 18, 12, 22);
        break;
    case Glyph::Cpu:
        box(5, 5, 14, 14, 2);
        box(9, 9, 6, 6, 1);
        for (int pin : {8, 12, 16}) {
            line(pin, 2, pin, 5);
            line(pin, 19, pin, 22);
            line(2, pin, 5, pin);
            line(19, pin, 22, pin);
        }
        break;
    case Glyph::Filter:
        for (int y : {5, 12, 19}) {
            auto x = y == 12 ? 15 : 8;
            line(3, y, x - 2, y);
            dot(x, y);
            line(x + 2, y, 21, y);
        }
        break;
    case Glyph::Effect:
        line(2, 10, 2, 14);
        line(7, 5, 7, 19);
        line(12, 2, 12, 22);
        line(17, 8, 17, 16);
        line(22, 10, 22, 14);
        break;
    case Glyph::Speaker:
        p.drawPolygon(QPolygonF{{2, 9}, {6, 9}, {12, 4}, {12, 20}, {6, 15}, {2, 15}});
        p.drawArc(9, 6, 9, 12, -52 * 16, 104 * 16);
        p.drawArc(4, 2, 18, 20, -46 * 16, 92 * 16);
        break;
    case Glyph::Headset:
        p.drawArc(3, 3, 18, 18, 0, 180 * 16);
        box(3, 12, 5, 8);
        box(16, 12, 5, 8);
        break;
    case Glyph::Stream:
        dot(12, 10);
        line(12, 13, 12, 22);
        for (int r : {6, 10})
            for (int a : {-48, 132})
                p.drawArc(12 - r, 10 - r, 2 * r, 2 * r, a * 16, 96 * 16);
        break;
    case Glyph::Send:
        dot(12, 4);
        dot(5, 19);
        dot(19, 19);
        line(12, 6, 12, 12);
        line(5, 12, 19, 12);
        line(5, 12, 5, 17);
        line(19, 12, 19, 17);
        break;
    case Glyph::Consumers:
        p.drawEllipse(QPoint(9, 7), 4, 4);
        p.drawArc(2, 14, 14, 12, 0, 180 * 16);
        line(2, 20, 2, 22);
        line(16, 20, 16, 22);
        p.drawArc(12, 3, 8, 8, -78 * 16, 156 * 16);
        p.drawArc(10, 14, 12, 12, 0, 80 * 16);
        break;
    case Glyph::Fit:
        for (int x : {3, 21})
            for (int y : {3, 21}) {
                line(x, y, x == 3 ? 9 : 15, y);
                line(x, y, x, y == 3 ? 9 : 15);
            }
        break;
    case Glyph::Chain:
        p.translate(12, 12);
        p.rotate(-45);
        p.translate(-12, -12);
        p.drawArc(0, 7, 14, 10, 35 * 16, 290 * 16);
        p.drawArc(10, 7, 14, 10, 215 * 16, 290 * 16);
        line(8, 12, 16, 12);
        break;
    case Glyph::Pin:
        p.drawPolygon(QPolygonF{
            {8, 4}, {19, 4}, {19, 6}, {17, 7}, {17, 12}, {21, 16}, {6, 16}, {10, 12}, {10, 7}, {8, 6}});
        line(13, 16, 13, 22);
        break;
    case Glyph::Mouse:
        box(5, 1, 14, 22, 7);
        line(12, 1, 12, 11);
        line(5, 11, 19, 11);
        break;
    case Glyph::Search:
        p.drawEllipse(QPoint(10, 10), 7, 7);
        line(15, 15, 22, 22);
        break;
    case Glyph::Capture:
        p.drawEllipse(QPoint(11, 11), 8, 8);
        dot(11, 11);
        line(16, 16, 22, 22);
        break;
    case Glyph::Video:
        box(2, 3, 20, 14);
        line(12, 17, 12, 21);
        line(7, 21, 17, 21);
        break;
    case Glyph::Camera:
        box(2, 6, 13, 12);
        p.drawPolygon(QPolygonF{{15, 10}, {22, 6}, {22, 18}, {15, 14}});
        break;
    }
    p.restore();
}
QIcon actionIcon(Glyph symbol) {
    QPixmap pixmap(48, 48);
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(2);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    glyph(p, symbol, {12, 12}, text, 22);
    p.end();
    return QIcon(pixmap);
}

void outputGlyph(QPainter &p, const Node &n, QPointF center, double size) {
    const auto image = ChannelIcons::busIcon(n.icon, text, 2);
    p.drawPixmap(QRectF(center.x() - size / 2, center.y() - size / 2, size, size), image, image.rect());
}

void badge(QPainter &p, const Node &n, QRectF r) {
    const auto c = n.color();
    QLinearGradient fill(r.topLeft(), r.bottomRight());
    fill.setColorAt(0, blend(mixerTheme().window.field, c, .43));
    fill.setColorAt(1, blend(mixerTheme().window.background, c, .24));
    p.setBrush(fill);
    p.setPen(QPen(blend(c, mixerTheme().window.background, .28), 1));
    p.drawRoundedRect(r, 7, 7);
    if (n.isBus() && !n.icon.isEmpty()) {
        const auto image = ChannelIcons::busIcon(n.icon, blend(c, Qt::white, .82));
        p.drawPixmap(r.adjusted(5, 5, -5, -5), image, image.rect());
    } else {
        glyph(p, n.glyph, r.center(), blend(c, Qt::white, .82), r.width() * .72);
    }
}

void segments(QPainter &p, QRectF r, QColor color, int count) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    QLinearGradient light(r.topLeft(), r.bottomLeft());
    light.setColorAt(0, blend(color, Qt::white, .38));
    light.setColorAt(1, color);
    const QBrush dark(blend(mixerTheme().window.field, subtle, .22));
    const double step = r.width() / 12;
    for (int i = 0; i < 12; ++i)
        p.fillRect(QRectF(r.x() + i * step, r.y(), step - 1.25, r.height()),
                   i < count ? QBrush(light) : dark);
    p.restore();
}

void slotTag(QPainter &p, QPointF center, int slot) {
    auto r = QRectF(center.x() - 16, center.y() - 9, 32, 18);
    p.setPen(QPen(blend(mixerTheme().window.field, subtle, .28), .85));
    p.setBrush(mixerTheme().window.field);
    p.drawRoundedRect(r, 4, 4);
    p.setPen(text);
    fontSize(p, 13);
    p.drawText(r, Qt::AlignCenter, QString("A%1").arg(slot));
}

void offline(QPainter &p, QPointF center) {
    p.setPen(Qt::NoPen);
    p.setBrush(amber);
    p.drawEllipse(center - QPointF(28, 0), 4, 4);
    p.setPen(text);
    fontSize(p, 13);
    p.drawText(QRectF(center.x() - 16, center.y() - 12, 60, 24), Qt::AlignVCenter, "Offline");
}

void surface(QPainter &p, QRectF r, QColor border, bool selected) {
    const auto &theme = mixerTheme();
    QLinearGradient fill(r.topLeft(), r.bottomLeft());
    fill.setColorAt(0, blend(theme.window.control, selected ? border : text, selected ? .19 : .025));
    fill.setColorAt(1, blend(theme.window.field, border, selected ? .065 : .025));
    p.setBrush(fill);
    p.setPen(QPen(border, selected ? 2.6 : 1.1));
    p.drawRoundedRect(r, 9, 9);
}
} // namespace Nodes
