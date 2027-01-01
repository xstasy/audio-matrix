#pragma once

#include "mixer_theme.h"
#include "toolbar_spacing.h"
#include <QEvent>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>

class HeadsetBattery : public QLabel {
  public:
    HeadsetBattery(QWidget *tabs, int slot) : tabs(tabs), beforeOutput(slot == 0) {
        setObjectName("headsetBattery" + QString::number(slot));
        setStyleSheet("background:transparent; padding:0; margin:0; border:none");
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        hide();
        tabs->installEventFilter(this);
    }

    QSize sizeHint() const override { return minimumSize(); }

    void setReading(const QJsonObject &data, bool bothOutputs = false) {
        dual = bothOutputs;
        levels.clear();
        QStringList hints;
        const auto add = [&](Kind kind, const char *field, const QString &description) {
            const int value = data[field].toInt(-1);
            if (value < 0 || value > 100 || (kind == Dock && !value)) return;
            levels.append({kind, value, QString::number(value) + '%'});
            hints << description + ' ' + levels.last().label;
        };
        add(Left, "left", "Left earbud battery");
        add(Right, "right", "Right earbud battery");
        if (levels.isEmpty()) {
            add(Headset, "level", "Headset battery");
            if (!levels.isEmpty()) add(Dock, "dock", "Spare battery in base charger");
            if (levels.size() == 1 && data["usbPowered"].toBool()) {
                if (levels.first().value < 100) levels.first().kind = Charging;
                hints << (levels.first().kind == Charging ? "Charging over USB-C" : "Fully charged");
            }
        }
        setToolTip(hints.join('\n'));
        setAccessibleName(hints.join(", "));
        measure();
        setVisible(!levels.isEmpty());
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        if (levels.isEmpty()) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto f = readingFont();
        p.setFont(f);
        const QFontMetrics metrics(f);
        const int rowHeight = height() / (stacked ? 2 : 1);
        const auto spacing = ToolbarSpacing::forWidth(tabs->width(), dual);
        const int gap = spacing.inner;
        const int icon = stacked ? 19 : 30;
        const int side = earbuds() ? metrics.horizontalAdvance("R") + gap : 0;
        // Reserve the widest reading, but keep the visible gaps independent of digit count.
        int used = 0;
        for (const auto &level : levels)
            used += side + icon + gap + metrics.horizontalAdvance(level.label);
        if (levels.size() == 2) used += spacing.group;
        int x = beforeOutput && !stacked ? width() - used : 0;
        int y = 0;
        for (const auto &level : levels) {
            const int textWidth = metrics.horizontalAdvance(level.label);
            if (stacked) x = 0;
            const int center = y + rowHeight / 2;
            const int baseline = center + metrics.capHeight() / 2;
            p.setPen(palette().windowText().color());
            if (side) {
                p.drawText(x, baseline, level.kind == Left ? "L" : "R");
                x += side;
            }
            paintIcon(p, level, x, center, icon);
            x += icon + gap;
            p.drawText(x, baseline, level.label);
            x += textWidth + spacing.group;
            if (stacked) y += rowHeight;
        }
    }

    bool eventFilter(QObject *target, QEvent *event) override {
        if (target == tabs && event->type() == QEvent::Resize) measure();
        return QLabel::eventFilter(target, event);
    }
    void changeEvent(QEvent *event) override {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::FontChange) measure();
    }

  private:
    enum Kind { Headset, Charging, Dock, Left, Right };
    struct Reading {
        Kind kind;
        int value;
        QString label;
    };

    static void paintIcon(QPainter &p, const Reading &level, int x, int y, int size) {
        const auto &theme = mixerTheme();
        p.save();
        p.translate(x, y);
        p.scale(size / 24., size / 24.);
        p.setPen(QPen(theme.icon, 1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto fill = [&](QRectF box) {
            p.setPen(Qt::NoPen);
            p.setBrush(theme.accent);
            box.setWidth(box.width() * level.value / 100.);
            if (level.value) p.drawRoundedRect(box, 1, 1);
        };
        if (level.kind == Dock) {
            p.drawRoundedRect(QRectF(1, -5.8, 22, 11.6), 3, 3);
            p.drawEllipse(QPointF(17.4, 0), 2.9, 2.9);
            p.fillRect(QRectF(12, -1, 1, 2), theme.icon);
            fill({4, -2.5, 7.4, 5});
        } else {
            p.drawRoundedRect(QRectF(1.25, -5.75, 18.75, 11.5), 2.75, 2.75);
            p.drawLine(QPointF(22.5, -1.5), QPointF(22.5, 1.5));
            fill({3.5, -3.5, 14.25, 7});
            if (level.kind == Charging) {
                p.setPen(QPen(theme.window.background, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPolygon(QPolygonF{{11, -9}, {16, -9}, {12, -2}, {16, -2}, {6, 9}, {9, 1}, {5, 1}});
            }
        }
        p.restore();
    }

    bool earbuds() const { return levels.first().kind == Left || levels.first().kind == Right; }
    QFont readingFont() const {
        auto f = font();
        f.setPixelSize(stacked ? 12 : 21);
        f.setWeight(QFont::Medium);
        return f;
    }
    void measure() {
        if (levels.isEmpty()) { clear(); return; }
        const auto spacing = ToolbarSpacing::forWidth(tabs->width(), dual);
        stacked = levels.size() == 2 && spacing.compact;
        QStringList names;
        for (const auto &level : levels)
            names << (level.kind == Left ? "L " : level.kind == Right ? "R " : "") + level.label;
        setText(names.join(stacked ? "\n" : "  "));
        const QFontMetrics metrics(readingFont());
        const int side = earbuds() ? metrics.horizontalAdvance("R") + spacing.inner : 0;
        const int cell = side + (stacked ? 19 : 30) + spacing.inner + metrics.horizontalAdvance("100%");
        setFixedSize(levels.size() == 2 && !stacked ? cell * 2 + spacing.group : cell, stacked ? 32 : 28);
    }

    QWidget *tabs;
    const bool beforeOutput;
    QList<Reading> levels;
    bool stacked = false, dual = false;
};
