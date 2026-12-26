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
class QLabel;
class QHBoxLayout;

class MixerWidget : public QWidget {
    Q_OBJECT
  public:
    MixerWidget(QTabWidget *tabs, FilterSettings &settings);
    bool isSpeaker(int slot) const;
    void preferences();
    QWidget *createCrossfader(FilterSettings &settings);
    AudioSession *session() { return &audio; }
    const AudioSession *session() const { return &audio; }
    QString outputName(int slot) const;
    QString outputLabel(int slot) const;
    QString outputCaption(int slot) const;
    void refreshMicrophone();
    const MatrixLayout::Layout &layoutConfig() const { return config; }
    int outputBase() const { return int(config.buses.size()) + 1; }
    bool isReserved(int slot) const { return slot >= 0 && slot < 2 && reserved[slot]; }
    void reloadLayout(const QString &removed = {}, const QString &replacement = {});
    void registerButton(QPushButton *button, const QString &id, const QString &label);
    // Bus indices follow strip order. Use the bus ID for saved bindings.
    bool sendEnabled(int bus, int slot) const;
    bool setSendEnabled(int bus, int slot, bool enabled);
    void addOutputEqGroup(QPushButton *group);

  signals:
    void editChannelsRequested(QWidget *parent);
    void outputsChanging();
    void layoutChanged(const QString &removed, const QString &replacement);
    void manualRoute(uint32_t application, int index);
    void routingChanged();

  private:
    void buildStrips();
    void resizeEvent(QResizeEvent *event) override;
    void arrangeStrips();
    void revealStrip(int index);
    QPixmap iconAt(int index) const;
    void channelKeyChanged(bool pressed, bool global);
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
    MatrixLayout::Layout config = MatrixLayout::load();
    QWidget *bank = nullptr, *pager = nullptr;
    QHBoxLayout *stripRow = nullptr;
    QPushButton *previousPage = nullptr, *nextPage = nullptr;
    QLabel *pageRange = nullptr;
    int page = 0, pageSize = 1;
    std::array<std::array<QPushButton *, 3>, MatrixLayout::MaxBuses> sends{};
    std::optional<int> selectedChannel;
    QElapsedTimer channelKeyPress;
    bool channelKeyGlobal = false;
    QTimer micHold;
    std::array<Strip, AudioSession::endpointCount> strips{};
    std::array<QList<QPushButton *>, 2> eqGroups;
    std::array<QPushButton *, 2> outputButtons{};
    QWidget *crossfader = nullptr;
    QStringList fadeBuses{"bus_game", "bus_chat"};
    int fadeOutput = 0, fadePosition = 0;
    std::array<QPushButton *, 2> fadeOutputs{};
    OutputDeviceClient outputClient;
    OutputDevices outputs;
    AudioSession audio;
};
