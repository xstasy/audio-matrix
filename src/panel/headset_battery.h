#pragma once

#include "mixer_theme.h"
#include "toolbar_spacing.h"
#include <QEvent>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>

class HeadsetBattery : public QLabel {
  public:
    HeadsetBattery(QWidget *tabs, int slot) : tabs(tabs) {
        setObjectName("headsetBattery" + QString::number(slot));
        setStyleSheet("background:transparent; padding:0; margin:0; border:none");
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
            levels.append({kind, value});
            hints << description + ' ' + QString::number(value) + '%';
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
        if (sideWidth) p.setFont(sideFont());
        const int rowHeight = height() / (stacked ? 2 : 1);
        for (int i = 0; i < levels.size(); ++i) {
            const auto &level = levels[i];
            const int x = stacked || i == 0 ? 0 : width() - sideWidth - iconWidth();
            const int center = rowHeight / 2 + (stacked ? i * rowHeight : 0);
            if (sideWidth) {
                p.setPen(palette().windowText().color());
                p.drawText(x, center + p.fontMetrics().capHeight() / 2, level.kind == Left ? "L" : "R");
            }
            paintIcon(p, level, x + sideWidth, center, iconWidth());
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

    int iconWidth() const { return stacked ? 19 : 30; }
    QFont sideFont() const {
        auto f = font();
        f.setPixelSize(stacked ? 12 : 21);
        f.setWeight(QFont::Medium);
        return f;
    }
    void measure() {
        if (levels.isEmpty()) return;
        const auto spacing = ToolbarSpacing::forWidth(tabs->width(), dual);
        stacked = levels.size() == 2 && spacing.compact;
        const bool earbuds = levels.first().kind == Left || levels.first().kind == Right;
        sideWidth = earbuds ? QFontMetrics(sideFont()).horizontalAdvance("R") + spacing.inner : 0;
        const int cell = sideWidth + iconWidth();
        setFixedSize(levels.size() == 2 && !stacked ? cell * 2 + spacing.group : cell, stacked ? 32 : 28);
    }

    QWidget *tabs;
    int sideWidth = 0;
    QList<Reading> levels;
    bool stacked = false, dual = false;
};
