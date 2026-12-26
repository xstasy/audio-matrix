#include "nodes_summary.h"
#include "audio_session.h"
#include "mixer_theme.h"
#include "nodes_paint.h"
#include <QAbstractButton>

namespace Nodes {
namespace {
QString sendCount(int count, bool shortLabel = false) {
    return QString::number(count) + (shortLabel ? " " : " active ") + (count == 1 ? "send" : "sends");
}
// The parent paints the route and its meter. Keep normal focus, keyboard
// activation, tooltips and accessible button semantics for each destination.
class Action : public QAbstractButton {
  public:
    explicit Action(QWidget *parent) : QAbstractButton(parent) {
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
    }
    void paintEvent(QPaintEvent *) override {
        if (!isEnabled() || !(underMouse() || hasFocus()))
            return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(hasFocus() ? QPen(subtle) : Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, isDown() ? 40 : 18));
        p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 5, 5);
    }
};
} // namespace

Summary::Summary(AudioSession *session, QWidget *parent) : QWidget(parent), pin(new Action(this)) {
    hide();
    setAttribute(Qt::WA_NoMousePropagation);
    pin->setCheckable(true);
    connect(pin, &QAbstractButton::clicked, this, &Summary::pinChanged);
    for (int slot = 0; slot < 3; ++slot) {
        auto &button = destinations[slot].button;
        button = new Action(this);
        connect(button, &QAbstractButton::clicked, this,
                [this, slot] { emit destinationClicked(slot); });
    }
    clock.start();
    if (session)
        connect(session, &AudioSession::metersUpdated, this, &Summary::refreshMeters);
}

void Summary::sync(const Layout &g, int index, bool pinned, const Cable &selected, bool busy) {
    const auto next = g.nodes.value(g.buses.value(index));
    if (next.id != bus.id || next.online != bus.online)
        clearMeters();
    bus = next;
    if (!bus.isBus()) {
        hide();
        return;
    }
    pin->setChecked(pinned);
    pin->setAccessibleName((pinned ? "Unpin " : "Pin ") + bus.name);
    pin->setToolTip(pinned ? "Follow selection" : "Keep " + bus.name + " in the summary");
    selectedSlot = selected.bus == index ? selected.slot : -1;
    count = 0;
    for (int slot = 0; slot < 3; ++slot) {
        auto &d = destinations[slot];
        const auto target = g.slotsById[slot];
        const auto cable = g.connection(g.sendId(index, slot), target);
        const bool enabled = g.cables.contains(cable);
        const auto output = enabled ? g.nodes.value(target) : Node{};
        if (output.id != d.output.id || output.raw != d.output.raw || output.online != d.output.online) {
            d.reader = {};
            d.bars = -1;
        }
        d.output = output;
        d.button->setVisible(enabled);
        d.button->setEnabled(!busy);
        if (enabled) {
            ++count;
            if (d.bars < 0)
                d.button->setAccessibleDescription(bus.online && output.online ? "Waiting for samples"
                                                                               : "Offline");
            d.button->setAccessibleName("Select " + g.describe(cable));
            d.button->setToolTip(
                g.describe(cable) +
                (output.online && bus.online
                     ? "\nPost-EQ peak before output volume and mute. A dash means no recent samples."
                     : "\nOffline"));
        }
    }
    setAccessibleName(bus.name + ", " + sendCount(count));
    positionButtons();
    show();
    update();
}

void Summary::clearMeters() {
    for (auto &d : destinations) {
        if (d.bars >= 0)
            d.button->setAccessibleDescription("Waiting for samples");
        d.reader = {};
        d.bars = -1;
    }
}
void Summary::hideEvent(QHideEvent *) {
    clearMeters();
}
void Summary::refreshMeters() {
    if (!isVisible() || !bus.online || count == 0)
        return;
    if (window()->isMinimized() || visibleRegion().isEmpty()) {
        clearMeters();
        return;
    }
    auto *bank = eq::shared();
    if (!bank)
        return;
    for (auto &d : destinations) {
        if (bus.dspSlot < 0 || !d.output.isSlot() || !d.output.online)
            continue;
        auto &route = bank->route[3 * bus.dspSlot + d.output.slot];
        const auto db = d.reader.sample(route, clock.elapsed());
        const int bars = db ? meterBars(*db) : -1;
        if (bars != d.bars) {
            d.bars = bars;
            d.button->setAccessibleDescription(bars < 0    ? "Waiting for samples"
                                               : bars == 0 ? "Silent"
                                                           : "Signal present");
            update(d.button->geometry());
        }
    }
}

