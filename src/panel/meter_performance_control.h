#pragma once

#include "meter_performance.h"
#include "mixer_theme.h"
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QSlider>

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
        slider->setToolTip("Sets the refresh target for Mixer, Nodes, EQ and speaker rings.");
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
        connect(slider, &QSlider::valueChanged, this, [this](int level) {
            choice = {MeterPerformance::Level(level)};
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

    static QString rate(double hz) {
        return QLocale(QLocale::English).toString(hz, 'g', 5) + " Hz";
    }

    void refresh() {
        const auto selected = QString("font-weight:bold;color:%1").arg(mixerTheme().accent.name());
        value->setStyleSheet(selected);
        for (int i = 0; i < 5; ++i)
            labels[i]->setStyleSheet(!choice.fixedHz && i == choice.level ? selected : QString{});
        const auto target = rate(choice.targetHz(display));
        QString explanation;
        if (choice.fixedHz) {
            value->setText("Saved · " + target);
            explanation = "Keeps your saved refresh rate until you move the slider.";
        } else {
            value->setText(labels[choice.level]->text() + " · " +
                           (choice.level == MeterPerformance::High ? "Match display" : target));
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
        if (!spectra)
            explanation += "\nMixer peak meters follow this rate. Spectrum analysis is off.";
        else if (!choice.extraBass())
            explanation += "\nMixer spectra use the same detail as the parametric EQ.";
        else
            explanation += "\nMixer spectra show more detail below 200 Hz but respond more slowly there.";
        detail->setText(explanation);
        slider->setAccessibleDescription(value->text() + ". " + explanation);
    }
};
