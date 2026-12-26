#pragma once

#include "audio_session.h"
#include "output_devices.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <array>
#include <optional>

class FilterSettings;
class ChannelStrip;
class QFrame;
class QPushButton;
class QTabWidget;

class MixerWidget : public QWidget {
    Q_OBJECT
  public:
    MixerWidget(QTabWidget *tabs, FilterSettings &settings);
    bool isSpeaker(int slot) const;
    void preferences();
    QWidget *createCrossfader(FilterSettings &settings);
    AudioSession *session() { return &audio; }
    QString outputName(int slot) const;
    QString outputLabel(int slot) const;
    QString outputCaption(int slot) const;
    void refreshMicrophone();
    // Bus indices follow the four Mixer strips (Game, Chat, Media, Aux).
    bool sendEnabled(int bus, int slot) const;
    bool setSendEnabled(int bus, int slot, bool enabled);
    void addOutputEqGroup(QPushButton *group);

  signals:
    void outputsChanging();
    void routingChanged();

  private:
    bool eventFilter(QObject *object, QEvent *event) override;
    void channelKeyChanged(bool pressed, bool global);
#ifdef MATRIX_KDE_SHORTCUTS
    void registerGlobalShortcuts();
#endif
    void selectNextChannel();
    void finishMicHold();
    void stepSelectedGain(int tenthsDb);

    struct Strip {
        QString title;
        QString bus;
        ChannelStrip *panel = nullptr;
        QPushButton *mute = nullptr;
        QPushButton *detail = nullptr;
        QElapsedTimer edit;
    };

    QFrame *createStrip(int group, int index, const QString &name, const QString &title);
    QPushButton *sendButton(int bus, int slot) const;
    void refreshSend(int bus, int slot);
    void updateMicrophone(bool open);
    void showEndpoint(int index);
    void showApplicationCounts();
    void showMeters(bool updateReadout);
    void resetMeter(int index);
    void showApplicationMenu(int index);
    bool scanOutputs();
    void updateOutputDisplays();
    void refreshTheme();
    void styleMixer();
    void styleCrossfader();
    void chooseOutput(int slot);
    void updateFormats();
    bool reserved[2]{};
    QString shortName(const QString &name) const;

    QTabWidget *tabs;
    FilterSettings &filters;
    std::array<std::array<QPushButton *, 3>, 4> sends{};
    std::optional<int> selectedChannel;
    QElapsedTimer channelKeyPress;
    bool channelKeyGlobal = false;
    QTimer micHold;
    std::array<Strip, AudioSession::endpointCount> strips{};
    QList<QPushButton *> eqGroups;
    std::array<QPushButton *, 2> outputButtons{};
    QWidget *crossfader = nullptr;
    std::array<QPushButton *, 2> fadeOutputs{};
    OutputDeviceClient outputClient;
    OutputDevices outputs;
    AudioSession audio;
};
