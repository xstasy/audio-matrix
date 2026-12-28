#pragma once

#include "meter_performance.h"
#include "mixer_theme.h"
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QSlider>
#include <QSpinBox>

class MeterPerformanceControl : public QWidget {
  public:
    MeterPerformanceControl(MeterPerformance current, double displayHz, QCheckBox *spectrum, QWidget *parent = nullptr)
        : QWidget(parent), choice(current), spectra(spectrum->isChecked()) {
        auto grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(0);
        grid->setVerticalSpacing(4);
        auto heading = new QHBoxLayout;
        heading->addWidget(new QLabel("<b>Meter performance</b>"));
        heading->addStretch();
        heading->addSpacing(8);
        value->setObjectName("meterPerformanceValue");
        heading->addWidget(value);
        grid->addLayout(heading, 0, 0, 1, 5);

        slider->setObjectName("meterPerformance");
        slider->setAccessibleName("Meter performance");
        slider->setToolTip("Sets Mixer spectrum detail and the refresh target used when Display override is off.");
        slider->setRange(MeterPerformance::Low, MeterPerformance::Ultra);
        slider->setPageStep(1);
        slider->setValue(choice.level);
        grid->addWidget(slider, 1, 0, 1, 5);
        for (int i = 0; i < 5; ++i) {
            grid->setColumnStretch(i, i == 0 || i == 4 ? 1 : 2);
            grid->addWidget(labels[i], 2, i, i == 0 ? Qt::AlignLeft : i == 4 ? Qt::AlignRight : Qt::AlignCenter);
        }
        detail->setObjectName("meterPerformanceDescription");
        detail->setWordWrap(true);
        detail->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        grid->addWidget(detail, 3, 0, 1, 5);

        auto row = new QHBoxLayout;
        row->setSpacing(8);
        auto overrideDisplay = new QCheckBox("Display override");
        overrideDisplay->setObjectName("displayOverride");
        overrideDisplay->setChecked(choice.displayOverrideHz != 0);
        overrideDisplay->setToolTip("Use one rate (30–1,000 Hz) for all presets and Visualizer’s Match display. "
                                    "The slider still controls Mixer spectrum detail.");
        overrideHz->setObjectName("displayOverrideHz");
        overrideHz->setAccessibleName("Display refresh rate override");
        overrideHz->setRange(MeterPerformance::minOverrideHz, MeterPerformance::maxOverrideHz);
        overrideHz->setSuffix(" Hz");
        overrideHz->setButtonSymbols(QAbstractSpinBox::NoButtons);
        overrideHz->setAlignment(Qt::AlignCenter);
        overrideHz->setToolTip(overrideDisplay->toolTip());
        overrideHz->setEnabled(overrideDisplay->isChecked());
        overrideHz->setValue(choice.displayOverrideHz);
        row->addWidget(overrideDisplay);
        row->addWidget(overrideHz);
        row->addStretch();
        row->addWidget(detected);
        grid->addLayout(row, 4, 0, 1, 5);
        connect(overrideDisplay, &QCheckBox::toggled, this, [this](bool enabled) {
            overrideHz->setEnabled(enabled);
            choice.displayOverrideHz = enabled ? overrideHz->value() : 0;
            refresh();
        });
        connect(overrideHz, &QSpinBox::valueChanged, this, [this](int hz) {
            if (!choice.displayOverrideHz) return;
            choice.displayOverrideHz = hz;
            refresh();
        });
        connect(slider, &QSlider::valueChanged, this, [this](int level) {
            choice.level = MeterPerformance::Level(level);
            choice.fixedHz = 0;
            refresh();
        });
        connect(spectrum, &QCheckBox::toggled, this, [this](bool enabled) {
            spectra = enabled;
            refresh();
        });
        setDisplayRefreshRate(displayHz);
    }

    MeterPerformance performance() const { return choice; }
    void setDisplayRefreshRate(double hz) {
        display = MeterPerformance::displayRate(hz);
        detected->setText("Detected " + rate(display));
        if (!choice.displayOverrideHz)
            overrideHz->setValue(qRound(display));
        refresh();
    }

  private:
    MeterPerformance choice;
    bool spectra;
    double display = 60.;
    QSlider *slider = new QSlider(Qt::Horizontal);
    QLabel *value = new QLabel;
    QLabel *labels[5]{new QLabel("Low"), new QLabel("Medium"), new QLabel("High"), new QLabel("Very High"),
                      new QLabel("Ultra")};
    QLabel *detail = new QLabel;
    QSpinBox *overrideHz = new QSpinBox;
    QLabel *detected = new QLabel;

    static QString rate(double hz) {
        return QLocale(QLocale::English).toString(hz, 'g', 5) + " Hz";
    }

    void refresh() {
        const auto selected = QString("font-weight:bold;color:%1").arg(mixerTheme().accent.name());
        const bool savedRate = choice.fixedHz && !choice.displayOverrideHz;
        value->setStyleSheet(selected);
        for (int i = 0; i < 5; ++i)
            labels[i]->setStyleSheet(!savedRate && i == choice.level ? selected : QString{});
        const auto target = rate(choice.targetHz(display));
        QString explanation;
        if (choice.displayOverrideHz) {
            value->setText(labels[choice.level]->text() + " · " + target);
            explanation = "Display override keeps every preset at " + target + ".";
        } else if (savedRate) {
            value->setText("Saved · " + target);
            explanation = "Keeps your saved refresh rate until you move the slider.";
        } else {
            const bool automatic = choice.level == MeterPerformance::High;
            value->setText(labels[choice.level]->text() + " · " + (automatic ? "Match display" : target));
            switch (choice.level) {
            case MeterPerformance::Low:
                explanation = "Targets 30 Hz to save CPU. Fast changes may look less smooth.";
                break;
            case MeterPerformance::Medium:
                explanation = "Targets 60 Hz for smoother motion at a moderate CPU cost.";
                break;
            case MeterPerformance::High:
                explanation = "Matches this display (" + target + "). Faster displays can use more CPU.";
                break;
            case MeterPerformance::VeryHigh:
                explanation = "Targets twice the display rate, up to 1,000 Hz. CPU use can increase.";
                break;
            case MeterPerformance::Ultra:
                explanation = "Targets 1,000 Hz on this " + rate(display) + " display. CPU use can rise sharply.";
                break;
            }
        }
        if (!spectra && choice.displayOverrideHz)
            explanation += choice.extraBass()
                               ? "\nMixer spectra are off. Enable them to see extra bass detail."
                               : "\nMixer spectra are off. Enable them to see standard detail.";
        else if (!spectra)
            explanation += "\nMixer peak meters follow this rate. Spectrum analysis is off.";
        else if (!choice.extraBass())
            explanation += "\nMixer spectra use the same detail as the parametric EQ.";
        else
            explanation += "\nMixer spectra show more detail below 200 Hz but respond more slowly there.";
        detail->setText(explanation);
        slider->setAccessibleDescription(value->text() + ". " + explanation);
    }
};
