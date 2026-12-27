#pragma once
#include "mixer_theme.h"
#include "spatial_settings.h"
#include <QtWidgets>

namespace spatial {

// Positions are polar coordinates relative to the listener. A marker's hit area
// never changes with its level. Keep the grabbed speaker until mouse release.
class Stage : public QWidget {
    // Stereo ambience can be much quieter than the front pair.
    static constexpr float floorDb = -120.f;
    static float strength(float db) { return std::clamp(1.f - db / floorDb, 0.f, 1.f); }
    const Settings &state;
    int drag = -1;
    QPointF grabOffset, lastPointer;
    double startAngle = 0;
    std::array<float, 8> levels{};
    // Repeat a short history of real peaks around each marker. These are level
    // meters, independent of the frequency analyzer below the map.
    std::array<std::array<float, 8>, 8> history{};
    int cursor = 0;
    qint64 historyElapsedMs = 0;

    QPointF center() const { return QPointF(width() * .5, height() * .5); }
    double radius(int distance) const { return width() * (.32 + .0009 * distance); }
    int hit(QPointF pos) const {
        int best = -1;
        double limit = 22.;
        for (int i = 0; i < 8; ++i) {
            const double d = QLineF(pos, point(i)).length();
            if (d < limit) {
                best = i;
                limit = d;
            }
        }
        return best;
    }
    void drawRing(QPainter &p, int i, const std::array<QPointF, 8> &points) const {
        if (levels[i] <= floorDb)
            return;
        const auto pt = points[i];
        double end = 20.5;
        for (int j = 0; j < 8; ++j)
            if (j != i)
                end = std::min(end, QLineF(pt, points[j]).length() / 2 - .6);
        if (end < 15.)
            return;
        const float level = strength(levels[i]);
        const auto &theme = mixerTheme();
        QColor color = levels[i] >= 0 ? theme.hot : theme.highContrast ? theme.icon : QColor("#74cadd");
        color.setAlphaF(.52 + .43 * level);
        p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap));
        for (int k = 0; k < 32; ++k) {
            double a = k * (2 * M_PI / 32);
            QPointF unit(std::sin(a), -std::cos(a));
            double peak = history[i][(cursor - k + 32) % 8];
            double span = (end - 14.5) * (.18 + .82 * level * (.34 + .66 * peak));
            p.drawLine(pt + 14.5 * unit, pt + (14.5 + span) * unit);
        }
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto &theme = mixerTheme();
        auto c = center();
        const auto grid = theme.window.control.lighter(135);
        p.setPen(grid);
        for (double r : {width() * .46, width() * .21, width() * .12})
            p.drawEllipse(c, r, r);
        p.setPen(QPen(theme.window.slider, 1, Qt::DashLine));
        p.setOpacity(.65);
        p.drawEllipse(c, radius(state.distance), radius(state.distance));
        p.setOpacity(1);

        std::array<QPointF, 8> points;
        for (int i = 0; i < 8; ++i)
            points[i] = point(i);
        const int partner = state.isLinked(selected) ? (selected ^ 1) : -1;
        p.setPen(QPen(theme.window.slider, 1.3));
        p.drawLine(c, points[selected]);
        if (partner >= 0)
            p.drawLine(c, points[partner]);

