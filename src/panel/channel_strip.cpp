#include "mixer_theme.h"
#include "channel_strip.h"
#include "gain.h"
#include "../voice/speech_activity.h"
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QRandomGenerator>
#include <QStyle>
#include <QTimer>
#include <QToolTip>
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
#include <QAccessibilityHints>
#include <QStyleHints>
#endif
#include <algorithm>
#include <cmath>

namespace {
const QColor ink("#f1f0ec");

QColor translucent(QColor c, int alpha) {
    c.setAlpha(alpha);
    return c;
}
constexpr int railTop = 41, railBottom = 15;
constexpr int grabMargin = 6;

QColor spectrumColor(int side) {
    const auto &theme = mixerTheme();
    // Keep Carbon Dark's amber and red for level warnings.
    if (theme.highContrast)
        return side ? theme.icon.lighter(125) : theme.mid;
    return side ? theme.high : theme.low;
}

// The first six scale intervals each cover 6 dB, the last two cover 12 dB.
double scaleDb(double steps) {
    return steps <= 6 ? -steps * 6 : -36 - (steps - 6) * 12;
}

QLinearGradient vertical(const QRectF &r, QColor top, QColor base) {
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0, top);
    g.setColorAt(1, base);
    return g;
}

void bevel(QPainter &p, QRectF r, qreal radius, QBrush face, QBrush edge, qreal weight = 1) {
    p.setPen(QPen(edge, weight));
    p.setBrush(face);
    p.drawRoundedRect(r, radius, radius);
}

void label(QPainter &p, QRect r, const QString &text, int size, QFont::Weight weight = QFont::Normal,
           QColor color = ink, int align = Qt::AlignCenter, std::initializer_list<QString> samples = {}) {
    QFont f("Noto Sans");
    f.setWeight(weight);
    f.setStyleStrategy(QFont::PreferAntialias);
    auto fits = [&] {
        const QFontMetrics metrics(f);
        const auto within = [&](const QString &value) { return metrics.horizontalAdvance(value) <= r.width(); };
        return within(text) && std::all_of(samples.begin(), samples.end(), within);
    };
    do {
        f.setPixelSize(size--);
    } while (size >= 10 && !fits());
    p.setFont(f);
    p.setPen(QColor(0, 0, 0, 210));
    p.drawText(r.translated(0, 1), align, text);
    p.setPen(color);
    p.drawText(r, align, text);
}

template <typename Draw> void cached(QPainter &p, const QWidget *widget, QPixmap &layer, Draw draw) {
    const auto ratio = widget->devicePixelRatioF();
    const auto size = widget->size() * ratio;
    if (layer.size() != size || layer.devicePixelRatio() != ratio) {
        layer = QPixmap(size);
        layer.setDevicePixelRatio(ratio);
        layer.fill(Qt::transparent);
        QPainter paint(&layer);
        paint.setRenderHint(QPainter::Antialiasing);
        draw(paint);
    }
    p.drawPixmap(0, 0, layer);
}

void seam(QPainter &p, int width, int y, int inset = 10) {
    QLinearGradient line(inset, 0, width - inset, 0);
    QColor edge = QColor("#545659");
    line.setColorAt(0, edge);
    line.setColorAt(.16, QColor("#999b9a"));
    line.setColorAt(.52, QColor("#828584"));
    line.setColorAt(.84, QColor("#999b9a"));
    line.setColorAt(1, edge);
    p.fillRect(inset, y - 1, width - 2 * inset, 3, QColor(0, 0, 0, 140));
    p.fillRect(inset, y, width - 2 * inset, 1, line);
}

void screw(QPainter &p, int x, int y) {
    p.save();
    p.translate(x, y);
    QRectF r(-5.5, -5.5, 11, 11);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 150));
    p.drawEllipse(r.adjusted(-1, 0, 1, 2));
    bevel(p, r, 6, vertical(r, QColor("#929699"), QColor("#0c0d0d")), QColor("#090a0a"));
    p.setPen(QPen(QColor("#858585"), .7));
    p.setBrush(QColor("#080908"));
    QPolygonF hex;
    for (int i = 0; i < 6; i++)
        hex << QPointF(2.3 * std::cos(i * M_PI / 3), 2.3 * std::sin(i * M_PI / 3) + .3);
    p.drawPolygon(hex);
    p.restore();
}

