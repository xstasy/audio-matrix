#pragma once

#include "audio_session.h"
#include "crossfader_bar.h"
#include "headset_monitor.h"
#include "output_devices.h"
#include "toolbar_spacing.h"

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
class HeadsetBattery;
namespace Updates { class Controller; }

class MixerWidget : public QWidget {
    Q_OBJECT
  public:
    MixerWidget(QTabWidget *tabs, FilterSettings &settings);
    bool isSpeaker(int slot) const;
    void preferences(bool focusUpdates = false);
    Updates::Controller *updates() const { return updateController; }
    void setRoutingWindow(QWidget *routing, QPushButton *gear);
    void setRoutingPending(int count);
    CrossfaderBar *createCrossfader(FilterSettings &settings);
    ToolbarSpacing toolbarSpacing() const;
    AudioSession *session() { return &audio; }
    const AudioSession *session() const { return &audio; }
    QString configuredOutput(int slot) const;
    QString outputName(int slot) const;
    QString outputIcon(int slot) const;
    void refreshOutputIcons();
    QString outputLabel(int slot) const;
    QString outputCaption(int slot) const;
    void refreshMicrophone();
    void setWindowVisible(bool visible) { headsets.setWindowVisible(visible); }
    void trackMeterVisibility(QWidget *nodes, QWidget *visualizer);
    bool mutedOnHeadset() const { return headsets.locked(); }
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
    void routingPendingChanged(int count);
    void batteryLayoutChanged();
    void micStatusChanged();

  private:
    Updates::Controller *updateController;
    QWidget *routingWindow = nullptr;
    int routingPending = 0;
    void openRouting();
    void buildStrips();
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void updateHeadsets();
    void showBatteries();
    void spaceCrossfader();
    void showMicStatus();
    void arrangeStrips();
    void syncSpectra();
    void syncMeterVisibility();
    bool eventFilter(QObject *watched, QEvent *event) override;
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
    QWidget *nodesPage = nullptr, *visualizerPage = nullptr;
    FilterSettings &filters;
    MatrixLayout::Layout config = MatrixLayout::load();
    QWidget *bank = nullptr, *pager = nullptr;
    QHBoxLayout *stripRow = nullptr;
    QPushButton *previousPage = nullptr, *nextPage = nullptr;
    QLabel *pageRange = nullptr;
    int page = 0, pageSize = 1;
    bool spectrumMode = false;
    std::array<std::array<QPushButton *, 3>, MatrixLayout::MaxBuses> sends{};
    std::optional<int> selectedChannel;
    QElapsedTimer channelKeyPress;
    bool channelKeyGlobal = false;
    QTimer micHold;
    std::array<Strip, AudioSession::endpointCount> strips{};
    std::array<QList<QPushButton *>, 3> eqGroups;
    std::array<QPushButton *, 2> outputButtons{};
    CrossfaderBar *crossfader = nullptr;
    QStringList fadeBuses{"bus_game", "bus_chat"};
    int fadeOutput = 0, fadePosition = 0;
    std::array<QPushButton *, 2> fadeOutputs{};
    std::array<HeadsetBattery *, 2> batteries{};
    OutputDeviceClient outputClient;
    OutputDevices outputs;
    AudioSession audio;
    HeadsetMonitor headsets;
};
