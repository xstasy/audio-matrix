#pragma once

#include "audio_session.h"
#include "output_devices.h"

#include <QElapsedTimer>
#include <QWidget>
#include <array>

class FilterSettings;
class PeakMeter;
class QFrame;
class QGroupBox;
class QLabel;
class QPushButton;
class QSlider;
class QTabWidget;

class MixerWidget : public QWidget {
  public:
    MixerWidget(QTabWidget *tabs, FilterSettings &settings);
    QString outputCaption(int slot) const;
    void addOutputEqGroup(QGroupBox *group);

  private:
    struct Strip {
        QString title;
        QSlider *fader = nullptr;
        QLabel *value = nullptr;
        QLabel *readout = nullptr;
        QPushButton *mute = nullptr;
        QPushButton *detail = nullptr;
        PeakMeter *peak = nullptr;
        QElapsedTimer edit;
    };

    QFrame *createStrip(QTabWidget *tabs, FilterSettings &settings, int group, int index,
                        const QString &name, const QString &title);
    void showEndpoint(int index);
    void showApplicationCounts();
    void showMeters(bool updateReadout);
    void resetMeter(int index);
    void showApplicationMenu(int index);
    bool scanOutputs();
    void updateOutputDisplays();
    void chooseOutput(int slot);
    bool isSpeaker(int slot) const;
    QString shortName(const QString &name) const;

    std::array<Strip, AudioSession::endpointCount> strips{};
    QList<QGroupBox *> eqGroups;
    std::array<QPushButton *, 2> outputButtons{};
    std::array<QLabel *, 2> outputIcons{};
    OutputDeviceClient outputClient;
    OutputDevices outputs;
    AudioSession audio;
};