class StripHeader : public QPushButton {
  public:
    StripHeader(ChannelStrip *strip, const QString &title, bool selectable)
        : QPushButton(title, strip), strip(strip), menu(selectable) {
        setFixedHeight(51);
        setToolTip(title);
        setAccessibleName(title);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFlat(true);
        setCursor(menu ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (!menu) {
            setFocusPolicy(Qt::NoFocus);
            setAttribute(Qt::WA_TransparentForMouseEvents);
        }
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        bool active = menu && (underMouse() || hasFocus() || isDown());
        if (active)
            bevel(p, QRectF(rect()).adjusted(2, strip->isCompact() ? 0 : 9, -2, -1), 6, translucent(mixerTheme().accent, 18),
                  translucent(mixerTheme().accent, 130));
        const bool compact = strip->isCompact();
        const int sz = compact ? 24 : std::clamp(width() / 5, 24, 32);
        QFont font("Noto Sans");
        font.setWeight(QFont::DemiBold);
        const int space = compact ? width() - 6 : width() - sz - (menu ? 27 : 12);
        int tw = 0;
        for (int size = compact ? 16 : 20; size >= 12; --size) {
            font.setPixelSize(size);
            const int needed = QFontMetrics(font).horizontalAdvance(text()) + 2;
            if (needed <= space) {
                tw = needed;
                break;
            }
        }
        const int beside = !compact && tw ? tw + 8 : 0;
        int x = (width() - sz - beside - (menu && !compact ? 14 : 0)) / 2;
        const int cy = (compact && tw ? 14 : height() / 2 + 4) + isDown();
        icon().paint(&p, QRect(x, cy - sz / 2, sz, sz));
        x += sz;
        if (tw) {
            const QRect name = compact ? QRect(3, 26 + isDown(), space, 24) : QRect(x + 8, cy - 17, tw, 34);
            label(p, name, text(), font.pixelSize(), QFont::DemiBold, active ? mixerTheme().accent : ink);
            x += beside;
        }
        if (menu) {
            x += 5;
            p.setPen(QPen(active ? mixerTheme().accent : QColor("#b9babc"), 1.6, Qt::SolidLine,
                          Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygon({{x, cy - 1}, {x + 3, cy + 2}, {x + 6, cy - 1}}));
        }
    }

  private:
    const ChannelStrip *strip;
    bool menu;
};

class MuteButton : public QPushButton {
  public:
    MuteButton(const QString &label, ChannelStrip *parent) : QPushButton(label, parent), strip(parent) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled())
            p.setOpacity(.5);
        bool down = isDown() || isChecked();
        const bool compact = strip->isCompact();
        const QColor light = isChecked() ? mixerTheme().muted : mixerTheme().accent;
        if (compact)
            drawKey(p, light, down);
        else
            drawButton(p, light, down);
        const int size = compact ? std::min(22, height() * 3 / 5) : std::min(21, width() - 5);
        const int cy = compact ? (height() - 6) / 2 + down : 19 + 2 * down;
        QPoint center(width() / 2, cy);
        icon().paint(&p, QRect(center.x() - size / 2, center.y() - size / 2, size, size));
        if (isChecked()) {
            const int radius = std::min(8, size / 2 - 1);
            const QPoint diagonal(radius, radius);
            p.setPen(QPen(light.darker(240), 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(center - diagonal, center + diagonal);
            p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(center - diagonal, center + diagonal);
        }
        auto led = ChannelStrip::statusLight(this);
        QColor glow = light;
        glow.setAlpha(45);
        if (isEnabled()) {
            bevel(p, led.adjusted(-3, -3, 3, 3), 5, glow, Qt::transparent);
        }
        bevel(p, led.adjusted(-1, -1, 1, 1), 2, Qt::black, QColor("#101011"));
        bevel(p, led, 1.5, isEnabled() ? light : QColor("#262829"), Qt::transparent);
        if (isEnabled())
            p.fillRect(led.adjusted(1, 1, -1, -1), light.lighter(128));
    }

  private:
    ChannelStrip *strip;

    void drawKey(QPainter &p, QColor light, bool down) const {
        // Round only the outside corners. The straight inside edges share a one-pixel seam.
        const QRect panel = strip->controlsRect();
        const bool left = x() == panel.left(), right = geometry().right() == panel.right();
        const bool top = y() == panel.top(), bottom = geometry().bottom() == panel.bottom();
        const qreal radius = std::min(8., height() * .19);
        const qreal tl = top && left ? radius : 1, tr = top && right ? radius : 1;
        const qreal bl = bottom && left ? radius : 1, br = bottom && right ? radius : 1;
        const qreal l = .5, r = width() - .5, t = .5, b = height() - .5;
        QPainterPath outline;
        outline.moveTo(l + tl, t);
        outline.lineTo(r - tr, t);
        outline.quadTo(r, t, r, t + tr);
        outline.lineTo(r, b - br);
        outline.quadTo(r, b, r - br, b);
        outline.lineTo(l + bl, b);
        outline.quadTo(l, b, l, b - bl);
        outline.lineTo(l, t + tl);
        outline.quadTo(l, t, l + tl, t);
        outline.closeSubpath();

        QColor face = isChecked() ? light.darker(215) : QColor("#373a3d");
        if (underMouse()) face = face.lighter(128);
        auto metal = vertical(rect(), down ? face.darker(210) : face.lighter(140), face.darker(215));
        metal.setColorAt(.12, face);
        metal.setColorAt(.84, face.darker(158));
        metal.setColorAt(.94, face.darker(down ? 165 : 190));
        metal.setColorAt(1, QColor("#08090a"));
        auto rim = vertical(rect(), down ? QColor("#08090a") : QColor("#b9babb"), QColor("#101113"));
        rim.setColorAt(.30, down ? face.darker(135) : QColor("#484a4c"));
        p.setBrush(metal);
        p.setPen(hasFocus() ? QPen(mixerTheme().accent) : QPen(rim, 1));
        p.drawPath(outline);
    }

    void drawButton(QPainter &p, QColor light, bool down) const {
        QRectF r = QRectF(rect()).adjusted(1, 2, -1, -3);
        bevel(p, r.translated(0, 1), 6, QColor("#080808"), Qt::black, 2);
        r.adjust(1, down ? 3 : 0, -1, 0);
        bevel(p, r, 5, vertical(r, QColor("#0b0b0c"), light), Qt::black);
        r.adjust(.5, 0, -.5, down ? -1 : -2.5);
        QColor top = isChecked() ? light.darker(200) : QColor("#282b2d");
        QColor base = isChecked() ? light.darker(440) : QColor("#111214");
        if (underMouse())
            top = top.lighter(135);
        bevel(p, r, 5, vertical(r, top, base),
              vertical(r, down ? QColor("#161516") : QColor("#9a9c9d"), QColor("#0c0e0f")), 1.4);
        if (hasFocus())
            bevel(p, r.adjusted(1, 1, -1, -1), 4, Qt::NoBrush, mixerTheme().accent);
    }
};
} // namespace

QRect ChannelStrip::statusLight(const QPushButton *button) {
    if (static_cast<const ChannelStrip *>(button->parentWidget())->isCompact()) {
        const int w = std::min(24, button->width() / 2);
        // The HDR overlay insets the painted light by one pixel on every edge.
        constexpr int h = 3;
        const int y = button->height() - h - (button->height() < 30 ? 3 : 6);
        return {(button->width() - w) / 2, y + (button->isDown() || button->isChecked()), w, h};
    }
    int width = std::clamp(button->width() / 2, 12, 24);
    return {(button->width() - width) / 2, 33 + 2 * (button->isDown() || button->isChecked()), width, 4};
}

struct ChannelStrip::SpeechWarning : QTimer {
    voice::SpeechActivity *activity = voice::speechActivity();
    QElapsedTimer clock;
    qint64 lastFrame = 0, lastTick = 0;
    bool speaking = false;
    qreal level = 0, opacity = 0;