double Summary::scale() const {
    return compact ? 1. : width() / 252.;
}
QRectF Summary::area(int index) const {
    if (!compact)
        return {9, 96. + index * 35, 234, 35};
    const double start = width() < 800 ? 160 : 228;
    const double span = std::min(265., (width() - start - 40) / std::max(count, 1));
    return {start + index * span, 5, span, 46};
}
void Summary::place(QRect r, bool narrow) {
    compact = narrow;
    setGeometry(r);
    positionButtons();
    update();
}
void Summary::positionButtons() {
    const auto transform = QTransform::fromScale(scale(), scale());
    pin->setGeometry(
        transform.mapRect(compact ? QRectF(width() - 38, 10, 34, 34) : QRectF(212, 6, 32, 32)).toRect());
    int i = 0;
    for (auto &d : destinations)
        if (d.output.isSlot())
            d.button->setGeometry(transform.mapRect(area(i++)).toRect());
}
void Summary::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale(), scale());
    const auto color = bus.color();
    const auto &theme = mixerTheme();
    const bool small = compact && width() < 800;
    if (compact) {
        p.fillRect(rect(), theme.window.field);
        p.setPen(blend(theme.edge, color, .6));
        p.drawLine(0, 0, width(), 0);
    } else {
        surface(p, {1, 1, 250, height() / scale() - 2}, color);
        fontSize(p, 16, QFont::DemiBold);
        p.setPen(text);
        p.drawText(16, 28, pin->isChecked() ? "Pinned route" : "Selected route");
    }
    p.save();
    p.translate(QPointF(pin->geometry().center()) / scale());
    if (!pin->isChecked())
        p.rotate(40);
    glyph(p, Glyph::Pin, {}, pin->isChecked() ? color : text, 19);
    p.restore();
    const double y = compact ? 28 : 64;
    badge(p, bus, {16, y - 19, 38, 38});
    p.setPen(text);
    fontSize(p, 16, QFont::Bold);
    p.drawText(QRectF(68, y - 20, 140, 21), Qt::AlignVCenter, p.fontMetrics().elidedText(bus.name, Qt::ElideRight, 140));
    fontSize(p, 13);
    p.setPen(subtle);
    p.drawText(QRectF(68, y, 140, 21), Qt::AlignVCenter, sendCount(count, small));
    int index = 0;
    for (const auto &d : destinations) {
        if (!d.output.isSlot())
            continue;
        const auto r = area(index++);
        const double x = r.left(), cy = r.center().y();
        const bool tight = compact && r.width() < 210;
        p.setPen(QPen(blend(theme.window.field, subtle, .24), 1));
        if (compact)
            p.drawLine(r.topLeft() + QPointF(0, 4), r.bottomLeft() - QPointF(0, 4));
        else if (index > 1)
            p.drawLine(r.topLeft() + QPointF(6, 0), r.topRight() - QPointF(6, 0));
        if (d.output.slot == selectedSlot) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(color.red(), color.green(), color.blue(), 46));
            p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 5, 5);
        }
        if (!tight)
            glyph(p, Glyph::Chain, {x + 15, cy}, text, 16);
        const double baseline = tight ? cy - 9 : cy;
        slotTag(p, {x + (tight ? 24 : 47), baseline}, d.output.slot);
        const double start = x + (tight ? 45 : 72);
        const auto w = tight ? r.width() - 52 : r.width() - 161;
        p.setPen(text);
        fontSize(p, 14);
        p.drawText(QRectF(start, baseline - 11, w, 22), Qt::AlignVCenter,
                   p.fontMetrics().elidedText(d.output.name, Qt::ElideRight, int(w)));
        QRectF bar =
            tight ? QRectF(x + 10, cy + 7, r.width() - 20, 8) : QRectF(r.right() - 83, cy - 5, 76, 10);
        if (!bus.online || !d.output.online)
            offline(p, bar.center());
        else if (d.bars < 0)
            p.drawText(bar.adjusted(0, -6, 0, 6), Qt::AlignCenter, "—");
        else
            segments(p, bar, color, d.bars);
    }
}
} // namespace Nodes