        // Forward-facing listener.
        p.setBrush(theme.window.field);
        p.setPen(grid);
        p.drawEllipse(c, width() * .12, width() * .12);
        p.setPen(QPen(theme.icon, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c + QPointF(-4, -15), c + QPointF(0, -19));
        p.drawLine(c + QPointF(0, -19), c + QPointF(4, -15));
        p.drawArc(QRectF(c.x() - 13, c.y() - 9, 26, 26), 0, 180 * 16);
        p.setPen(Qt::NoPen);
        p.setBrush(theme.icon);
        for (int sign : {-1, 1})
            p.drawRoundedRect(QRectF(c.x() + sign * 13 - 2, c.y() + 1, 4, 9), 2, 2);
        p.setOpacity(.65);
        p.drawEllipse(c + QPointF(0, 5), 8., 10.);
        p.setOpacity(1);

        QFont label = font();
        label.setPixelSize(11);
        label.setWeight(QFont::DemiBold);
        p.setFont(label);
        for (int i = 0; i < 8; ++i) {
            const auto pt = points[i];
            drawRing(p, i, points);
            const bool active = i == selected;
            p.setBrush(active ? theme.window.checked : theme.window.control);
            p.setPen(QPen(active && hasFocus()     ? theme.icon
                          : active || i == partner ? theme.window.slider
                                                   : grid.lighter(160),
                          active ? 1.8 : 1));
            p.drawEllipse(pt, 12.5, 12.5);
            p.setPen(theme.icon);
            p.drawText(QRectF(pt.x() - 14, pt.y() - 14, 28, 28), Qt::AlignCenter, labels[i]);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        drag = hit(e->position());
        if (drag < 0)
            return;
        lastPointer = e->position();
        grabOffset = lastPointer - point(drag);
        startAngle = state.layout[drag].angle;
        setCursor(Qt::ClosedHandCursor);
        choose(drag);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (drag < 0) {
            setCursor(hit(e->position()) < 0 ? Qt::ArrowCursor : Qt::OpenHandCursor);
            return;
        }
        lastPointer = e->position();
        auto vector = lastPointer - grabOffset - center();
        const double len = std::hypot(vector.x(), vector.y());
        double angle = std::atan2(vector.x(), -vector.y()) * 180. / M_PI;
        if (len < 4 || e->modifiers().testFlag(Qt::ControlModifier))
            angle = state.layout[drag].angle;
        int d = qRound((len - radius(0)) * 100 / (radius(100) - radius(0)));
        if (e->modifiers().testFlag(Qt::ShiftModifier))
            d = state.layout[drag].distance;
        // Crossing the back of the circle must not jump to the opposite side.
        moveSpeaker(qRound(startAngle + std::remainder(angle - startAngle, 360.)), d);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton || drag < 0)
            return;
        if (e->position() != lastPointer)
            mouseMoveEvent(e);
        cancelDrag();
        finished();
    }
    void contextMenuEvent(QContextMenuEvent *e) override {
        if (e->reason() == QContextMenuEvent::Mouse) {
            const int i = hit(e->pos());
            if (i >= 0)
                choose(i);
            menu->popup(e->globalPos());
        } else {
            menu->popup(mapToGlobal(point(selected).toPoint()));
        }
    }
    void keyPressEvent(QKeyEvent *e) override {
        auto pos = state.layout[selected];
        const int amount = e->modifiers().testFlag(Qt::ShiftModifier) ? 5 : 1;
        switch (e->key()) {
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            choose((selected + (e->key() == Qt::Key_PageDown ? 1 : 7)) % 8);
            return;
        case Qt::Key_Left:
            pos.angle -= amount;
            break;
        case Qt::Key_Right:
            pos.angle += amount;
            break;
        case Qt::Key_Up:
            pos.distance += amount;
            break;
        case Qt::Key_Down:
            pos.distance -= amount;
            break;
        default:
            QWidget::keyPressEvent(e);
            return;
        }
        moveSpeaker(pos.angle, pos.distance);
    }

  public:
    int selected = 0;
    QMenu *menu = new QMenu(this);
    std::function<void(int)> choose;
    std::function<void(int, int)> moveSpeaker;
    std::function<void()> finished;

    explicit Stage(const Settings &settings) : state(settings) {
        setObjectName("spatialStage");
        setFixedSize(240, 240);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setAccessibleName("Virtual speakers");
        setToolTip("Drag a speaker to adjust its angle and distance. Hold Shift for angle only or "
                   "Ctrl for distance only. Page Up and Page Down select a speaker. Arrow keys adjust it. "
                   "Right-click for mirroring and distance matching.");
        setAccessibleDescription(toolTip());
        clearLevels();
    }
    bool dragging() const { return drag >= 0; }
    void cancelDrag() {
        drag = -1;
        unsetCursor();
    }
    QPointF point(int i) const {
        const auto pos = state.layout[i];
        const double a = pos.angle * M_PI / 180;
        return center() + radius(pos.distance) * QPointF(std::sin(a), -std::cos(a));
    }
    void clearLevels() {
        levels.fill(floorDb);
        history = {};
        historyElapsedMs = 0;
        update();
    }
    void advance(const std::array<float, 8> &peaks, qint64 elapsedMs = 45) {
        bool changed = false;
        historyElapsedMs += elapsedMs;
        const auto steps = std::min<qint64>(historyElapsedMs / 45, 8);
        historyElapsedMs %= 45;
        for (int step = 0; step < steps; ++step) {
            cursor = (cursor + 1) % 8;
            for (auto &points : history)
                points[cursor] = 0;
        }
        for (int i = 0; i < 8; ++i) {
            const float db = 20.f * std::log10(std::max(.000001f, peaks[i]));
            changed |= db > floorDb || levels[i] > floorDb;
            levels[i] = std::max(db, levels[i] + floorDb * elapsedMs / 540.f);
            history[i][cursor] = std::max(history[i][cursor], strength(db));
        }
        if (changed)
            update();
    }
    QString levelText() const {
        return levels[selected] <= floorDb ? QStringLiteral("−∞ dBFS")
                                       : QString::number(levels[selected], 'f', 1) + " dBFS";
    }
};
} // namespace spatial