    explicit SpeechWarning(ChannelStrip *strip) : QTimer(strip) {
        setInterval(33);
        connect(this, &QTimer::timeout, strip, [this, strip] {
            const qint64 now = clock.elapsed();
            const auto status = activity->poll();
            if (status != voice::SpeechActivity::NoFrame) {
                lastFrame = now;
                speaking = status == voice::SpeechActivity::Speaking;
            } else if (now - lastFrame > 180) {
                // The graph stopped or was replaced. Discard any held word.
                activity->listen(true);
                speaking = false;
                level = 0;
            }
            bool reduceMotion =
                strip->style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, strip) == 0;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            reduceMotion |= QGuiApplication::styleHints()->accessibility()->motionPreference()
                            == Qt::MotionPreference::ReducedMotion;
#endif
            const auto dt = now - lastTick;
            lastTick = now;
            level = reduceMotion ? qreal(speaking)
                                 : std::clamp(level + dt / (speaking ? 130. : -240.), 0., 1.);
            const qreal next = level * (reduceMotion ? .85 : .7 + .3 * std::sin(now * 2 * M_PI / 1400));
            if (opacity != next) {
                opacity = next;
                strip->update();
            }
        });
    }

    ~SpeechWarning() override {
        if (isActive())
            activity->listen(false);
    }
};

void ChannelStrip::setMutedSpeechWarning(bool enabled) {
    if (enabled && !warning && fader->maximum() > 0)
        warning = new SpeechWarning(this);
    if (!warning || !warning->activity || enabled == warning->isActive())
        return;
    warning->activity->listen(enabled);
    if (enabled) {
        warning->clock.start();
        warning->lastFrame = warning->lastTick = 0;
        warning->start();
    } else {
        warning->stop();
        warning->speaking = false;
        warning->level = warning->opacity = 0;
        update();
    }
}

void ChannelStrip::hideEvent(QHideEvent *event) {
    setMutedSpeechWarning(false);
    QFrame::hideEvent(event);
}

ChannelStrip::ChannelStrip(const QString &title, bool microphone, bool selectable) {
    setObjectName("strip");
    setMinimumWidth(minimumStripWidth);
    auto column = new QVBoxLayout(this);
    column->setContentsMargins(8, 12, 8, bottom);
    column->setSpacing(0);
    header = new StripHeader(this, title, selectable);
    column->addWidget(header);
    gainSpace = new QSpacerItem(0, microphone ? 54 : 12, QSizePolicy::Minimum, QSizePolicy::Fixed);
    column->addSpacerItem(gainSpace);
    fader = new MeterFader(microphone);
    column->addWidget(fader, 1);
}

void ChannelStrip::setSpectrumMode(bool enabled) {
    if (enabled == fader->spectrumMode()) return;
    fader->spectrumEnabled = enabled;
    fader->spectrum = {};
    fader->setMouseTracking(enabled);
    fader->setCursor(Qt::SizeVerCursor);
    // In spectrum mode all strips share the same gain row above the track.
    if (fader->maximum() > 0) {
        gainSpace->changeSize(0, enabled ? 12 : 54, QSizePolicy::Minimum, QSizePolicy::Fixed);
        layout()->invalidate();
    }
    refreshTheme();
}

void ChannelStrip::setCompact(bool enabled, int commonWidth, int playbackControls) {
    if (compact == enabled && bankWidth == commonWidth && controlCount == playbackControls) return;
    compact = enabled;
    bankWidth = commonWidth;
    controlCount = playbackControls;
    arrangeButtons();
    header->update();
}

QPushButton *ChannelStrip::addMute(const QString &text, int output) {
    auto button = new MuteButton(text, this);
    buttons[output < 0 ? 2 : output == 2 ? 3 : output] = button;
    arrangeButtons();
    return button;
}

void ChannelStrip::resizeEvent(QResizeEvent *event) {
    QFrame::resizeEvent(event);
    arrangeButtons();
}

