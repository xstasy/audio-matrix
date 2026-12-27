#pragma once

#include <QEvent>
#include <QJsonObject>
#include <QLabel>

// Keep the crossfader still when the number of digits changes. At compact
// widths both earbud levels fit in the space of one normal percentage.
class HeadsetBattery : public QLabel {
  public:
    HeadsetBattery(QWidget *tabs, int slot) : tabs(tabs) {
        setObjectName("headsetBattery" + QString::number(slot));
        setAlignment(Qt::AlignCenter);
        setStyleSheet(baseStyle);
        setContentsMargins(3, 0, 3, 0);
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        hide();
        tabs->installEventFilter(this);
    }
    void setReading(const QJsonObject &data) {
        auto percent = [&](const char *field) {
            const auto value = data[field].toInt(-1);
            return value < 0 || value > 100 ? QString{} : QString::number(value) + '%';
        };
        auto left = percent("left"), right = percent("right");
        levels.clear();
        QString hint;
        if (!left.isEmpty() || !right.isEmpty()) {
            if (!left.isEmpty()) levels << left;
            if (!right.isEmpty()) levels << right;
            hint = levels.size() == 2 ? "Left / right earbud battery" :
                   !left.isEmpty() ? "Left earbud battery" : "Right earbud battery";
        } else if (const auto value = percent("level"); !value.isEmpty()) {
            levels << value;
            hint = "Headset battery";
        }
        setToolTip(hint);
        setAccessibleName(hint + " " + levels.join(" / "));
        renderLevels();
        setVisible(!levels.isEmpty());
    }

  protected:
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
        // would otherwise clip the right earbud at the bottom of the row.
        if (stack != stacked) {
            stacked = stack;
            setStyleSheet(stacked ? baseStyle + "; font-size:11px" : baseStyle);
        }
        const auto sample = levels.size() == 2 && !stack ? "100% / 100%" : "100%";
        setFixedWidth(fontMetrics().horizontalAdvance(sample) + 8);
        setText(levels.join(stack ? "\n" : " / "));
    }
    QWidget *tabs;
    const QString baseStyle = "background:transparent; padding:0px; margin:0px; border:none";
    bool stacked = false;
    QStringList levels;
};
