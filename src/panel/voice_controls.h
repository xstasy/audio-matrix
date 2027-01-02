#pragma once
#include <QtWidgets>
#include <functional>

class FilterSettings;
namespace VoiceControls {
inline QDoubleSpinBox *number(const QString &name, double low, double high, double value, int decimals,
                              double step, const QString &suffix = {}) {
    auto *box = new QDoubleSpinBox;
    box->setAccessibleName(name);
    box->setDecimals(decimals);
    box->setRange(low, high);
    box->setSingleStep(step);
    box->setKeyboardTracking(false);
    box->setSuffix(suffix);
    box->setValue(value);
    return box;
}

// Both widgets edit the same value. The sender is blocked during programmatic
// updates so restoring a profile or reflecting an editor change never writes it.
struct Level : QWidget {
    QSlider *slider = new QSlider(Qt::Horizontal);
    QDoubleSpinBox *box;
    std::function<void(double)> changed;
    Level(const QString &name, double low, double high, double initial, const QString &unit = " dB") {
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        slider->setAccessibleName(name);
        slider->setRange(qRound(low * 10), qRound(high * 10));
        slider->setValue(qRound(initial * 10));
        slider->setMinimumWidth(70);
        box = number(name, low, high, initial, 1, .5, unit);
        row->addWidget(slider, 1);
        row->addWidget(box);
        connect(slider, &QSlider::valueChanged, this, [this](int n) { box->setValue(n / 10.0); });
        connect(box, &QDoubleSpinBox::valueChanged, this, [this](double value) {
            const QSignalBlocker guard(slider);
            slider->setValue(qRound(value * 10));
            changed(value);
        });
    }
};

using Read = std::function<QJsonObject()>;
using Write = std::function<void(const QString &, const QJsonValue &)>;
QWidget *create(const QString &voice, Read profile, Write set, std::function<int()> active, int output = -1);
QStackedWidget *chatOutputs(FilterSettings &settings);
} // namespace VoiceControls