void ChannelStrip::arrangeButtons() {
    // All strips use the smallest width in the bank, including the single Mic/output keys.
    const int w = std::max(minimumStripWidth, bankWidth ? bankWidth : width());
    const int rowSide = std::min(36, (w - 8 - (controlCount - 1)) / controlCount);
    const bool grid = compact && rowSide < 26;
    // Leave 21 px for each corner screw. Raise the panel before the keys get too small.
    constexpr int minimumGridSide = 31;
    const int betweenScrews = (w - 2 * 21 - 1) / 2;
    const bool raised = grid && betweenScrews < minimumGridSide;
    const int side = grid ? std::clamp(betweenScrews, minimumGridSide, 36) : rowSide;
    const int panelHeight = !compact ? 49 : grid ? 2 * side + 1 : side;
    const int panelWidth = !compact ? width() - 16 : grid ? panelHeight : (side + 1) * controlCount - 1;
    const int gap = grid && !raised ? 11 : 26;
    // Tighten the space below the readings so even a raised grid fits the normal footer.
    const int readoutHeight = raised ? 52 : compact ? 60 : 66;
    bottom = gap + panelHeight + readoutHeight;
    const int margin = compact ? 4 : 8;
    layout()->setContentsMargins(margin, 12, margin, bottom);
    buttonPanel = QRect((width() - panelWidth) / 2, height() - gap - panelHeight, panelWidth, panelHeight);
    if (!buttons[0]) {
        if (buttons[2]) buttons[2]->setGeometry(buttonPanel);
    } else {
        const std::array order = compact ? std::array{0, 1, 2, 3} : std::array{2, 0, 1, 3};
        int column = 0;
        for (int slot : order) {
            auto *button = buttons[slot];
            if (!button) continue;
            QRect key;
            if (grid) {
                key = QRect(slot % 2 * (side + 1), slot / 2 * (side + 1), side, side);
            } else {
                const int spacing = compact ? 1 : 3;
                const int pitch = panelWidth + spacing;
                const int x = column * pitch / controlCount;
                const int end = ++column * pitch / controlCount;
                key = QRect(x, 0, end - x - spacing, panelHeight);
            }
            button->setGeometry(key.translated(buttonPanel.topLeft()));
        }
    }
    surface = {};
    update();
}

void ChannelStrip::refreshTheme() {
    surface = {};
    fader->refreshTheme();
    update();
}

void ChannelStrip::setKeyboardSelected(bool selected) {
    keyboardSelected = selected;
    header->setAccessibleDescription(selected ? QStringLiteral("Selected channel") : QString());
    update();
}

void MeterFader::refreshTheme() {
    scale = {};
    litScale = {};
    raster = {};
    update();
}

void ChannelStrip::setGain(const QString &value) {
    if (value == gain)
        return;
    gain = value;
    fader->setToolTip("Gain  " + value + "\nDouble-click to reset to 0 dB");
    if (fader->isSliderDown())
        QToolTip::showText(
            fader->mapToGlobal(QPoint(fader->width() - 12, fader->mapFromGlobal(QCursor::pos()).y())),
            value, fader);
    if (fader->spectrumMode()) {
        update(0, 69, width(), 24);
        if (value == "Offline" || value == "—") fader->showSpectrum({});
    }
    if (fader->maximum() > 0 && !fader->spectrumMode())
        update(6, 69, width() - 12, 41);
    else
        update(6, height() - bottom + 2, width() - 12, 55);
}

void ChannelStrip::setReadings(const Peaks &peaks) {
    auto db = [](float v) { return v <= -60 ? QString("−∞") : QString::number(v, 'f', 1); };
    QStringList next{db(peaks.level[0]), db(peaks.level[1])};
    if (next == readings)
        return;
    readings = next;
    update(1, height() - bottom + 25, width() - 2, 31);
}

void ChannelStrip::drawPanel(QPainter &p) const {
    QRectF r = QRectF(rect()).adjusted(1, 1, -1, -4);
    bevel(p, r.translated(0, 3), 11, QColor("#080909"), Qt::black);
    bevel(p, r, 11, vertical(r, mixerTheme().panelTop, mixerTheme().panelBase),
          vertical(r, mixerTheme().edge, mixerTheme().edge.darker(200)), 1.3);
    r.adjust(2, 2, -2, -2);
    bevel(p, r, 9, Qt::NoBrush, QColor(0, 0, 0, 130));
    QImage grain(192, 192, QImage::Format_ARGB32_Premultiplied);
    QRandomGenerator rng(3487);
    for (int y = 0; y < grain.height(); y++) {
        int streak = rng.bounded(4);
        for (int x = 0; x < grain.width(); x++) {
            int v = rng.bounded(16);
            grain.setPixel(x, y,
                           v < 9 ? qRgba(0, 0, 0, v * 2)
                                 : qPremultiply(qRgba(255, 255, 255, (v - 9) / 2 + streak)));
        }
    }
    p.setPen(Qt::NoPen);
    p.setBrush(QBrush(grain));
    p.drawRoundedRect(r, 9, 9);
    const bool mic = fader->maximum() > 0 && !fader->spectrumMode();
    if (mic) {
        QRectF inset(4, 65, width() - 8, 46);
        bevel(p, inset, 3, vertical(inset, QColor(0, 0, 0, 120), QColor(0, 0, 0, 68)), QColor(0, 0, 0, 90));
        seam(p, width(), 111);
    }
    for (int x : {13, width() - 13})
        for (int y : {13, height() - 16})
            screw(p, x, y);
    if (compact) {
        const QRectF frame = QRectF(buttonPanel).adjusted(-1, -1, 1, 1);
        bevel(p, frame, 7, QColor("#060708"), vertical(frame, Qt::black, mixerTheme().edge.darker(150)));
    }
    const int inset = fader->spectrumMode() ? layout()->contentsMargins().left() : 10;
    seam(p, width(), height() - bottom, inset);
}

QRect ChannelStrip::readingRect(int side) const {
    if (compact)
        return {side * width() / 2 + 4, height() - bottom + 25, width() / 2 - 8, 27};
    // The readouts flank the unit label independently of the scale above.
    const int inset = std::clamp(width() / 5, 24, 34);
    const int x = side ? width() - inset : inset;
    return {x - 23, height() - bottom + 25, 46, 27};
}

