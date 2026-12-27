#pragma once

#include "mixer_theme.h"
#include <QEvent>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>

// Keep the crossfader still when the number of digits changes. At compact
// widths a pair of levels fits in the space of one normal percentage.
class HeadsetBattery : public QLabel {
  public:
    HeadsetBattery(QWidget *tabs, int slot) : tabs(tabs) {
        setObjectName("headsetBattery" + QString::number(slot));
        setAlignment(Qt::AlignCenter);
        setStyleSheet(baseStyle);
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        hide();
        tabs->installEventFilter(this);
    }
    void setReading(const QJsonObject &data) {
        levels.clear();
        charging = false;
        QStringList hints;
        const auto add = [&](const char *field, const QString &description) {
            const auto value = data[field].toInt(-1);
            if (value < 0 || value > 100) return;
            const auto percent = QString::number(value) + '%';
            levels << percent;
            hints << description + ' ' + percent;
        };
        add("left", "Left earbud battery");
        add("right", "Right earbud battery");
        if (levels.isEmpty()) {
            add("level", "Headset battery");
            if (!levels.isEmpty()) add("dock", "Spare battery in base charger");
            if (levels.size() == 1 && data["usbPowered"].toBool()) {
                charging = data["level"].toInt() < 100;
                hints << (charging ? "Charging over USB-C" : "Fully charged");
            }
        }
        setToolTip(hints.join('\n'));
        setAccessibleName(hints.join(", "));
        renderLevels();
        setVisible(!levels.isEmpty());
    }

  protected:
    void paintEvent(QPaintEvent *event) override {
        QLabel::paintEvent(event);
        if (!charging) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(mixerTheme().accent);
        const int right = contentsRect().x() + (contentsRect().width() + fontMetrics().horizontalAdvance(text())) / 2;
        const int h = qMin(16, height());
        painter.translate(right + 2, (height() - h) / 2);
        painter.scale(h / 16., h / 16.);
        painter.drawPolygon(QPolygonF{{5, 0}, {10, 0}, {6, 6}, {10, 6}, {1, 16}, {4, 9}, {0, 9}});
    }

    bool eventFilter(QObject *target, QEvent *event) override {
        if (target == tabs && event->type() == QEvent::Resize) renderLevels();
        return QLabel::eventFilter(target, event);
    }
    void changeEvent(QEvent *event) override {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::FontChange) renderLevels();
    }

  private:
    void renderLevels() {
        if (levels.isEmpty()) { clear(); return; }
        const bool stack = levels.size() == 2 && tabs->width() < 760;
        // The tab corner is only 36 pixels high. Two inherited 12 pt lines
        // would otherwise clip the second reading at the bottom of the row.
        if (stack != stacked) {
            stacked = stack;
            setStyleSheet(stacked ? baseStyle + "; font-size:11px" : baseStyle);
        }
        const auto sample = levels.size() == 2 && !stack ? "100% / 100%" : "100%";
        const auto value = levels.join(stack ? "\n" : " / ");
        const auto metrics = fontMetrics();
        const int extra = charging ? 12 : 0;
        setContentsMargins(3, 0, 3 + extra, 0);
        setFixedWidth(qMax(metrics.size(0, sample).width(), metrics.size(0, value).width()) + 8 + extra);
        setText(value);
    }
    QWidget *tabs;
    const QString baseStyle = "background:transparent; padding:0px; margin:0px; border:none";
    bool stacked = false, charging = false;
    QStringList levels;
};
