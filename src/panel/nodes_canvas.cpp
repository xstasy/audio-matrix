#include "nodes_canvas.h"

#include "audio_session.h"
#include "mixer_theme.h"
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QToolTip>
#include <algorithm>
#include <cmath>

namespace Nodes {
namespace {
const QColor text("#f2f5f7"), subtle("#adb8c4");
const QString positions = "Positions/";
constexpr std::array<int, 7> meterThresholds{-60, -42, -30, -21, -13, -6, -1};

std::array<int, 2> litMeterBars(const AudioSession::Endpoint &state) {
    if (state.muted)
        return {};
    auto lit = [](float level) {
        return int(std::lower_bound(meterThresholds.begin(), meterThresholds.end(), level) -
                   meterThresholds.begin());
    };
    return {lit(state.peaks.level[0]), lit(state.peaks.level[1])};
}

QColor blend(QColor a, QColor b, qreal k) {
    return QColor::fromRgbF(a.redF() * (1 - k) + b.redF() * k, a.greenF() * (1 - k) + b.greenF() * k,
                            a.blueF() * (1 - k) + b.blueF() * k);
}
void fontSize(QPainter &p, int px, QFont::Weight weight = QFont::Medium) {
    auto f = p.font();
    f.setPixelSize(px);
    f.setWeight(weight);
    p.setFont(f);
}
void glyph(QPainter &p, Glyph icon, QPointF center, QColor ink, double size = 20) {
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
    case Glyph::Filter:
        for (int y : {5, 12, 19}) {
            auto x = y == 12 ? 15 : 8;
            line(3, y, x - 2, y);
            dot(x, y);
            line(x + 2, y, 21, y);
        }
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
QPainterPath roundedPath(const QList<QPointF> &points) {
    QPainterPath path(points.first());
    for (int i = 1; i + 1 < points.size(); ++i) {
        auto here = points[i];
        QLineF prev(here, points[i - 1]), next(here, points[i + 1]);
        auto r = std::min({7., prev.length() / 2, next.length() / 2});
        if (r < .2) {
            path.lineTo(here);
            continue;
        }
        prev.setLength(r);
        next.setLength(r);
        path.lineTo(prev.p2());
        path.quadTo(here, next.p2());
    }
    path.lineTo(points.last());
    return path;
}
QPainterPath simplePath(QPointF from, QPointF to) {
    double dx = std::max(20., std::abs(to.x() - from.x()) * .48);
    QPainterPath path(from);
    path.cubicTo(from + QPointF(dx, 0), to - QPointF(dx, 0), to);
    return path;
}
} // namespace

Canvas::Canvas(AudioSession *session, QWidget *parent) : QWidget(parent), session(session) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 200);
    setAccessibleName("Node graph");
    setAttribute(Qt::WA_OpaquePaintEvent);
    auto repaintMeters = [this] {
        if (!isVisible() || window()->isMinimized()) {
            lastMeterBars.clear();
            return;
        }
        for (const auto &n : std::as_const(layout.nodes)) {
            if (n.meter < 0 || !n.online)
                continue;
            const auto bars = litMeterBars(this->session->endpoint(n.meter));
            const auto previous = lastMeterBars.constFind(n.id);
            if (previous != lastMeterBars.cend() && bars == previous.value())
                continue;
            lastMeterBars.insert(n.id, bars);
            const auto row = rows.value(n.id);
            update(QRectF(offset + row.topRight() * scale - QPointF(34 * scale, 0),
                          QSizeF(33 * scale, row.height() * scale))
                       .toAlignedRect());
        }
    };
    if (session) {
        connect(session, &AudioSession::metersUpdated, this, repaintMeters);
        connect(session, &AudioSession::meterReset, this, repaintMeters);
    }
}
void Canvas::setLayoutData(Layout data) {
    if (drag != Drag::None)
        cancel();
    layout = std::move(data);
    lastMeterBars.clear();
    QSettings settings("LocalAudio", "Nodes");
    for (auto &c : layout.cards)
        c.rect.translate(settings.value(positions + c.key).toPointF());
    icons.clear();
    for (const auto &n : std::as_const(layout.nodes)) {
        if (n.glyph != Glyph::App && n.glyph != Glyph::Capture && !n.video)
            continue;
        QStringList keys{n.icon, n.raw.toLower(), n.name.toLower().section(' ', 0, 0)};
        if (n.raw == "spotify")
            keys << "spotify-launcher" << "com.spotify.Client";
        keys.removeDuplicates();
        for (const auto &key : keys) {
            if (key.isEmpty() || key.contains('/'))
                continue;
            auto icon = QIcon::fromTheme(key);
            if (icon.isNull()) {
                for (const auto &dir :
                     {"pixmaps/", "icons/hicolor/256x256/apps/", "icons/hicolor/128x128/apps/"}) {
                    auto file =
                        QStandardPaths::locate(QStandardPaths::GenericDataLocation, dir + key + ".png");
                    if (!file.isEmpty()) {
                        icon = QIcon(file);
                        break;
                    }
                }
            }
            if (!icon.isNull()) {
                icons[n.id] = icon;
                break;
            }
        }
    }
    hover.clear();
    hoverCable = -1;
    if (!layout.cables.contains(selected))
        selected = {};
    updatePaths();
    updateSearch();
    if (autoFit)
        fit();
    updateHint();
    update();
}
void Canvas::updatePaths() {
    rows.clear();
    paths.clear();
    for (const auto &c : std::as_const(layout.cards))
        for (int i = 0; i < c.rows.size(); ++i)
            rows.insert(c.rows[i], c.row(i));
    for (const auto &e : std::as_const(layout.cables)) {
        auto a = anchor(e.source, false), b = anchor(e.target, true);
        const auto &source = layout.nodes[e.source];
        if (e.type == Link::Send && b.x() - a.x() > 75) {
            // Each send has its own vertical track in the gap before the outputs.
            int lane = (source.bus == 0 ? 1 : source.bus == 1 ? 0 : source.bus) * 3 + source.slot;
            double x = a.x() + (b.x() - a.x()) * (.12 + .069 * lane);
            double h = (lane / 3 - 1.5) * 9;
            paths << roundedPath({a, {x, a.y()}, {x, b.y() + h}, {b.x() - 17, b.y() + h}, b});
        } else if (e.type == Link::External && !source.video && (b.x() - a.x() > 330 || b.x() < a.x())) {
            // Direct device connections and returns travel around the intermediate cards.
            auto ra = rows[e.source], rb = rows[e.target];
            double y = std::min(ra.top(), rb.top()) - 12;
            for (const auto &c : std::as_const(layout.cards)) {
                if (c.rows.contains(e.source))
                    y = c.rect.top() - 10;
            }
            for (const auto &c : std::as_const(layout.cards))
                if (c.rect.left() < std::max(a.x(), b.x()) && c.rect.right() > std::min(a.x(), b.x()) &&
                    y >= c.rect.top() - 5 && y <= c.rect.bottom() + 5) {
                    y = 53;
                    break;
                }
            paths << roundedPath(
                {a, a + QPointF(16, 0), {a.x() + 16, y}, {b.x() - 16, y}, b - QPointF(16, 0), b});
        } else
            paths << simplePath(a, b);
    }
}
QPointF Canvas::anchor(const QString &id, bool input) const {
    auto r = rows.value(id);
    return {input ? r.left() : r.right(), r.center().y()};
}
QRectF Canvas::bounds() const {
    QRectF r(QPointF(), layout.size);
    for (const auto &c : layout.cards)
        r |= c.rect.adjusted(-14, -12, 14, 12);
    return r;
}
void Canvas::setScale(double value) {
    scale = qBound(.05, value, 3.);
    emit zoomChanged(qRound(scale * 100));
}
void Canvas::fit() {
    const auto r = bounds();
    if (r.isEmpty())
        return;
    autoFit = true;
    setScale(std::min(width() / r.width(), height() / r.height()));
    offset = QPointF((width() - r.width() * scale) / 2, 0) - r.topLeft() * scale;
    update();
}
void Canvas::zoom(double ratio, QPointF center) {
    auto focus = world(center);
    autoFit = false;
    setScale(scale * ratio);
    offset = center - focus * scale;
    update();
}
void Canvas::resizeEvent(QResizeEvent *) {
    if (autoFit)
        fit();
}
void Canvas::resetLayout() {
    cancel();
    QSettings settings("LocalAudio", "Nodes");
    for (auto &c : layout.cards)
        c.rect.translate(-settings.value(positions + c.key).toPointF());
    settings.remove("Positions");
    updatePaths();
    fit();
}
bool Canvas::connected(const Node &n) const {
    return std::any_of(layout.cables.begin(), layout.cables.end(), [&](const Cable &e) {
        return e.type != Link::Internal && (e.source == n.id || e.target == n.id);
    });
}
void Canvas::drawRow(QPainter &p, const Node &n, QRectF r) {
    const auto &theme = mixerTheme();
    const QColor color = n.color();
    const bool on = connected(n);
    const bool hot = hover == n.id || selected.source == n.id || selected.target == n.id;
    const bool drop = drag == Drag::Patch && layout.allowed(held, n.id);
    auto x = r.left() + 13, y = r.center().y(), end = r.right() - 13;
    if (hot || (drop && r.contains(pointer)) ||
        (!query.isEmpty() && matches.contains(n.id))) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(color.red(), color.green(), color.blue(), 36));
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 5, 5);
    }
    if (n.send()) {
        fontSize(p, 13, QFont::DemiBold);
        p.setPen(on ? color : subtle);
        p.drawText(QRectF(x, y - 12, 30, 24), Qt::AlignVCenter, QString("A%1").arg(n.slot));
        x += 34;
        end -= 27;
        p.setPen(on ? color : QColor("#86909c"));
        if (on) {
            p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF{{end + 12, y - 4}, {end + 16, y}, {end + 12, y + 4}});
        } else {
            fontSize(p, 11);
            p.drawText(QRectF(end, y - 10, 26, 20), Qt::AlignCenter, "Off");
        }
    } else {
        const int size = r.height() < 36 ? 18 : 22;
        if (icons.contains(n.id))
            icons[n.id].paint(&p, QRectF(x, y - size / 2, size, size).toRect());
        else
            glyph(p, n.glyph, {x + size / 2, y}, n.isBus() || n.video ? color : theme.icon, size);
        x += size + 10;
    }
    if (n.glyph == Glyph::Mic && n.raw != "voice_out" &&
        std::any_of(layout.cables.cbegin(), layout.cables.cend(), [&](const Cable &c) {
            return c.source == n.id && layout.nodes[c.target].raw != "voice_in";
        })) {
        end -= 36;
        fontSize(p, 11, QFont::DemiBold);
        p.setPen(theme.highContrast ? QColor("#b99761") : QColor("#ffbd42"));
        p.drawText(QRectF(end, y - 10, 36, 20), Qt::AlignCenter, "RAW");
    }
    if (n.meter >= 0 && session && n.online) {
        const auto bars = litMeterBars(session->endpoint(n.meter));
        const QColor unlit = theme.highContrast ? theme.window.control : QColor("#475156");
        end -= 24;
        p.setPen(Qt::NoPen);
        for (int k = 0; k < 2; ++k) {
            for (size_t bar = 0; bar < meterThresholds.size(); ++bar) {
                p.setBrush(int(bar) < bars[k] ? theme.meter(meterThresholds[bar]) : unlit);
                p.drawRect(QRectF(end + 8 + 6 * k, y + 8 - bar * 3.25, 4, 2.55));
            }
        }
    }
    if (!n.online) {
        end -= 47;
        fontSize(p, 11);
        p.setPen(subtle);
        p.drawText(QRectF(end, y - 10, 50, 20), Qt::AlignCenter, "Offline");
    }
    if (n.isSlot()) {
        fontSize(p, 12, QFont::Bold);
        p.setPen(color);
        p.drawText(QRectF(x, y - 21, end - x, 20), Qt::AlignVCenter, QString("A%1").arg(n.slot));
        y += 9;
    }
    fontSize(p, n.send() ? 13 : (n.isBus() ? 16 : 14), n.send() ? QFont::Medium : QFont::DemiBold);
    p.setPen((n.send() && !on) || !n.online ? subtle : text);
    p.drawText(QRectF(x, y - 12, end - x, 24), Qt::AlignVCenter,
               p.fontMetrics().elidedText(n.name, Qt::ElideRight, int(end - x)));
    for (bool input : {true, false}) {
        if (input ? !n.input : !n.output)
            continue;
        auto a = anchor(n.id, input);
        bool active = input ? drop : held == n.id;
        auto ink = on || hot ? color : QColor("#85969d");
        if (active)
            ink = theme.highContrast ? theme.accent.lighter(120) : QColor("#ffffff");
        p.setPen(QPen(ink, 1.65));
        p.setBrush(active ? color : theme.panelBase);
        p.drawEllipse(a, active ? 6. : 4., active ? 6. : 4.);
    }
}
void Canvas::drawCard(QPainter &p, const Card &card) {
    const auto &n = layout.nodes[card.rows.first()];
    const auto &t = mixerTheme();
    bool hot = card.rows.contains(hover) || card.key == held;
    auto ink = n.isBus() ? n.color() : n.send() ? blend(t.edge, n.color(), .42) : blend(t.edge, subtle, .24);
    if (hot)
        ink = n.color().lighter(115);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 55));
    p.drawRoundedRect(card.rect.translated(0, 2), 8, 8);
    QLinearGradient fill(card.rect.topLeft(), card.rect.bottomLeft());
    fill.setColorAt(0, blend(t.window.control, n.color(), t.highContrast ? 0. : n.isBus() ? .12 : .025));
    fill.setColorAt(1, blend(t.window.field, n.color(), t.highContrast ? 0. : n.isBus() ? .08 : .025));
    p.setPen(QPen(ink, n.isBus() || hot ? 1.6 : 1.15));
    p.setBrush(fill);
    p.drawRoundedRect(card.rect, 8, 8);
    for (int i = 0; i < card.rows.size(); ++i) {
        auto r = card.row(i);
        if (i) {
            p.setPen(QPen(blend(t.window.field, subtle, .2), 1));
            p.drawLine(r.topLeft() + QPointF(1, 0), r.topRight() - QPointF(1, 0));
        }
        drawRow(p, layout.nodes[card.rows[i]], r);
    }
}
void Canvas::paintEvent(QPaintEvent *event) {
    QPainter p(this);
    const auto &t = mixerTheme();
    auto background = t.highContrast ? t.window.background : blend(t.window.background, t.window.field, .3);
    p.fillRect(rect(), background);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(offset);
    p.scale(scale, scale);
    constexpr Glyph symbols[] = {Glyph::App, Glyph::Bus, Glyph::Send, Glyph::Speaker, Glyph::Capture};
    static const QStringList names{"Applications", "Buses", "Mix sends", "Outputs", "Consumers"};
    auto mainBottom = layout.lanes.isEmpty() ? layout.size.height() - 8 : layout.lanes.first().first - 12;
    for (int i = 0; i < layout.headers.size(); ++i) {
        auto r = layout.headers[i];
        p.setPen(Qt::NoPen);
        p.setBrush(t.window.control);
        p.drawRoundedRect(r, 6, 6);
        glyph(p, symbols[i], r.center() - QPointF(r.width() / 2 - 23, 0), t.icon, 19);
        p.setPen(text);
        fontSize(p, 15, QFont::DemiBold);
        p.drawText(r.adjusted(43, 0, 0, 0), Qt::AlignVCenter, names[i]);
        if (i) {
            double x = (r.left() + layout.headers[i - 1].right()) * .5;
            p.setPen(QPen(blend(background, subtle, .16), 1, Qt::DotLine));
            p.drawLine(QPointF(x, 59), QPointF(x, mainBottom));
            p.setPen(QPen(subtle, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            auto y = r.center().y();
            p.drawLine(QPointF(x - 8, y), QPointF(x + 8, y));
            p.drawPolyline(QPolygonF{{x + 4, y - 4}, {x + 8, y}, {x + 4, y + 4}});
        }
    }
    for (int i = 0; i < layout.lanes.size(); ++i) {
        auto [y, symbol] = layout.lanes[i];
        double bottom = i + 1 < layout.lanes.size() ? layout.lanes[i + 1].first : layout.size.height() - 4;
        p.setPen(QPen(blend(background, subtle, .34), 1));
        p.drawLine(QPointF(17, y), QPointF(layout.size.width() - 17, y));
        glyph(p, symbol, {29, (bottom + y) / 2}, subtle, 21);
    }
    auto visible =
        QRectF(world(event->rect().topLeft()), world(event->rect().bottomRight())).adjusted(-8, -8, 8, 8);
    auto drawCable = [&](int i, bool highlighted) {
        const auto &link = layout.cables[i];
        const auto &a = layout.nodes[link.source], &b = layout.nodes[link.target];
        auto c = (b.isBus() ? b : a).color();
        if (link == moving)
            p.setOpacity(.2);
        else if (!highlighted && (!selected.source.isEmpty() || !query.isEmpty()))
            p.setOpacity(.32);
        if (highlighted)
            c = c.lighter(120);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(background, highlighted ? 7 : 4.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(paths[i]);
        p.setPen(QPen(c, highlighted ? 3.6 : 2.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(paths[i]);
        p.setOpacity(1);
    };
    QList<int> top;
    for (int i = 0; i < paths.size(); ++i) {
        if (!paths[i].boundingRect().adjusted(-5, -5, 5, 5).intersects(visible))
            continue;
        auto &e = layout.cables[i];
        if (i == hoverCable || e == selected || hover == e.source || hover == e.target ||
            matches.contains(e.source) || matches.contains(e.target))
            top << i;
        else
            drawCable(i, false);
    }
    for (auto i : top)
        drawCable(i, true);
    for (const auto &c : std::as_const(layout.cards))
        if (c.rect.intersects(visible))
            drawCard(p, c);
    if (drag == Drag::Patch && rows.contains(held)) {
        auto target = rowAt(pointer, true);
        bool valid = layout.allowed(held, target);
        auto color = layout.nodes[held].color();
        auto end = valid ? anchor(target, true) : pointer;
        p.setPen(QPen(color, 2.6, valid ? Qt::SolidLine : Qt::DashLine, Qt::RoundCap));
        p.drawPath(simplePath(anchor(held, false), end));
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(end, 5, 5);
    }
}
QString Canvas::rowAt(QPointF point, bool inputOnly) const {
    for (auto c = layout.cards.crbegin(); c != layout.cards.crend(); ++c)
        for (int i = 0; i < c->rows.size(); ++i) {
            auto id = c->rows[i];
            if (c->row(i).adjusted(-9, -1, 9, 1).contains(point) && (!inputOnly || layout.nodes[id].input))
                return id;
        }
    return {};
}
int Canvas::cableAt(QPointF point) const {
    QPainterPathStroker stroker;
    stroker.setWidth(std::clamp(11. / scale, 7., 19.));
    int hit = -1;
    // Prefer the closest cable even if the generous hit areas overlap.
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = paths.size() - 1; i >= 0; --i) {
            if (layout.cables[i].type == Link::Internal ||
                !paths[i].boundingRect().adjusted(-10, -10, 10, 10).contains(point))
                continue;
            if (stroker.createStroke(paths[i]).contains(point)) {
                if (pass || layout.cables[i] == selected)
                    return i;
                if (hit < 0)
                    hit = i;
            }
        }
        if (hit < 0)
            break;
        stroker.setWidth(4.);
    }
    return hit;
}
void Canvas::updateHint() {
    const QString from = selected.source, to = selected.target;
    QString label;
    if (busy)
        label = "Applying route…";
    else if (drag == Drag::Patch)
        label = "Drop on an input to " + QString(moving.source.isEmpty() ? "connect" : "move") +
                "   ·   Esc to cancel";
    else if (!from.isEmpty()) {
        auto a = layout.nodes.value(from);
        label = layout.describe(selected);
        if (a.glyph == Glyph::Mic && a.raw != "voice_out" && layout.nodes.value(to).raw != "voice_in")
            label += "    ·    Raw microphone bypasses Voice Mic mute";
    } else if (!query.isEmpty())
        label = matches.isEmpty() ? "No matching nodes"
                                  : QString("%1 matches    ·    Enter to locate").arg(matches.size());
    else
        label = "Drag an output to connect   ·   Drag a cable to move   ·   Select and press Delete to "
                "disconnect";
    emit hintChanged(label, !from.isEmpty() && !busy);
}
void Canvas::select(Cable cable) {
    selected = cable;
    updateHint();
    update();
}
void Canvas::cancel() {
    if (drag == Drag::Card) {
        for (auto &c : layout.cards)
            if (c.key == held)
                c.rect.moveTopLeft(start);
        updatePaths();
    }
    drag = Drag::None;
    held.clear();
    moving = {};
    unsetCursor();
    select({});
}
void Canvas::setBusy(bool v) {
    busy = v;
    if (v)
        cancel();
    updateHint();
}
void Canvas::disconnectSelection() {
    if (busy || selected.source.isEmpty())
        return;
    auto old = selected;
    cancel();
    emit edit({}, old);
}
void Canvas::mousePressEvent(QMouseEvent *e) {
    setFocus();
    pointer = world(e->position());
    press = e->position();
    auto id = rowAt(pointer);
    int hit = id.isEmpty() ? cableAt(pointer) : -1;
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && id.isEmpty() && hit < 0)) {
        select({});
        drag = Drag::Pan;
        start = offset;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (busy)
        return;
    if (e->button() == Qt::RightButton) {
        // Show every cable of a shared socket, including overlapping paths.
        QMenu menu(this);
        QMap<QAction *, Cable> choices;
        for (int i = 0; i < layout.cables.size(); ++i) {
            const auto &c = layout.cables[i];
            if (c.type == Link::Internal || (i != hit && c.target != id && c.source != id))
                continue;
            auto label = layout.describe(c);
            choices.insert(menu.addAction("Disconnect  " + label.replace("&", "&&")), c);
        }
        if (choices.isEmpty())
            return;
        if (choices.size() == 1)
            select(choices.first());
        connect(&menu, &QMenu::hovered, this, [&](QAction *action) {
            if (layout.cables.contains(choices.value(action)))
                select(choices.value(action));
        });
        auto choice = menu.exec(e->globalPosition().toPoint());
        if (choice && layout.cables.contains(choices.value(choice))) {
            select(choices.value(choice));
            disconnectSelection();
        }
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (hit >= 0) {
        moving = layout.cables[hit];
        select(moving);
        held = moving.source;
        drag = Drag::Patch;
    } else if (!id.isEmpty()) {
        select({});
        auto n = layout.nodes[id];
        if (n.output && QLineF(pointer, anchor(id, false)).length() <= 13) {
            held = id;
            drag = Drag::Patch;
        } else if (n.input && QLineF(pointer, anchor(id, true)).length() <= 12) {
            for (const auto &edge : std::as_const(layout.cables))
                if (edge.target == id && edge.type != Link::Internal) {
                    if (!moving.source.isEmpty()) {
                        moving = {};
                        return;
                    }
                    moving = edge;
                }
            if (moving.source.isEmpty())
                return;
            select(moving);
            held = moving.source;
            drag = Drag::Patch;
        } else {
            for (auto &c : layout.cards)
                if (c.rows.contains(id)) {
                    held = c.key;
                    start = c.rect.topLeft();
                    drag = Drag::Card;
                    break;
                }
        }
    }
    if (drag != Drag::None)
        setCursor(Qt::ClosedHandCursor);
    updateHint();
}
void Canvas::mouseMoveEvent(QMouseEvent *e) {
    auto point = e->position();
    pointer = world(point);
    auto delta = point - press;
    if (drag == Drag::Pan) {
        autoFit = false;
        offset = start + delta;
        update();
        return;
    }
    if (drag == Drag::Card) {
        if (delta.manhattanLength() < 4)
            return;
        for (auto &c : layout.cards)
            if (c.key == held)
                c.rect.moveTopLeft(start + delta / scale);
        updatePaths();
        update();
        return;
    }
    auto id = rowAt(pointer);
    auto link = id.isEmpty() ? cableAt(pointer) : -1;
    if (drag == Drag::Patch) {
        hover = id;
        hoverCable = -1;
        setCursor(id.isEmpty()               ? Qt::CrossCursor
                  : layout.allowed(held, id) ? Qt::DragCopyCursor
                                             : Qt::ForbiddenCursor);
        update();
        return;
    }
    if (id != hover || link != hoverCable) {
        hover = id;
        hoverCable = link;
        update();
    }
    if (link >= 0)
        setCursor(Qt::PointingHandCursor);
    else if (id.isEmpty())
        unsetCursor();
    else if (layout.nodes[id].output && QLineF(pointer, anchor(id, false)).length() <= 13)
        setCursor(Qt::CrossCursor);
    else
        setCursor(layout.nodes[id].send() ? Qt::PointingHandCursor : Qt::OpenHandCursor);
}
void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    const auto previous = drag;
    const auto source = held;
    auto old = moving;
    held.clear();
    moving = {};
    drag = Drag::None;
    unsetCursor();
    pointer = world(e->position());
    const bool tap = (press - e->position()).manhattanLength() < 4;
    if (previous == Drag::Card) {
        for (auto &c : layout.cards)
            if (c.key == source && c.rect.topLeft() != start) {
                QSettings settings("LocalAudio", "Nodes");
                auto key = positions + c.key;
                settings.setValue(key, settings.value(key).toPointF() + c.rect.topLeft() - start);
                break;
            }
        if (tap) {
            auto row = layout.nodes.value(rowAt(pointer));
            if (row.send()) {
                Cable edge = layout.connection(row.id, layout.slotsById[row.slot]);
                if (layout.cables.contains(edge))
                    emit edit({}, edge);
                else
                    emit edit(edge, {});
            }
        }
    } else if (previous == Drag::Patch && !tap) {
        auto target = rowAt(pointer, true);
        if (layout.allowed(source, target)) {
            auto edge = layout.connection(source, target);
            if (!(edge == old) && (old.source.isEmpty() || edge.type == old.type)) {
                select({});
                if (!layout.cables.contains(edge))
                    emit edit(edge, old);
            }
        }
    }
    updateHint();
    update();
}
void Canvas::wheelEvent(QWheelEvent *e) {
    if (e->modifiers() & Qt::ControlModifier)
        zoom(std::pow(1.12, e->angleDelta().y() / 120.), e->position());
    else {
        autoFit = false;
        auto delta = e->pixelDelta().isNull() ? e->angleDelta() / 2 : e->pixelDelta();
        offset += e->modifiers() & Qt::ShiftModifier ? QPoint(delta.y(), delta.x()) : delta;
        update();
    }
    e->accept();
}
void Canvas::leaveEvent(QEvent *) {
    hover.clear();
    hoverCable = -1;
    update();
}
void Canvas::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape)
        cancel();
    else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace)
        disconnectSelection();
    else if (e->key() == Qt::Key_F || e->key() == Qt::Key_0)
        fit();
    else if (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal)
        zoom(1.15, rect().center());
    else if (e->key() == Qt::Key_Minus)
        zoom(1 / 1.15, rect().center());
    else
        QWidget::keyPressEvent(e);
}
bool Canvas::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto event = static_cast<QHelpEvent *>(e);
        auto point = world(event->pos());
        auto id = rowAt(point);
        QString label;
        if (!id.isEmpty()) {
            auto &n = layout.nodes[id];
            label = n.caption();
            if (n.send())
                label += connected(n) ? "  ·  Click to disable send" : "  ·  Click to enable send";
            else if (n.glyph == Glyph::Mic && n.raw != "voice_out")
                label += "  ·  Raw input bypasses Voice Mic processing and mute";
            else if (n.raw != n.name && !n.raw.isEmpty())
                label += "\n" + n.raw;
        } else if (int i = cableAt(point); i >= 0) {
            label = layout.describe(layout.cables[i]);
        }
        if (label.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(event->globalPos(),
                               "<qt>" + label.toHtmlEscaped().replace("\n", "<br>") + "</qt>", this);
        return true;
    }
    return QWidget::event(e);
}
void Canvas::search(const QString &value) {
    query = value.trimmed();
    match = -1;
    updateSearch();
    select({});
}
void Canvas::updateSearch() {
    matches.clear();
    if (query.isEmpty())
        return;
    for (const auto &card : std::as_const(layout.cards))
        for (const auto &id : card.rows) {
            const auto &n = layout.nodes[id];
            auto label = n.send() ? layout.describe({id, layout.slotsById[n.slot]}) : n.caption();
            if (label.replace("→", " ").simplified().contains(query, Qt::CaseInsensitive) ||
                n.raw.contains(query, Qt::CaseInsensitive))
                matches << id;
        }
}
void Canvas::nextMatch() {
    if (matches.isEmpty())
        return;
    match = (match + 1) % matches.size();
    autoFit = false;
    setScale(std::max(1., scale));
    offset = QPointF(rect().center()) - rows[matches[match]].center() * scale;
    update();
}
} // namespace Nodes