void ChannelStrip::paintEvent(QPaintEvent *paint) {
    QPainter p(this);
    cached(p, this, surface, [&](QPainter &p) { drawPanel(p); });
    if (warning && warning->opacity > 0) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(warning->opacity);
        const auto color = mixerTheme().muted;
        const int inset = keyboardSelected ? 4 : 2;
        bevel(p, QRectF(rect()).adjusted(inset, inset, -inset, -inset - 3), 12 - inset,
              translucent(color, 52), color, 2);
        p.restore();
    }
    if (keyboardSelected) {
        p.setRenderHint(QPainter::Antialiasing);
        bevel(p, QRectF(rect()).adjusted(2, 2, -2, -5), 10, Qt::NoBrush, mixerTheme().accent, 2);
    }
    if (fader->spectrumMode()) {
        // A repaint of either transparent frequency plot also damages its parent.
        // Skip all text layout when both readouts are outside that region.
        if (paint->rect().top() >= 93 && paint->rect().bottom() < height() - bottom) return;
        const int inset = std::clamp(width() / 6, 14, 30);
        label(p, {inset, 69, width() - 2 * inset, 24}, gain, compact ? 12 : 14, QFont::DemiBold,
              mixerTheme().highContrast ? ink : mixerTheme().accent, Qt::AlignCenter,
              {"-60.0 dB", "+2.5 dB", "−∞ dB"});
        if (gain == "Offline") return;
        for (int side : {0, 1}) {
            const int x = side ? width() - inset : inset;
            label(p, {x - 7, 69, 14, 24}, side ? "R" : "L", 12, QFont::DemiBold, spectrumColor(side));
        }
    } else if (gain == "Offline" && fader->maximum() == 0) {
        label(p, {8, height() - bottom, width() - 16, 59}, "Offline", 14, QFont::Normal, QColor("#a0a1a2"));
        return;
    }
    for (int side : {0, 1}) {
        const auto r = readingRect(side);
        label(p, r.translated(0, -23), side ? "R" : "L", 14);
        label(p, r, readings[side], 16, QFont::DemiBold, fader->spectrumMode() ? spectrumColor(side) : ink,
              Qt::AlignCenter, {"-60.0"});
    }
    label(p, {0, readingRect(0).top() - (compact ? 23 : 0), width(), readingRect(0).height()}, "dB", 14);
    // Keep the gain readout at the same size when the sign or digit count changes.
    if (fader->maximum() > 0 && !fader->spectrumMode()) {
        if (compact)
            label(p, {0, 69, width(), 17}, "Gain", 12);
        else
            label(p, {17, 73, 37, 35}, "Gain", 15, QFont::Normal, ink, Qt::AlignLeft | Qt::AlignVCenter);
        label(p, compact ? QRect(5, 84, width() - 10, 25) : QRect(54, 73, width() - 67, 35),
              gain, compact ? 17 : 20, QFont::DemiBold, mixerTheme().accent,
              compact ? Qt::AlignCenter : Qt::AlignRight | Qt::AlignVCenter, {"-60.0 dB", "+2.5 dB", "−∞ dB"});
    }
}

MeterFader::MeterFader(bool microphone) : QSlider(Qt::Vertical) {
    setMinimumHeight(245);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    setRange(Gain::silence, microphone ? Gain::micTop : 0);
    setPageStep(30);
    setValue(0);
    setCursor(Qt::SizeVerCursor);
    setToolTip("Double-click to reset gain to 0 dB");
}

int MeterFader::center() const {
    if (spectrumEnabled) return width() / 2;
    return (railX(0) + railX(1) + railWidth()) / 2;
}
int MeterFader::capWidth() const {
    if (spectrumEnabled) return spectrumTrack().width();
    return std::clamp(width() / 4, 24, 40);
}
int MeterFader::railCenter(int side) const {
    return railX(side) + railWidth() / 2;
}
int MeterFader::railX(int side) const {
    // Reserve the scale outside the stereo pair, even on icon-only strips.
    if (side == 0)
        return std::clamp(width() / 4 + 5, 26, 32);
    return width() - railWidth() - std::clamp((width() - 66) / 4, 5, 12);
}
int MeterFader::railWidth() const {
    // Only compact strips reach this range. Share the space left after the scale,
    // outer margin, 24 px cap and 5 px clearance on each side of the cap.
    if (width() < 86)
        return std::clamp((width() - 26 - 5 - 24 - 10) / 2, 5, 9);
    return std::clamp(width() / 9, 9, 20);
}

// Expand the upper 36 dB for finer control. Keep room for a true off position.
int MeterFader::tickY(int value) const {
    int top = railTop + (maximum() > 0 ? 27 : 0);
    if (value > 0 && maximum() > 0)
        return top - qRound(27. * value / maximum());
    // In spectrum mode the cap stops flush with the readout divider.
    // Peak meters reserve room for the widest cap on the shared HDR rail.
    const int stop = height() - (spectrumEnabled ? spectrumCapHeight / 2 : maxCapHeight / 2 + 5);
    int span = stop - top - 12;
    double steps = value >= -360 ? -value / 60. : 6 + (-value - 360) / 120.;
    if (value == minimum())
        return stop;
    return top + qRound(span * steps / 8);
}

int MeterFader::valueAt(int y) const {
    int top = tickY(0);
    if (y <= top)
        return maximum() ? std::min(maximum(), qRound((top - y) * maximum() / 27.)) : 0;
    if (y >= tickY(-600) + 6)
        return minimum();
    double steps = 8. * (y - top) / (tickY(-600) - top);
    return std::max(-600, qRound(10 * scaleDb(steps)));
}

int MeterFader::segments() const {
    // Eight equal spaces between the printed marks from −60 to 0 dB.
    // Center a segment on each mark, aiming for a 10 px LED pitch.
    const int span = tickY(-600) - tickY(0);
    return 1 + 8 * std::max(2, qRound(span / 80.));
}

QRect MeterFader::segment(int side, int row) const {
    const int intervals = segments() - 1;
    const int span = tickY(-600) - tickY(0);
    const double pitch = double(span) / intervals;
    const int y = tickY(0) + qRound(double(intervals - row) * span / intervals);
    const int h = std::max(5, qRound(pitch) - 3);
    return {railX(side), y - (h - 1) / 2, railWidth(), h};
}

QColor MeterFader::segmentColor(int row) const {
    const int intervals = segments() - 1;
    return mixerTheme().meter(scaleDb(8. * (intervals - row) / intervals));
}

int MeterFader::meterRow(float db) const {
    // Empty rail and marker rectangles also retire the matching HDR overlays.
    if (spectrumEnabled || !(db > -60))
        return -1;
    // Positive microphone gain is extra fader travel, not extra dBFS.
    const int y = tickY(qRound(10 * std::min(0.f, db)));
    const int low = tickY(-600);
    return qRound(double(low - y) * (segments() - 1) / (low - tickY(0)));
}

QRect MeterFader::litRail(int side) const {
    const int row = meterRow(levels[side]);
    return row < 0 ? QRect() : segment(side, 0).united(segment(side, row));
}

QRect MeterFader::capLight() const {
    const int w = capWidth();
    return {center() - w / 2, tickY(value()) - 2, w, 4};
}

QRect MeterFader::peakMark(int side) const {
    const int row = meterRow(peaks[side]);
    if (row < 0)
        return {};
    QRect mark = segment(side, row);
    const auto center = mark.center();
    mark.setHeight(std::max(3, mark.height() / 2));
    mark.moveCenter(center);
    return mark;
}

void MeterFader::drawTrack(QPainter &p) const {
    const int length = height() - railTop - railBottom;
    const QRectF track = spectrumEnabled ? QRectF(spectrumTrack())
                                        : QRectF(center() - 9, railTop - 11, 18, length + 20);
    QLinearGradient inside(track.topLeft(), track.topRight());
    inside.setColorAt(0, QColor("#242525"));
    inside.setColorAt(.23, Qt::black);
    inside.setColorAt(.75, QColor("#060607"));
    inside.setColorAt(1, QColor("#383939"));
    const auto border = vertical(track, QColor("#0b0c0c"), QColor("#9d9d9d"));
    if (spectrumEnabled) {
        p.fillRect(track, border);
        // The strip divider is also the bottom edge of the track.
        p.fillRect(track.adjusted(2, 2, -2, 0), inside);
        return;
    }
    bevel(p, track, 9, inside, border, 1.6);
    bevel(p, track.adjusted(2, 2, -2, -2), 7, Qt::NoBrush, Qt::black);
}

QRect MeterFader::spectrumTrack() const {
    // Give the track the odd pixel so both plots can reuse the same raster.
    const int plotWidth = std::max(0, (width() - 20) / 2);
    const int top = railTop - spectrumCapHeight / 2;
    return {plotWidth, top, width() - 2 * plotWidth, height() - top};
}

QRect MeterFader::spectrumRect(int side) const {
    const auto track = spectrumTrack();
    return {side ? track.right() + 1 : 0, track.top(), track.left(), track.height()};
}

void MeterFader::drawScale(QPainter &p) const {
    if (spectrumEnabled) {
        const QRect r = spectrumRect(0).united(spectrumRect(1));
        p.fillRect(r, mixerTheme().panelBase.darker(145));
        for (int hz : {50, 100, 200, 500, 1000, 2000, 5000, 10000}) {
            const int y = r.bottom() - qRound((r.height() - 1) * std::log10(hz / 20.) / 3);
            p.fillRect(r.x(), y, r.width(), 1, translucent(ink, 22));
        }
        return;
    }
    drawTrack(p);
    int x = center();
    // Label each column directly. The unit belongs over the tick values,
    // leaving the center clear for the fader cap at maximum gain.
    const int labelWidth = railX(0) - 7;
    const QColor legend = mixerTheme().highContrast ? ink : QColor("#c3c2c9");
    label(p, {0, 6, labelWidth, 20}, "dB", 12, QFont::Medium, legend, Qt::AlignRight | Qt::AlignVCenter);
    for (int side : {0, 1}) {
        label(p, {railCenter(side) - 8, 6, 16, 20}, side ? "R" : "L", 12, QFont::Medium, legend);
        const QRectF well = segment(side, 0).united(segment(side, segments() - 1)).adjusted(-4, -5, 4, 5);
        bevel(p, well, 5, QColor("#090b0b"), vertical(well, Qt::black, QColor("#676b6b")), 1.6);
        for (int i = 0; i < segments(); i++) {
            QRectF r = segment(side, i);
            bevel(p, r, 1, vertical(r, QColor("#101213"), QColor("#191b1c")), Qt::black, .6);
        }
    }
    for (int v : {25, 0, -60, -120, -180, -240, -300, -360, -480, -600}) {
        if (v > maximum())
            continue;
        int y = tickY(v);
        // The microphone boost is above the meter and can use the extra width.
        const int end = v > 0 ? std::max(labelWidth, 28) : labelWidth;
        QColor c = v > 0 ? mixerTheme().accent : QColor("#dfe1e1");
        label(p, {0, y - 11, end, 22}, v > 0 ? "+2.5" : QString::number(v / 10), 14, QFont::Normal, c,
              Qt::AlignRight | Qt::AlignVCenter, {"-60"});
        p.setPen(QPen(v == 0 ? mixerTheme().accent : c, v == 0 ? 1.6 : 1));
        const int tick = std::max(12, railX(1) - x - 6);
        p.drawLine(x - tick, y, x - 11, y);
        p.drawLine(x + 11, y, x + tick, y);
    }
    if (maximum() > 0)
        p.fillRect(x + 10, tickY(maximum()), 2, tickY(0) - tickY(maximum()), mixerTheme().accent);
}

void MeterFader::drawCap(QPainter &p) const {
    p.save();
    const QPoint origin(center(), tickY(value()));
    p.translate(origin);
    if (!isEnabled())
        p.setOpacity(.55);
    const auto light = capLight().translated(-origin);
    const int w = light.width(), h = capHeight();
    const QRectF r(spectrumEnabled ? light.left() : -w / 2., -h / 2., w, h);
    const int radius = spectrumEnabled ? 0 : 7, faceRadius = spectrumEnabled ? 0 : 6;
    for (int i = 8; i >= 1; i--)
        bevel(p, r.adjusted(-i, -i, i, i).translated(1, 6), radius + i, QColor(0, 0, 0, 32), Qt::transparent);
    QLinearGradient metal = vertical(r, QColor("#ece9df"), QColor("#292724"));
    metal.setColorAt(.06, QColor("#fffdf3"));
    metal.setColorAt(.19, QColor("#959084"));
    metal.setColorAt(.44, QColor("#4b4945"));
    metal.setColorAt(.6, QColor("#ccc8bf"));
    metal.setColorAt(.84, QColor("#908c85"));
    metal.setColorAt(.9, QColor("#474541"));
    bevel(p, r, radius, metal, QColor("#10100f"));
    QLinearGradient sheen(r.topLeft(), r.topRight());
    sheen.setColorAt(0, QColor(0, 0, 0, 160));
    sheen.setColorAt(.13, QColor(255, 255, 255, 120));
    sheen.setColorAt(.3, QColor(0, 0, 0, 24));
    sheen.setColorAt(.72, QColor(255, 255, 248, 75));
    sheen.setColorAt(1, QColor(0, 0, 0, 155));
    const auto face = r.adjusted(1, 1, -1, -1);
    bevel(p, face, faceRadius, sheen, QColor(255, 255, 255, 55));
    for (int i = 5; i <= h / 2 - 5; i += 2) {
        for (int s : {-1, 1}) {
            p.fillRect(-w / 2 + 3, s * i, w - 6, 1, QColor(26, 23, 17, 220));
            p.fillRect(-w / 2 + 3, s * i + 1, w - 6, 1, QColor(255, 250, 235, 155));
        }
    }
    if (mixerTheme().capTint.alpha())
        bevel(p, face, faceRadius, mixerTheme().capTint, Qt::transparent);
    p.fillRect(light.adjusted(0, -1, 0, 1), mixerTheme().accent.darker(390));
    p.fillRect(light, mixerTheme().accent.darker(110));
    p.fillRect(light.adjusted(0, 1, 0, -1), mixerTheme().accent.lighter(125));
    if (hasFocus())
        bevel(p, spectrumEnabled ? face : r.adjusted(-1, -1, 1, 1), spectrumEnabled ? 0 : 8,
              Qt::NoBrush, mixerTheme().accent, 1.5);
    p.restore();
}

void MeterFader::drawLeds(QPainter &p) const {
    for (int side : {0, 1}) {
        for (int i = 0; i < segments(); i++) {
            QColor c = segmentColor(i);
            QRectF r = segment(side, i);
            QColor halo = c;
            halo.setAlpha(36);
            bevel(p, r.adjusted(-2, -2, 2, 2), 2, halo, Qt::transparent);
            QLinearGradient light(r.topLeft(), r.topRight());
            light.setColorAt(0, c.darker(135));
            light.setColorAt(.24, c);
            light.setColorAt(.74, c);
            light.setColorAt(1, c.darker(120));
            bevel(p, r, 1, light, c.lighter(115), .55);
        }
    }
}

void MeterFader::drawSpectrum(QPainter &p, int side) {
    const QRect rect = spectrumRect(side);
    const auto dpr = devicePixelRatioF();
    const QSize pixels = rect.size() * dpr;
    if (pixels.isEmpty()) return;
    // Reuse one transparent image for both sides. The cached grid shows through it.
    if (raster.size() != pixels || raster.devicePixelRatio() != dpr) {
        raster = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
        if (raster.isNull()) return;
        raster.setDevicePixelRatio(dpr);
    }

    const QRgb color = spectrumColor(side).rgb();
    const int opacity = mixerTheme().highContrast ? 215 : 170;
    const auto tint = [&](int alpha) {
        return qPremultiply(qRgba(qRed(color), qGreen(color), qBlue(color), alpha));
    };
    const QRgb fill = tint(opacity);
    const int w = pixels.width(), h = pixels.height();
    const auto &bins = spectrum[side];
    const int last = int(bins.size()) - 1;
    const auto extent = [w](double level) { return level > 0 ? std::min(level, 1.) * w : 0.; };
    const auto edge = [&](double position) {
        const int i = std::min(int(position), last - 1);
        return extent(bins[i] + (bins[i + 1] - bins[i]) * (position - i));
    };

    // Evaluate both edges of each physical scanline. Keep any narrow peak
    // between them, even when several frequency bins share a pixel.
    double previous = edge(0);
    const double step = double(last) / h;
    auto *data = reinterpret_cast<QRgb *>(raster.bits());
    if (!data) return;
    const auto stride = raster.bytesPerLine() / sizeof(QRgb);
    for (int y = 0; y < h; ++y) {
        const double end = (y + 1) * step;
        const double next = edge(end);
        const double low = std::min(previous, next);
        double high = std::max(previous, next);
        for (int i = int(y * step) + 1; i < end && i <= last; ++i)
            high = std::max(high, extent(bins[i]));
        previous = next;

        auto *row = data + stride * (h - 1 - y);
        const int start = int(low), stop = int(std::ceil(high));
        std::fill_n(row + (side ? 0 : w - start), start, fill);
        std::fill_n(row + (side ? stop : 0), w - stop, QRgb(0));
        // Only the sloped edge needs fractional coverage. Mirror the left side.
        for (int x = start; x < stop; ++x) {
            const double coverage = stop - start == 1 ? (low + high) * .5 - x
                : std::clamp((high - x - .5) / (high - low), 0., 1.);
            row[side ? x : w - 1 - x] = tint(qRound(opacity * coverage));
        }
    }
    p.drawImage(rect, raster);
}

void MeterFader::paintEvent(QPaintEvent *paint) {
    QPainter p(this);
    cached(p, this, scale, [&](QPainter &p) { drawScale(p); });
    // The raster already antialiases its own contour. Filtering its rectangle
    // can leave a one-pixel gap above the divider at fractional display scales.
    if (!spectrumEnabled) p.setRenderHint(QPainter::Antialiasing);
    for (int side : {0, 1}) {
        if (spectrumEnabled) {
            if (isEnabled() && paint->region().intersects(spectrumRect(side)))
                drawSpectrum(p, side);
            continue;
        }
        const QRect rail = litRail(side);
        if (!rail.isEmpty()) {
            p.save();
            p.setClipRect(rail.adjusted(-3, -2, 3, 2));
            cached(p, this, litScale, [&](QPainter &litPainter) { drawLeds(litPainter); });
            p.restore();
        }
        auto mark = peakMark(side);
        if (!mark.isEmpty()) {
            bevel(p, mark.adjusted(-2, -3, 2, 3), 3, translucent(mixerTheme().peak, 65), Qt::transparent);
            bevel(p, mark, 1, mixerTheme().peak, mixerTheme().peak.lighter(135), .7);
        }
    }
    // Keep the cap shadow out of the two independent spectrum damage regions.
    const QRect capArea = spectrumEnabled ? spectrumTrack() : QRect(center() - 30, 0, 60, height());
    if (paint->region().intersects(capArea)) {
        if (spectrumEnabled) {
            p.setClipRect(capArea);
            // Snap the track to the same physical pixels as the spectra.
            // A cached pixmap can round its origin in the other direction.
            drawTrack(p);
            p.setRenderHint(QPainter::Antialiasing);
        }
        drawCap(p);
    }
}

void MeterFader::showLevels(const Peaks &data) {
    if (levels == data.level && peaks == data.hold)
        return;
    levels = data.level;
    peaks = data.hold;
    if (spectrumEnabled) return;
    for (int side : {0, 1})
        update(railX(side) - 4, railTop - 9, railWidth() + 8, height() - railTop - railBottom + 16);
}

void MeterFader::showSpectrum(const SpectrumFrame &frame) {
    if (!spectrumEnabled) return;
    for (int side : {0, 1}) {
        if (spectrum[side] == frame[side]) continue;
        spectrum[side] = frame[side];
        update(spectrumRect(side));
    }
}

bool MeterFader::inspectFrequency(QPoint pos) {
    for (int side : {0, 1}) {
        const auto r = spectrumRect(side);
        if (!r.contains(pos)) continue;
        const double hz = 20 * std::pow(1000., double(r.bottom() - pos.y()) / (r.height() - 1));
        const auto text = hz < 1000 ? QString::number(qRound(hz)) + " Hz"
                                   : QString::number(hz / 1000, 'f', 2) + " kHz";
        QToolTip::showText(mapToGlobal(pos), text, this, r);
        return true;
    }
    return false;
}

bool MeterFader::event(QEvent *event) {
    if (spectrumEnabled && event->type() == QEvent::ToolTip && !isSliderDown() &&
        inspectFrequency(static_cast<QHelpEvent *>(event)->pos()))
        return true;
    return QSlider::event(event);
}

bool MeterFader::onFader(QPoint pos) const {
    if (spectrumEnabled) return spectrumTrack().contains(pos);
    return pos.y() >= 22 && pos.x() >= railX(0) + railWidth() && pos.x() < railX(1) &&
           std::abs(pos.x() - center()) <= capWidth() / 2 + grabMargin;
}

void MeterFader::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !onFader(e->pos())) {
        e->ignore();
        return;
    }
    pointerY = e->pos().y();
    const int target = valueAt(pointerY);
    // The off detent lies within the cap when the fader is near −60 dB.
    // A click there must still silence the channel.
    const int offset = pointerY - tickY(value());
    const bool onCap = std::abs(offset) <= capHeight() / 2 && (target != minimum() || value() == minimum());
    dragOffset = onCap ? offset : 0;
    setSliderDown(true);
    if (!onCap)
        setValue(target);
}
void MeterFader::mouseMoveEvent(QMouseEvent *e) {
    if (isSliderDown()) {
        pointerY = e->pos().y();
        setValue(valueAt(pointerY - dragOffset));
    } else if (spectrumEnabled && !e->buttons()) {
        const auto shape = inspectFrequency(e->pos()) ? Qt::CrossCursor : Qt::SizeVerCursor;
        if (cursor().shape() != shape) setCursor(shape);
    }
}
void MeterFader::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) {
        if (isSliderDown() && e->pos().y() != pointerY)
            mouseMoveEvent(e);
        setSliderDown(false);
        if (QToolTip::isVisible())
            QToolTip::hideText();
    }
}
void MeterFader::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && onFader(e->pos())) {
        setSliderDown(false);
        // An external boost can put the device above the top of the
        // output slider. An explicit reset still needs to send unity.
        if (value() == 0)
            emit valueChanged(0);
        else
            setValue(0);
    }
}
