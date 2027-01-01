#include "mixer_theme.h"
#include "update_settings.h"
#include "mixer_widget.h"
#include "meter_performance_control.h"
#include "headset_battery.h"
#include "filter_settings.h"
#include "channel_strip.h"
#include "gain.h"
#include "nodes_visibility.h"
#include "channel_icons.h"
#include "output_icons.h"
#include "navigation_icons.h"
#include "controls.h"
#include "../eq.h"

#include <QtWidgets>
#include <algorithm>
#include <utility>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>

using namespace ChannelIcons;
namespace {
constexpr int firstVirtualChannel = 1;
constexpr int groupGap = 3;
constexpr int micHoldMs = 500;
constexpr int gainStep = 10; // Fader units are tenths of a decibel.

void showPlasmaOsd(const QString &method, const QVariantList &arguments) {
    if (!qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE", Qt::CaseInsensitive))
        return;
    auto message = QDBusMessage::createMethodCall("org.kde.plasmashell", "/org/kde/osdService",
                                                  "org.kde.osdService", method);
    message.setAutoStartService(false);
    message.setArguments(arguments);
    QDBusConnection::sessionBus().asyncCall(message);
}

} // namespace

static QString gainText(int position) {
    if (position == Gain::silence)
        return "−∞ dB";
    return (position > 0 ? "+" : "") + QString::number(position / 10., 'f', 1) + " dB";
}

void MixerWidget::updateHeadsets() {
    headsets.select(HeadsetRoutes::resolve(audio.hardwareCards(), outputName(0), outputName(1)));
}

void MixerWidget::showBatteries() {
    const bool both = !headsets.battery(0).isEmpty() && !headsets.battery(1).isEmpty();
    for (int slot : {0, 1}) {
        if (auto *label = batteries[slot])
            label->setReading(headsets.battery(slot), both);
    }
    if (crossfader) {
        spaceCrossfader();
        emit batteryLayoutChanged();
    }
}

ToolbarSpacing MixerWidget::toolbarSpacing() const {
    return ToolbarSpacing::forWidth(tabs->width(), !headsets.battery(0).isEmpty() && !headsets.battery(1).isEmpty());
}

void MixerWidget::spaceCrossfader() {
    const auto spacing = toolbarSpacing();
    crossfader->layout()->setSpacing(spacing.group);
    for (auto *frame : crossfader->findChildren<QFrame *>("balance", Qt::FindDirectChildrenOnly))
        frame->layout()->setSpacing(spacing.inner);
}

void MixerWidget::showMicStatus() {
    auto &strip = strips[AudioSession::microphone];
    if (!strip.mute) return;
    const auto &mic = audio.endpoint(AudioSession::microphone);
    const bool online = mic.id != AudioSession::noDevice;
    // Also enforce the physical lock on server reconnect and external unmute.
    if (online && headsets.locked() && !mic.muted)
        audio.setMuted(AudioSession::microphone, true);
    const bool muted = headsets.locked() || mic.muted;
    strip.detail->setText("Mic");
    {
        QSignalBlocker guard(strip.mute);
        strip.mute->setChecked(muted);
        strip.mute->setToolTip(headsets.locked() ? QStringLiteral("Muted on headset") :
                              (muted ? "Unmute " : "Mute ") + strip.title);
    }
    strip.panel->setMutedSpeechWarning(isVisible() && !window()->isMinimized() && online && mic.muted && !headsets.locked() &&
                                       audio.voiceMicInUse());
    emit micStatusChanged();
}

void MixerWidget::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    syncSpectra();
    showMicStatus();
}

void MixerWidget::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    syncSpectra();
    if (auto *panel = strips[AudioSession::microphone].panel) panel->setMutedSpeechWarning(false);
}

void MixerWidget::syncSpectra() {
    const bool active = spectrumMode && isVisible() && !window()->isMinimized();
    for (int i = 0; i < AudioSession::endpointCount; ++i) {
        const auto *strip = strips[i].panel;
        audio.setSpectrumEnabled(i, active && strip && !strip->isHidden());
    }
}

void MixerWidget::showEndpoint(int index) {
    auto &strip = strips[index];
    if (!strip.panel) return;
    const auto &state = audio.endpoint(index);
    const bool available = state.id != AudioSession::noDevice;
    strip.panel->fader->setEnabled(available && !(index >= outputBase() && index < outputBase() + 2 && reserved[index-outputBase()]));
    strip.mute->setEnabled(available);
    if (index == AudioSession::microphone) showMicStatus();
    if (!available) {
        strip.panel->setGain(state.offline ? "Offline" : "—");
        return;
    }
    if (strip.panel->fader->isSliderDown() || (strip.edit.isValid() && strip.edit.elapsed() <= 350))
        return;
    QSignalBlocker faderBlock(strip.panel->fader), muteBlock(strip.mute);
    int gain = Gain::position(state.volume);
    strip.panel->fader->setValue(gain);
    strip.panel->setGain(gainText(gain));
    if (index == AudioSession::microphone) return;
    if (state.muted != strip.mute->isChecked() && index) {
        if (index < outputBase()) eq::flushBus(config.buses[index-1].slot);
        else eq::flushOutput(index - outputBase());
    }
    strip.mute->setChecked(state.muted);
    strip.mute->setToolTip((state.muted ? "Unmute " : "Mute ") + strip.title);
}
void MixerWidget::showApplicationCounts() {
    for (int index = firstVirtualChannel; index < outputBase(); ++index) {
        const auto &state = audio.endpoint(index);
        if (state.offline)
            continue;
        QSet<QString> names;
        for (const auto &app : audio.applications())
            if (audio.destination(app.sink) == strips[index].bus)
                names.insert(app.name);
        strips[index].detail->setToolTip(
            strips[index].title + "\n" + QString::number(names.size()) +
            (names.size() == 1 ? " app · Assign applications" : " apps · Assign applications"));
    }
}
void MixerWidget::trackMeterVisibility(QWidget *nodes, QWidget *visualizer) {
    nodesPage = nodes;
    visualizerPage = visualizer;
    auto *handle = window()->windowHandle();
    handle->installEventFilter(this);
    connect(handle, &QWindow::visibilityChanged, this, &MixerWidget::syncMeterVisibility);
    connect(tabs, &QTabWidget::currentChanged, this, &MixerWidget::syncMeterVisibility);
    syncMeterVisibility();
}

bool MixerWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == tabs && event->type() == QEvent::Resize && crossfader &&
        crossfader->layout()->spacing() != toolbarSpacing().group) {
        spaceCrossfader();
        emit batteryLayoutChanged();
    }
    if (event->type() == QEvent::Expose && watched == window()->windowHandle())
        syncMeterVisibility();
    return QWidget::eventFilter(watched, event);
}

void MixerWidget::syncMeterVisibility() {
    const auto *handle = window()->windowHandle();
    const bool visible = handle && handle->isVisible() && handle->isExposed() && !window()->isMinimized();
    const auto *page = tabs->currentWidget();
    using View = AudioSession::MeterView;
    auto view = View::Hidden;
    if (visible && page && page != visualizerPage) {
        if (page == this) view = View::Mixer;
        else if (page == nodesPage) view = View::Nodes;
        else view = View::Editor;
    }
    audio.setMeterView(view);
}

void MixerWidget::showMeters(bool updateReadout) {
    if (!isVisible() || window()->isMinimized()) return;
    for (int index = 0; index < AudioSession::endpointCount; ++index) {
        auto &strip = strips[index];
        if (!strip.panel || strip.panel->isHidden()) continue;
        const auto &state = audio.endpoint(index);
        strip.panel->fader->showLevels(state.peaks);
        if (updateReadout && state.id != AudioSession::noDevice)
            strip.panel->setReadings(state.peaks);
    }
}
void MixerWidget::resetMeter(int index) {
    if (!strips[index].panel) return;
    strips[index].panel->fader->showLevels({});
    strips[index].panel->fader->showSpectrum({});
    strips[index].panel->setReadings({});
}
void MixerWidget::showApplicationMenu(int index) {
    revealStrip(index);
    QMenu menu(this);
    menu.addSection("Route playback to " + strips[index].title);
    if (audio.applications().isEmpty())
        menu.addAction("No playback streams")->setEnabled(false);
    for (const auto &app : audio.applications()) {
        QString from = "Other";
        for (int endpoint = 1; endpoint < AudioSession::endpointCount; ++endpoint)
            if (strips[endpoint].panel && audio.destination(app.sink) == strips[endpoint].bus)
                from = strips[endpoint].title;
        auto *action = menu.addAction(app.caption().replace("&", "&&") + "   ·   " + from);
        action->setCheckable(true);
        action->setChecked(audio.destination(app.sink) == strips[index].bus);
        connect(action, &QAction::triggered, this,
                [this, index, application = app.index] { emit manualRoute(application, index); });
    }
    auto *button = strips[index].detail;
    menu.exec(button->mapToGlobal(QPoint(0, button->height())));
}
namespace {
class BalanceSlider : public QSlider {
  public:
    BalanceSlider() : QSlider(Qt::Horizontal) {
        setRange(-100, 100);
        setFixedSize(110, 28);
        setAccessibleName("Crossfader");
        setToolTip("Double-click to restore the normal mix");
    }

  protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton)
            setValue(0);
        else
            QSlider::mouseDoubleClickEvent(event);
    }
};
} // namespace

void MixerWidget::styleCrossfader() {
    const auto &theme = mixerTheme();
    crossfader->setStyleSheet(QStringLiteral(R"(
        QFrame#balance {background:transparent;border:none}
        QPushButton {background:transparent;margin:0;padding:0;border-radius:14px}
        QPushButton:hover {background:%5}
        QPushButton:checked {background:%1;border:1px solid %2}
        QSlider {background:transparent}
        QSlider::groove:horizontal,QSlider::sub-page:horizontal {background:%4;height:4px;border-radius:2px}
        QSlider::handle:horizontal {background:%2;border:2px solid %3;width:9px;margin:-5px 0;border-radius:6px}
    )")
                                  .arg(theme.accent.darker(325).name(), theme.accent.name(),
                                       theme.icon.name(), theme.window.control.lighter(165).name(),
                                       theme.highContrast ? theme.window.hover.name() : QString("#41424b")));
}

void MixerWidget::styleMixer() {
    const auto &theme = mixerTheme();
    setStyleSheet(QStringLiteral(R"(
  QWidget#mixer, QFrame#strip, QFrame#strip QPushButton, QFrame#strip QSlider {
    background:transparent; margin:0; padding:0; border:none
  }
  QMenu{background:%2;color:white;border:1px solid %3;padding:6px}
  QMenu::item{padding:7px 20px} QMenu::item:selected{background:%1}
  )")
                      .arg(theme.accent.darker(260).name(),
                           theme.highContrast ? theme.window.control.name() : QString("#212228"),
                           theme.highContrast ? theme.edge.name() : QString("#484953")));
}

void MixerWidget::refreshTheme() {
    styleMixer();
    emit routingPendingChanged(routingPending);
    for (int i = 0; i < AudioSession::endpointCount; ++i) {
        auto &strip = strips[i];
        if (!strip.panel) continue;
        strip.panel->refreshTheme();
        if (i >= outputBase()) continue;
        strip.detail->setIcon(iconAt(i));
        strip.mute->setIcon(stripIcon(i >= firstVirtualChannel ? -1 : 0, mixerTheme().icon));
    }
    if (crossfader) {
        styleCrossfader();
        for (auto *battery : batteries) if (battery) battery->update();
        for (auto button : crossfader->findChildren<QPushButton *>())
            if (button->property("channel").isValid())
                button->setIcon(iconAt(button->property("channel").toInt()));
    }
    updateOutputDisplays();
    window()->update();
}

QWidget *MixerWidget::createCrossfader(FilterSettings &settings) {
    auto bar = new QWidget;
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    crossfader = bar;
    styleCrossfader();
    auto group = [row] {
        auto frame = new QFrame;
        frame->setObjectName("balance");
        row->addWidget(frame);
        auto layout = new QHBoxLayout(frame);
        layout->setContentsMargins(0, 0, 0, 0);
        return layout;
    };
    auto outputsRow = group();
    auto selector = new QButtonGroup(bar);
    for (int i = 0; i < 2; ++i) {
        if (!config.enabled(i)) continue;
        auto button = fadeOutputs[i] = new QPushButton;
        button->setFixedSize(30, 28);
        button->setIconSize(NavigationIcons::size);
        button->setCheckable(true);
        button->setIcon(routeIcon(outputIcon(i)));
        button->setToolTip(outputCaption(i));
        button->setAccessibleName(QString("Crossfade A%1").arg(i));
        selector->addButton(button, i);
        batteries[i] = new HeadsetBattery(tabs, i);
        if (i == 0) row->insertWidget(0, batteries[i]);
        outputsRow->addWidget(button);
        if (i == 1) row->addWidget(batteries[i]);
    }
    fadeOutputs[fadeOutput]->setChecked(true);
    auto sliderRow = group();
    showBatteries();
    auto slider = new BalanceSlider;
    std::array<QPushButton *, 2> sides{new QPushButton, new QPushButton};
    sliderRow->addWidget(sides[0]);
    sliderRow->addWidget(slider);
    sliderRow->addWidget(sides[1]);

    // Coalesce drag events before issuing PipeWire control updates.
    auto timer = new QTimer(bar);
    timer->setSingleShot(true);
    timer->setInterval(25);
    auto apply = [this, timer, slider, selector, sides, &settings] {
        timer->stop();
        fadePosition = slider->value();
        fadeOutput = selector->checkedId();
        if (!settings.crossfade(sides[0]->property("bus").toString(), sides[1]->property("bus").toString(),
                                selector->checkedId(), slider->value())) {
            slider->setValue(0);
            settings.crossfade({}, {}, 0, 0);
            QToolTip::showText(slider->mapToGlobal(QPoint()), "Could not apply crossfade", slider);
        }
    };
    connect(timer, &QTimer::timeout, bar, apply);
    connect(slider, &QSlider::valueChanged, bar, [timer] {
        if (!timer->isActive())
            timer->start();
    });
    connect(selector, &QButtonGroup::idClicked, bar, apply);
    connect(qApp, &QCoreApplication::aboutToQuit, bar, [timer, &settings] {
        timer->stop();
        settings.crossfade({}, {}, 0, 0);
    });

    for (int side = 0; side < 2; ++side) {
        auto button = sides[side];
        button->setFixedSize(30, 28);
        button->setIconSize(NavigationIcons::size);
        auto choose = [this, button, side](int index) {
            const auto title = strips[index].title;
            button->setIcon(iconAt(index));
            fadeBuses[side] = strips[index].bus;
            button->setProperty("bus", strips[index].bus);
            button->setProperty("channel", index);
            button->setToolTip(title);
            button->setAccessibleName((side ? "Right channel: " : "Left channel: ") + title);
        };
        choose(config.index(fadeBuses[side].mid(4)) + 1);
        connect(button, &QPushButton::clicked, bar, [this, button, side, sides, choose, apply] {
            QMenu menu(button);
            for (int i = 1; i < outputBase(); ++i) {
                const auto title = strips[i].title;
                if (strips[i].bus == sides[1 - side]->property("bus").toString())
                    continue;
                auto action = menu.addAction(iconAt(i), QString(title).replace("&", "&&"));
                action->setData(i);
                action->setCheckable(true);
                action->setChecked(strips[i].bus == button->property("bus").toString());
            }
            if (auto action = menu.exec(button->mapToGlobal(QPoint(0, button->height())))) {
                choose(action->data().toInt());
                apply();
            }
        });
    }
    {
        QSignalBlocker blocker(slider);
        slider->setValue(fadePosition);
    }
    auto &c = Controls::instance();
    c.addValue("crossfade.balance", "Crossfader", -100, 100, 5, [slider]{ return slider->value(); },
               [slider](int value){ slider->setValue(value); });
    c.attach(slider, "crossfade.balance");
    for (int i : {0,1}) {
        if (fadeOutputs[i])
            registerButton(fadeOutputs[i], "crossfade.a" + QString::number(i), "Crossfade A" + QString::number(i));
        registerButton(sides[i], i ? "crossfade.right" : "crossfade.left", i ? "Choose right channel" : "Choose left channel");
    }
    return bar;
}

bool MixerWidget::isSpeaker(int slot) const {
    // Preserve spatial defaults from the original numeric setting, independent of appearance.
    if (slot < 0 || slot >= outputs.selected.size())
        return false;
    static const QRegularExpression headphones("maxwell|headphone|headset",
                                               QRegularExpression::CaseInsensitiveOption);
    int choice = QSettings("LocalAudio", "Display").value(outputs.selected[slot] + "/icon").toInt();
    if (choice)
        return choice == 2;
    return !outputs.selected[slot].contains(headphones);
}
QString MixerWidget::shortName(const QString &name) const {
    if (name.startsWith(QStringLiteral("alsa_output.audio_matrix_unassigned_")))
        return QStringLiteral("Unassigned");
    auto custom = QSettings("LocalAudio", "Display").value(name + "/name").toString();
    if (!custom.isEmpty())
        return custom;
    if (name.contains("Audeze_Maxwell"))
        return "Maxwell";
    if (name.contains("__SPDIF__"))
        return "S/PDIF";
    if (name.contains("hdmi"))
        return "HDMI";
    if (name.contains("__Headphones__"))
        return "Headphones";
    if (name.contains("__Speaker__"))
        return "Speakers";
    return outputs.choices.value(name, "Offline");
}

bool MixerWidget::scanOutputs() {
    auto devices = outputClient.list();
    if (!devices)
        return false;
    if (outputs.selected != devices->selected) {
        for (int i : {0,1})
            if (config.enabled(i) && outputs.selected.value(i) != devices->selected.value(i))
                eq::flushOutput(i);
        emit outputsChanging();
    }
    outputs = std::move(*devices);
    return true;
}
QString MixerWidget::configuredOutput(int slot) const {
    return slot == 2 ? QStringLiteral("bus_stream") : outputs.selected.value(slot);
}
QString MixerWidget::outputName(int slot) const {
    return config.enabled(slot) ? configuredOutput(slot) : QString{};
}
QString MixerWidget::outputIcon(int slot) const {
    const auto device = configuredOutput(slot);
    const QSettings prefs("LocalAudio", "Display");
    return OutputIcons::resolve(device, OutputIcons::preference(prefs, device));
}
QString MixerWidget::outputLabel(int slot) const {
    return slot == 2 ? QStringLiteral("Stream") : shortName(outputName(slot));
}
QString MixerWidget::outputCaption(int slot) const {
    return "A" + QString::number(slot) + "   ·   " + outputLabel(slot).left(24);
}
void MixerWidget::addOutputEqGroup(QPushButton *group) {
    const auto output = group->property("output").toInt();
    eqGroups[output].append(group);
    group->setText(outputCaption(output));
    group->setIcon(routeIcon(outputIcon(output)));
}
void MixerWidget::updateOutputDisplays() {
    for (int slot = 0; slot < 2; ++slot) {
        if (!config.enabled(slot)) continue;
        const int index = outputBase() + slot;
        auto &strip = strips[index];
        strip.bus = outputs.selected[slot];
        if (audio.bindEndpoint(index, strip.bus.toUtf8())) {
            strip.edit.invalidate();
            showEndpoint(index);
        }

        outputButtons[slot]->setToolTip(outputCaption(slot));
    }
    refreshOutputIcons();
}
void MixerWidget::refreshOutputIcons() {
    for (int slot = 0; slot < 3; ++slot) {
        if (!config.enabled(slot)) continue;
        auto &strip = strips[outputBase() + slot];
        const auto name = outputIcon(slot);
        const auto icon = routeIcon(name);
        const auto caption = outputCaption(slot);
        strip.detail->setIcon(busIcon(name, mixerTheme().accent));
        strip.mute->setIcon(icon);
        if (slot < 2 && fadeOutputs[slot]) {
            fadeOutputs[slot]->setIcon(icon);
            fadeOutputs[slot]->setToolTip(caption);
        }
        for (const auto &bus : sends)
            if (auto route = bus[slot]) {
                route->setIcon(icon);
                route->setAccessibleDescription(caption);
            }
        for (auto *group : eqGroups[slot]) {
            group->setText(caption);
            group->setIcon(icon);
        }
    }
    emit routingChanged();
}
void MixerWidget::updateFormats() {
    const auto state = outputClient.status();
    for (int slot : {0, 1}) {
        if (!config.enabled(slot)) continue;
        const auto device = state[outputName(slot)].toObject();
        const bool direct = device["strict"].toBool();
        if (reserved[slot] != direct) {
            reserved[slot] = direct;
            audio.reserveOutput(outputBase() + slot, direct);
            showEndpoint(outputBase() + slot);
            emit routingChanged();
        }
        auto *button = outputButtons[slot];
        QStringList lines{outputCaption(slot)};
        for (auto key : {"actual", "message"}) {
            auto line = device[key].toString();
            if (!line.isEmpty()) lines << line;
        }
        button->setToolTip(lines.join('\n'));
        button->setAccessibleDescription(lines.join(", "));
        const auto title = "A" + QString::number(slot) + (direct ? " · Direct" : "");
        if (button->text() != title) button->setText(title);
    }
}

void MixerWidget::chooseOutput(int slot) {
    if (!scanOutputs()) {
        QMessageBox::warning(this, "Outputs", "Could not read the output devices.");
        return;
    }
    updateOutputDisplays();

    QMenu menu(this);
    const auto device = outputName(slot);
    const auto info = outputClient.formats(device);
    const auto status = outputClient.status()[device].toObject();
    const auto modes = info["rates"].toArray();
    const bool busy = info["busy"].toBool();
    const bool direct = info["reserved"].toBool();
    menu.addSection(outputCaption(slot));
    if (!info.isEmpty()) {
        menu.addAction(info["actual"].toString())->setEnabled(false);
        const auto message = status["message"].toString();
        if (!message.isEmpty()) menu.addAction(message)->setEnabled(false);
    }
    if (direct) {
        menu.addAction("End bit-perfect playback")->setProperty("command", QStringList{"exit",device});
    } else if (!modes.isEmpty()) {
        const int selected = info["selected"].toInt();
        auto *rates = menu.addMenu(selected ? "Sample rate · " + QString::number(selected / 1000.) + " kHz"
                                          : "Sample rate · Auto");
        auto addRate = [&](int hz, const QString &text) {
            auto *option = rates->addAction(text);
            option->setCheckable(true);
            option->setChecked(selected == hz);
            option->setProperty("command",QStringList{"set",device,QString::number(hz)});
        };
        addRate(0, "Auto · follow playback");
        for (const auto &value : modes) {
            const auto mode = value.toObject();
            addRate(mode["rate"].toInt(), mode["label"].toString() + "    " +
                    QString::number(mode["bits"].toInt()) + "-bit");
        }
        auto *players = menu.addMenu("Bit-perfect playback");
        players->setEnabled(!busy);
        for (const auto &value : info["streams"].toArray()) {
            const auto source = value.toObject();
            auto *stream = players->addAction(source["title"].toString().replace("&","&&"));
            stream->setProperty("command",QStringList{"direct",device,source["token"].toString(),info["token"].toString()});
        }
        if (players->isEmpty()) players->addAction("Start a stereo player first")->setEnabled(false);
    }
    menu.addSection("Output device");
    for (auto it = outputs.choices.cbegin(); it != outputs.choices.cend(); ++it) {
        auto *action = menu.addAction(
            it.value() + (config.a1 && it.key() == outputs.selected[1 - slot] ? "   (swap A0 and A1)" : ""));
        action->setEnabled(!busy);
        action->setData(it.key());
        action->setCheckable(true);
        action->setChecked(it.key() == outputs.selected[slot]);
    }
    auto *button = outputButtons[slot];
    auto *action = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
    if (!action) return;
    const auto command = action->property("command").toStringList();
    if (!command.isEmpty()) {
        if (command.first() == "direct") {
            if (QMessageBox::warning(this, "Bit-perfect playback",
                    "This player will use only " + outputLabel(slot) +
                    ". Other audio on this output will stop. Bypassing the mixer can increase volume. "
                    "Lower the hardware volume first. Incompatible audio will stay silent.",
                    QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok) return;
            emit outputsChanging();
        }
        const auto error = outputClient.configure(command);
        if (!error.isEmpty()) QMessageBox::warning(this, "Output format", error);
        return;
    }
    if (action->data().toString() == outputs.selected[slot])
        return;
    emit outputsChanging();
    eq::flushOutput(slot);
    if (!outputClient.select(slot, action->data().toString()))
        QMessageBox::warning(this, "Outputs",
                             "Could not switch devices. Check that the device is connected.");
    if (scanOutputs())
        updateOutputDisplays();
}

MixerWidget::MixerWidget(QTabWidget *tabs, FilterSettings &settings)
    : QWidget(tabs), tabs(tabs), filters(settings) {
    const QSettings prefs("LocalAudio", "Display");
    updateController = new Updates::Controller(this);
    tabs->installEventFilter(this);
    MixerTheme::select(prefs.value("theme", 0).toInt());
    spectrumMode = prefs.value("mixerSpectrum", false).toBool();
    audio.setMeterPerformance(MeterPerformance::load(prefs));
    outputs.selected = {"alsa_output.audio_matrix_unassigned_a0", "alsa_output.audio_matrix_unassigned_a1"};
    setObjectName("mixer");
    styleMixer();
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 12, 0, 0);
    root->setSpacing(2);
    pager = new QWidget;
    auto pages = new QHBoxLayout(pager);
    pages->setContentsMargins(0, 0, 0, 0);
    previousPage = new QPushButton("‹  Previous");
    nextPage = new QPushButton("Next  ›");
    previousPage->setAccessibleName("Previous playback channels");
    nextPage->setAccessibleName("Next playback channels");
    pageRange = new QLabel;
    pages->addStretch();
    pages->addWidget(previousPage);
    pages->addWidget(pageRange);
    pages->addWidget(nextPage);
    pages->addStretch();
    root->addWidget(pager);
    connect(previousPage, &QPushButton::clicked, this, [this] { --page; arrangeStrips(); });
    connect(nextPage, &QPushButton::clicked, this, [this] { ++page; arrangeStrips(); });
    buildStrips();
    micHold.setSingleShot(true);
    micHold.setTimerType(Qt::PreciseTimer);
    micHold.setInterval(micHoldMs);
    connect(&micHold, &QTimer::timeout, this, &MixerWidget::finishMicHold);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive && !channelKeyGlobal) {
            micHold.stop();
            channelKeyPress.invalidate();
        }
    });
    connect(&audio, &AudioSession::captureDevicesChanged, this, &MixerWidget::refreshMicrophone,
            Qt::QueuedConnection);
    connect(&audio, &AudioSession::endpointChanged, this, &MixerWidget::showEndpoint);
    connect(&audio, &AudioSession::applicationsChanged, this, &MixerWidget::showApplicationCounts);
    connect(&audio, &AudioSession::metersUpdated, this, &MixerWidget::showMeters);
    connect(&audio, &AudioSession::spectrumUpdated, this, [this](int index, const SpectrumFrame &frame) {
        if (auto *strip = strips[index].panel) strip->fader->showSpectrum(frame);
    });
    connect(&audio, &AudioSession::meterReset, this, &MixerWidget::resetMeter);
    connect(&audio, &AudioSession::hardwareCardsChanged, this, &MixerWidget::updateHeadsets);
    connect(this, &MixerWidget::routingChanged, this, &MixerWidget::updateHeadsets);
    connect(&headsets, &HeadsetMonitor::batteryChanged, this, &MixerWidget::showBatteries);
    connect(&headsets, &HeadsetMonitor::switchLost, this, &MixerWidget::showMicStatus);
    connect(&headsets, &HeadsetMonitor::switchChanged, this, [this](bool muted) {
        // A missing endpoint cannot acquire a pending unmute. A first muted
        // reading is applied by showMicStatus when the source comes online.
        if (!muted && audio.endpoint(AudioSession::microphone).muted)
            audio.setMuted(AudioSession::microphone, false);
        showMicStatus();
    });
    updateOutputDisplays();
    audio.start();
    auto *formatTimer = new QTimer(this);
    connect(formatTimer, &QTimer::timeout, this, &MixerWidget::updateFormats);
    formatTimer->start(750);
    updateFormats();
}

QPixmap MixerWidget::iconAt(int i) const {
    if (i >= outputBase()) return busIcon(outputIcon(i - outputBase()), mixerTheme().accent);
    return i > 0 ? busIcon(config.buses[i-1]) : stripIcon(0);
}

void MixerWidget::reloadLayout(const QString &removed, const QString &replacement) {
    const auto next = MatrixLayout::load();
    const auto selected = selectedChannel ? strips[*selectedChannel].bus : QString{};
    // Preserve a live crossfade through unrelated layout edits.
    if (next.index(fadeBuses[0].mid(4)) < 0 || next.index(fadeBuses[1].mid(4)) < 0 ||
        !next.enabled(fadeOutput)) {
        filters.resetCrossfade();
        fadeBuses = {"bus_game", "bus_chat"};
        fadePosition = fadeOutput = 0;
    }
    micHold.stop();
    channelKeyPress.invalidate();
    selectedChannel.reset();
    Controls::instance().resetActions();
    strips = {};
    sends = {};
    fadeOutputs = {};
    batteries = {};
    outputButtons = {};
    eqGroups = {};
    for (int i : {0,1}) audio.reserveOutput(outputBase()+i,false);
    reserved[0] = reserved[1] = false;
    crossfader = nullptr;
    config = next;
    buildStrips();
    for (int i = 1; i < outputBase() + 3; ++i)
        if (strips[i].panel && !selected.isEmpty() && strips[i].bus == selected) {
            selectedChannel = i;
            strips[i].panel->setKeyboardSelected(true);
            revealStrip(i);
        }
    updateOutputDisplays();
    updateFormats();
    emit layoutChanged(removed, replacement);
}

void MixerWidget::buildStrips() {
    scanOutputs();
    delete bank;
    bank = new QWidget;
    bank->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    auto row = stripRow = new QHBoxLayout(bank);
    row->setSizeConstraint(QLayout::SetNoConstraint);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(createStrip(0, 0, "voice_out", "Microphone"), 1);
    row->addSpacing(groupGap);
    for (int i = 0; i < config.buses.size(); ++i) {
        const auto &bus = config.buses[i];
        row->addWidget(createStrip(1, i+1, bus.endpoint(), bus.name), 1);
    }
    row->addSpacing(groupGap);
    for (int output = 0; output < 3; ++output)
        if (config.enabled(output))
            row->addWidget(createStrip(2, outputBase() + output, outputName(output),
                                       "A" + QString::number(output)), 1);
    for (int i = 0; i < AudioSession::endpointCount; ++i) {
        if (!strips[i].panel) audio.bindEndpoint(i, {});
        else showEndpoint(i);
    }
    static_cast<QVBoxLayout *>(layout())->insertWidget(0, bank, 1);
    registerButton(previousPage, "mixer.previous-page", "Previous playback channels");
    registerButton(nextPage, "mixer.next-page", "Next playback channels");
    arrangeStrips();
    auto &c = Controls::instance();
    c.addAction("routing", "Routing", [this] { openRouting(); });
    c.addAction("layout", "Channels and outputs", [this] {
        if (!QApplication::activeModalWidget()) emit editChannelsRequested(this);
    });
    c.addAction("select-channel", "Next channel or hold to mute Voice Mic",
                [this]{ channelKeyChanged(true, true); }, {}, [this]{ channelKeyChanged(false, true); });
    c.addAction("next-channel", "Next channel", [this]{ selectNextChannel(); });
    c.addAction("lower-channel-gain", "Selected channel · Volume −", [this]{ stepSelectedGain(-gainStep); });
    c.addAction("raise-channel-gain", "Selected channel · Volume +", [this]{ stepSelectedGain(gainStep); });
}

void MixerWidget::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    arrangeStrips();
}

void MixerWidget::arrangeStrips() {
    // Only playback channels change pages. Keep the mic and every enabled output in place.
    const int pinned = 2 + config.a1 + config.a2;
    const int buses = config.buses.size();
    const int available = width() - 2 * groupGap;
    const int capacity = (available + 1) / (ChannelStrip::minimumStripWidth + 1) - pinned;
    const int nextSize = std::clamp(capacity, 1, buses);
    if (nextSize != pageSize) {
        const int selected = selectedChannel.value_or(-1);
        int anchor = page > 0 && !nextPage->isEnabled() ? buses - 1 : page * pageSize;
        if (selected >= firstVirtualChannel && selected < outputBase() && !strips[selected].panel->isHidden())
            anchor = selected - firstVirtualChannel;
        pageSize = nextSize;
        page = anchor / pageSize;
    }
    const int lastPage = (buses - 1) / pageSize;
    page = std::clamp(page, 0, lastPage);
    // Fill a short last page with preceding channels so pinned controls stay put.
    const int first = std::min(page * pageSize, buses - pageSize);
    const bool compact = available + 3 < (pageSize + pinned) * (ChannelStrip::labelledStripWidth + 3);
    stripRow->setSpacing(compact ? 1 : 3);
    for (int i = 0; i < outputBase() + 3; ++i) {
        auto *strip = strips[i].panel;
        if (!strip) continue;
        const int bus = i - firstVirtualChannel;
        strip->setCompact(compact);
        strip->setVisible(bus < 0 || bus >= buses || (bus >= first && bus < first + pageSize));
    }
    previousPage->setEnabled(page > 0);
    nextPage->setEnabled(page < lastPage);
    pager->setVisible(lastPage > 0);
    if (lastPage > 0)
        pageRange->setText(QString("Channels %1–%2 of %3").arg(first + 1).arg(first + pageSize).arg(buses));
    syncSpectra();
}

void MixerWidget::revealStrip(int index) {
    if (index < firstVirtualChannel || index >= outputBase() || !strips[index].panel->isHidden()) return;
    page = (index - firstVirtualChannel) / pageSize;
    arrangeStrips();
}

void MixerWidget::channelKeyChanged(bool pressed, bool global) {
    if (pressed) {
        if (!channelKeyPress.isValid()) {
            channelKeyGlobal = global;
            channelKeyPress.start();
            micHold.start();
        }
    } else if (channelKeyPress.isValid() && channelKeyGlobal == global) {
        micHold.stop();
        if (channelKeyPress.elapsed() >= micHoldMs) {
            finishMicHold();
        } else {
            channelKeyPress.invalidate();
            selectNextChannel();
        }
    }
}

void MixerWidget::selectNextChannel() {
    int next = firstVirtualChannel;
    if (selectedChannel) {
        const int previous = *selectedChannel;
        strips[previous].panel->setKeyboardSelected(false);
        for (int i = previous + 1; i < outputBase() + 3; ++i) {
            if (strips[i].panel) { next = i; break; }
        }
    }
    selectedChannel = next;
    strips[next].panel->setKeyboardSelected(true);
    tabs->setCurrentWidget(this);
    revealStrip(next);
    if (channelKeyGlobal && !window()->isActiveWindow())
        showPlasmaOsd("showText", {QStringLiteral("audio-volume-high"),
                                   QStringLiteral("Audio Matrix · ") + strips[next].title});
}

void MixerWidget::finishMicHold() {
    channelKeyPress.invalidate();
    const auto &endpoint = audio.endpoint(AudioSession::microphone);
    const bool wasMuted = endpoint.muted;
    strips[AudioSession::microphone].mute->click();
    if (endpoint.muted != wasMuted) {
        const auto icon = endpoint.muted ? QStringLiteral("microphone-sensitivity-muted")
                                          : QStringLiteral("microphone-sensitivity-high");
        const auto text = endpoint.muted ? QStringLiteral("Voice Mic muted")
                                         : QStringLiteral("Voice Mic unmuted");
        showPlasmaOsd("showText", {icon, text});
    }
}

void MixerWidget::stepSelectedGain(int tenthsDb) {
    if (!selectedChannel)
        return;
    const int index = *selectedChannel;
    revealStrip(index);
    const auto &strip = strips[index];
    auto *fader = strip.panel->fader;
    if (!fader->isEnabled())
        return;
    const auto &endpoint = audio.endpoint(index);
    const auto previousVolume = endpoint.volume;
    fader->setValue(fader->value() + tenthsDb);
    // Plasma already shows its system volume bar when the default sink changes.
    if (index < outputBase() && endpoint.volume != previousVolume && !audio.isDefaultSink(index)) {
        const int percent = qRound(100. * endpoint.volume / PA_VOLUME_NORM);
        const auto icon = percent == 0 ? QStringLiteral("audio-volume-muted")
                                       : QStringLiteral("audio-volume-high");
        showPlasmaOsd("mediaPlayerVolumeChanged",
                      {percent, QStringLiteral("Audio Matrix · ") + strip.title, icon});
    }
}

void MixerWidget::refreshMicrophone() {
    updateMicrophone(false);
}

void MixerWidget::updateMicrophone(bool open) {
    auto *b = strips[AudioSession::microphone].detail;
    const auto helper = QCoreApplication::applicationDirPath() + "/audio-matrix-helper";
    QProcess proc;
    proc.start(helper, {"microphones"});
    if (!proc.waitForFinished(3000) || proc.exitCode()) {
        b->setToolTip("Microphone · Input offline");
        return;
    }
    auto obj = QJsonDocument::fromJson(proc.readAllStandardOutput()).object();
    auto choices = obj["devices"].toObject();
    QString key = obj["selected"].toString();
    if (open) {
        QMenu menu(b);
        for (auto k : choices.keys()) {
            auto a = menu.addAction(choices[k].toString());
            a->setData(k);
            a->setCheckable(true);
            a->setChecked(k == key);
        }
        if (choices.isEmpty())
            menu.addAction("No inputs available")->setEnabled(false);
        if (auto a = menu.exec(b->mapToGlobal(QPoint(0, b->height()))); a && a->isEnabled()) {
            auto name = a->data().toString();
            bool switched = QProcess::execute(helper, {"microphones", name}) == 0;
            if (!switched &&
                QMessageBox::question(
                    b, "Microphone",
                    "Voice Mic could not connect to this input live. Reload Audio Matrix filters "
                    "to retry? This briefly interrupts mixer audio.",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                switched = QProcess::execute(helper, {"microphones", name, "--reload"}) == 0;
                if (!switched)
                    QMessageBox::warning(
                        b, "Microphone",
                        "Could not verify the input after reload. Check the device connection.");
            }
            if (switched)
                key = name;
        }
    }
    b->setToolTip("Microphone · " + (key.isEmpty() ? QStringLiteral("Disconnected") : choices[key].toString("Offline")));
}

QPushButton *MixerWidget::sendButton(int bus, int slot) const {
    if (bus < 0 || bus >= int(sends.size()) || slot < 0 || slot >= int(sends[bus].size()))
        return nullptr;
    return sends[bus][slot];
}

bool MixerWidget::sendEnabled(int bus, int slot) const {
    const auto *button = sendButton(bus, slot);
    return button && !filters.routeMuted(button->property("path").toString());
}

void MixerWidget::refreshSend(int bus, int slot) {
    auto *button = sends[bus][slot];
    const bool enabled = sendEnabled(bus, slot);
    button->setChecked(!enabled);
    button->setToolTip((enabled ? "Mute " : "Unmute ") + strips[bus + firstVirtualChannel].title +
                       " → A" + QString::number(slot));
}

bool MixerWidget::setSendEnabled(int bus, int slot, bool enabled) {
    auto *button = sendButton(bus, slot);
    if (!button)
        return false;

    // Clicks have already toggled the button. Only the saved route switch
    // determines the prior state, independent of channel mutes and crossfades.
    const auto node = button->property("path").toString();
    const bool muted = !enabled;
    const bool wasMuted = filters.routeMuted(node);
    if (muted == wasMuted)
        return true;
    filters.setValue(node, "routeMuted", muted);
    if (!filters.sync() || !filters.apply(node)) {
        filters.setValue(node, "routeMuted", wasMuted);
        filters.sync();
        refreshSend(bus, slot);
        return false;
    }
    refreshSend(bus, slot);
    emit routingChanged();
    return true;
}

QFrame *MixerWidget::createStrip(int group, int i, const QString &name, const QString &title) {
    auto &strip = strips[i];
    audio.bindEndpoint(i, name.toUtf8());
    strip.title = title;
    strip.bus = name;
    auto card = strip.panel = new ChannelStrip(title, i == AudioSession::microphone, i != outputBase() + 2);
    card->setSpectrumMode(spectrumMode);
    auto b = strip.detail = card->header;
    b->setIcon(iconAt(i));
    b->setAccessibleName(title);
    if (group == 1) {
        b->setToolTip("Assign applications to " + title);
        connect(b, &QPushButton::clicked, this, [this, i] { showApplicationMenu(i); });
    } else if (group == 2 && i < outputBase() + 2) {
        outputButtons[i - outputBase()] = b;
        connect(b, &QPushButton::clicked, this, [this, i] { chooseOutput(i - outputBase()); });
    } else if (!i) {
        b->setText("Mic");
        refreshMicrophone();
        connect(b, &QPushButton::clicked, this, [this] { updateMicrophone(true); });
    } else {
        b->setAccessibleName("A2 Stream");
        b->setToolTip("A2 Stream");
        card->setToolTip("A2 Stream");
    }
    card->fader->setEnabled(false);
    card->fader->setAccessibleName(title + " gain");
    strip.mute = card->addMute(group == 1 ? "M" : "Mute");
    if (group != 2)
        strip.mute->setIcon(stripIcon(group == 1 ? -1 : 0, mixerTheme().icon));
    strip.mute->setToolTip("Mute " + title);
    strip.mute->setEnabled(false);
    strip.mute->setObjectName("mute");
    strip.mute->setAccessibleName("Mute " + title);
    if (group == 1) {
        strip.mute->setAccessibleName("Mute " + title + " on all outputs");
        for (int out = 0; out < 3; out++) {
            if (!config.enabled(out)) continue;
            QString dev = QString("A%1").arg(out);
            QString node = name + (out == 2 ? "_stream_in" : out ? "_spdif_in" : "_maxwell_in");
            const QString path = strip.title + " → " + dev;
            const int bus = i - firstVirtualChannel;
            auto button = sends[bus][out] = card->addMute(dev);
            button->setObjectName("route");
            button->setAccessibleName("Mute " + path);
            button->setProperty("path", node);
            button->setProperty("output", out);
            refreshSend(bus, out);
            connect(button, &QPushButton::clicked, this, [this, bus, out, path](bool muted) {
                if (!setSendEnabled(bus, out, !muted))
                    QToolTip::showText(QCursor::pos(), "Could not change " + path);
            });
        }
    }
    connect(card->fader, &QSlider::valueChanged, this, [this, i](int gain) {
        if (!audio.setVolume(i, gain))
            return;
        auto &strip = strips[i];
        strip.edit.restart();
        strip.panel->setGain(gainText(gain));
    });
    connect(strip.mute, &QPushButton::toggled, this, [this, i](bool muted) {
        if (i == AudioSession::microphone) {
            if (!muted && headsets.locked()) {
                auto *button = strips[i].mute;
                if (button->isVisible())
                    QToolTip::showText(button->mapToGlobal(button->rect().center()), "Muted on headset", button);
                else showPlasmaOsd("showText", {"microphone-sensitivity-muted", "Muted on headset"});
            } else {
                audio.setMuted(i, muted);
            }
            showMicStatus();
            return;
        }
        if (i > 0 && i < outputBase()) eq::flushBus(config.buses[i-1].slot);
        else if (i >= outputBase()) eq::flushOutput(i - outputBase());
        if (!audio.setMuted(i, muted))
            return;
        auto &strip = strips[i];
        strip.edit.restart();
        strip.mute->setToolTip((muted ? "Unmute " : "Mute ") + strip.title);
    });
    const auto prefix = group == 0 ? QString("mic") : group == 1 ? "bus." + config.buses[i - 1].id
                                                                       : "output.a" + QString::number(i - outputBase());
    const auto label = i ? title : QString("Voice Mic");
    auto &c = Controls::instance();
    registerButton(strip.mute, prefix + ".mute", "Mute " + label);
    if (group != 2 || i != outputBase() + 2)
        registerButton(b, prefix + ".menu", label + (group == 1 ? " · Applications" : " · Devices"));
    if (group == 1) {
        card->setProperty("busColor", config.buses[i - 1].color);
        for (int out = 0; out < 3; ++out) {
            if (auto *send = sendButton(i - 1, out)) {
                const auto id = prefix + ".a" + QString::number(out);
                c.addAction(id, label + " → A" + QString::number(out), [send]{ send->click(); },
                            [send]{ return !send->isChecked(); });
                c.attach(send, id);
            }
        }
    }
    auto fader = card->fader;
    c.addValue(prefix + ".gain", label, fader->minimum(), fader->maximum(), gainStep,
               [fader]{ return fader->value(); }, [fader](int gain){ if (fader->isEnabled()) fader->setValue(gain); });
    c.attach(fader, prefix + ".gain");
    return card;
}

void MixerWidget::registerButton(QPushButton *button, const QString &id, const QString &label) {
    auto &c = Controls::instance();
    c.addAction(id, label, [button]{ button->click(); }, [button]{ return button->isChecked(); });
    c.attach(button, id);
}

void MixerWidget::setRoutingWindow(QWidget *routing, QPushButton *gear) {
    routingWindow = routing;
    routing->setParent(window(), Qt::Window);
    routing->resize(QSize(1150, 720).boundedTo(screen()->availableSize() * 0.9));

    auto *badge = new QLabel(gear);
    badge->setAttribute(Qt::WA_TransparentForMouseEvents);
    badge->setAlignment(Qt::AlignCenter);
    connect(this, &MixerWidget::routingPendingChanged, gear, [gear, badge, routing](int count) {
        const QString title = count ? QString("Routing (%1 pending) · Audio Matrix").arg(count)
                                    : QString("Routing · Audio Matrix");
        routing->setWindowTitle(title);
        const QString hint = count ? QString("Settings → Routing · Pending A2 approvals (%1)").arg(count)
                                   : QString("Settings");
        gear->setToolTip(hint);
        gear->setAccessibleName(hint);
        badge->setStyleSheet(QString("background:%1;color:%2;border-radius:7px;font-size:10px;font-weight:bold")
            .arg(mixerTheme().accent.name(), mixerTheme().window.background.name()));
        badge->setText(count > 9 ? "9+" : QString::number(count));
        badge->setGeometry(gear->width() - 18, 0, 18, 15);
        badge->setVisible(count > 0);
    });
    setRoutingPending(0);
}

void MixerWidget::setRoutingPending(int count) {
    routingPending = count;
    emit routingPendingChanged(count);
}

void MixerWidget::openRouting() {
    if (!routingWindow || QApplication::activeModalWidget()) return;
    if (routingWindow->isMinimized()) routingWindow->showNormal();
    else routingWindow->show();
    routingWindow->raise();
    routingWindow->activateWindow();
}

void MixerWidget::preferences(bool focusUpdates) {
    QSettings prefs("LocalAudio", "Display");
    QDialog d(this);
    d.setWindowTitle("Settings");
    d.setMinimumWidth(530);
    auto form = new QFormLayout(&d);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(12);
    form->setContentsMargins(24, 22, 24, 22);
    auto *updates = new Updates::Settings(*updateController, &d);
    form->addRow(updates);
    auto channelsButton = new QPushButton("Channels and outputs…");
    channelsButton->setToolTip("Customize channels, enable outputs and choose output icons");
    Controls::instance().attachMenu(channelsButton, "layout");
    connect(channelsButton, &QPushButton::clicked, &d, [this, &d]{ emit editChannelsRequested(&d); });
    auto *mixerActions = new QHBoxLayout;
    mixerActions->addWidget(channelsButton, 1);
    auto *routing = new QPushButton(NavigationIcons::draw(NavigationIcons::Routing, mixerTheme().icon), {});
    routing->setToolTip("Open playback rules, live stream controls and A2 approvals");
    Controls::instance().attachMenu(routing, "routing");
    auto updateRouting = [routing](int count) {
        routing->setText(count ? QString("Routing (%1 pending)…").arg(count) : QString("Routing…"));
    };
    updateRouting(routingPending);
    connect(this, &MixerWidget::routingPendingChanged, routing, updateRouting);
    mixerActions->addWidget(routing);
    form->addRow("Mixer", mixerActions);
    auto controlsButton = new QPushButton("Hotkeys, MIDI and Stream Deck…");
    connect(controlsButton, &QPushButton::clicked, &d, [&d]{ Controls::instance().settings(&d); });
    form->addRow("Controls", controlsButton);
    auto theme = new QComboBox;
    theme->setIconSize({60, 18});
    for (const auto &palette : MixerTheme::all()) {
        QPixmap swatch(60, 18);
        QPainter p(&swatch);
        p.fillRect(0, 0, 20, 18, palette.window.background);
        p.fillRect(20, 0, 20, 18, palette.accent);
        p.fillRect(40, 0, 20, 18, palette.low);
        p.end();
        theme->addItem(QIcon(swatch), palette.name);
    }
    theme->setCurrentIndex(theme->findText(mixerTheme().name));
    form->addRow("Theme", theme);

    auto spectrum = new QCheckBox("Show spectrum analyzers in Mixer");
    spectrum->setObjectName("mixerSpectrum");
    spectrum->setChecked(spectrumMode);
    form->addRow(spectrum);

    auto *sharing = new QCheckBox("Share Aux and Media audio samples with local programs");
    sharing->setObjectName("shareVisualSamples");
    sharing->setToolTip("Programs under your account can record the audio. Beat and spectrum data are always available.");
    sharing->setChecked(prefs.value("shareVisualSamples", false).toBool());
    form->addRow(sharing);

    auto meterControl = new MeterPerformanceControl(audio.meterPerformance(), audio.displayHz(), spectrum);
    connect(&audio, &AudioSession::displayRefreshRateChanged,
            meterControl, &MeterPerformanceControl::setDisplayRefreshRate);
    form->addRow(meterControl);

    QLineEdit *names[2];
    QStringList devices;
    const int firstOutputRow = form->rowCount();
    for (int i = 0; i < 2; i++) {
        auto edit = names[i] = new QLineEdit;
        edit->setMaxLength(48);
        form->addRow(QString("A%1 output name").arg(i), edit);
    }
    // Applying a layout is independent of Save. Keep unsaved edits for unchanged devices.
    auto syncOutputRows = [&] {
        for (int i : {0, 1}) {
            form->setRowVisible(firstOutputRow + i, config.enabled(i));
            const auto key = outputs.selected.value(i);
            names[i]->setPlaceholderText(outputs.choices.value(key, key));
            if (i < devices.size() && devices[i] == key) continue;
            names[i]->setText(prefs.value(key + "/name").toString());
        }
        devices = outputs.selected;
    };
    syncOutputRows();
    connect(this, &MixerWidget::layoutChanged, &d, syncOutputRows);
    const auto hiddenCount = Nodes::hiddenNodes().size();
    auto restoreNodes = new QCheckBox(QString("Restore hidden nodes on save (%1)").arg(hiddenCount));
    restoreNodes->setObjectName("restoreHiddenNodes");
    restoreNodes->setEnabled(hiddenCount > 0);
    form->addRow("Nodes", restoreNodes);

    QSettings recovery(QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Recovery");
    auto group = new QGroupBox("Audio Recovery");
    auto layout = new QFormLayout(group);
    auto automatic = new QCheckBox("Automatic Discord recovery");
    automatic->setToolTip("Check the A2 player and routing files every 20 seconds and repair them when needed. "
                          "Also check audio services after a Discord crash.");
    auto full = new QCheckBox("Allow full audio restart if soft recovery fails");
    auto maxwell = new QCheckBox("Automatically reset unresponsive Maxwell dongles");
    maxwell->setObjectName("maxwellRecovery");
    maxwell->setToolTip("Wait for calls, recordings and screen shares to end before resetting the dongle. "
                        "USB audio will briefly drop out.");
    automatic->setChecked(recovery.value("automatic", true).toBool());
    full->setChecked(recovery.value("full", true).toBool());
    maxwell->setChecked(recovery.value("maxwell", true).toBool());
    layout->addRow(automatic);
    layout->addRow(full);
    layout->addRow(maxwell);
    auto status = new QLabel;
    status->setWordWrap(true);
    auto repair = new QPushButton("Recover audio services");
    repair->setToolTip("Checks A2, restarts screen-sharing portals and may interrupt audio. Uses saved settings.");
    layout->addRow("Recovery status", status);
    layout->addRow(repair);
    if (!config.a2) { automatic->setEnabled(false); automatic->setToolTip("A2 is disabled"); }
    form->addRow(group);

    auto timer = new QTimer(group);
    auto refresh = [status, repair] {
        QFile file(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                   "/audio-matrix-recovery/status");
        bool live =
            file.open(QIODevice::ReadOnly) &&
            file.fileTime(QFileDevice::FileModificationTime).secsTo(QDateTime::currentDateTime()) < 90;
        auto message = live ? QString::fromUtf8(file.readAll()) : QString("Watchdog unavailable");
        status->setText(message);
        repair->setEnabled(live && !message.endsWith("…") && !message.startsWith("Recovery cooldown"));
    };
    connect(timer, &QTimer::timeout, group, refresh);
    timer->start(1000);
    refresh();
    connect(repair, &QPushButton::clicked, group, [group, status, repair, full, &recovery] {
        if (full->isChecked() != recovery.value("full", true).toBool()) {
            QMessageBox::information(group, "Audio Recovery",
                                     "Save the restart setting before recovering.");
            return;
        }
        if (QMessageBox::question(
                group, "Audio Recovery",
                "Restart screen-sharing portals now? This can stop active shares and interrupt audio.") !=
            QMessageBox::Yes)
            return;
        repair->setEnabled(false);
        status->setText("Requesting recovery…");
        auto process = new QProcess(group);
        connect(process, &QProcess::finished, group, [group, process](int code) {
            if (code)
                QMessageBox::warning(group, "Audio Recovery", "Could not contact the recovery service.");
            process->deleteLater();
        });
        process->start("systemctl", {"--user", "reload", "audio-matrix-recovery.service"});
    });
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto quit = buttons->addButton("Quit Audio Matrix", QDialogButtonBox::DestructiveRole);
    connect(quit, &QPushButton::clicked, &d, [&d]{ d.reject(); qApp->quit(); });
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    // Leave the modal settings dialog before raising the independent window.
    // Preserve the choice to save or discard any edits already in progress.
    auto values = [&] {
        const auto rate = meterControl->performance();
        return QVariantList{theme->currentIndex(), spectrum->isChecked(), sharing->isChecked(), int(rate.level), rate.fixedHz,
                            rate.displayOverrideHz, restoreNodes->isChecked(), automatic->isChecked(),
                            full->isChecked(), maxwell->isChecked()};
    };
    const auto initial = values();
    bool routingRequested = false, restartRequested = false;
    const auto leaveSettings = [&](bool restart) {
        auto choice = QMessageBox::Discard;
        if (updates->modified() || values() != initial || names[0]->isModified() || names[1]->isModified()) {
            choice = QMessageBox::question(&d, "Settings", restart ? "Save changes before restarting Audio Matrix?"
                                                                   : "Save changes before opening Routing?",
                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
            if (choice == QMessageBox::Cancel) return;
        }
        routingRequested = !restart;
        restartRequested = restart;
        d.done(choice == QMessageBox::Save ? QDialog::Accepted : QDialog::Rejected);
    };
    connect(routing, &QPushButton::clicked, &d, [&] { leaveSettings(false); });
    connect(updates, &Updates::Settings::restartRequested, &d, [&] { leaveSettings(true); });
    if (focusUpdates) updates->focusCheck();
    const bool save = d.exec() == QDialog::Accepted;
    if (routingRequested) openRouting();
    if (restartRequested)
        QTimer::singleShot(0, updateController, &Updates::Controller::restartRequested);
    if (!save) return;
    updates->save();
    if (restoreNodes->isChecked())
        Nodes::resetHiddenNodes();
    for (int i = 0; i < 2; i++) {
        if (!config.enabled(i)) continue;
        prefs.setValue(devices[i] + "/name", names[i]->text().trimmed());
    }
    recovery.setValue("automatic", automatic->isChecked());
    recovery.setValue("full", full->isChecked());
    recovery.setValue("maxwell", maxwell->isChecked());
    prefs.setValue("theme", theme->currentIndex());
    prefs.setValue("mixerSpectrum", spectrum->isChecked());
    prefs.setValue("shareVisualSamples", sharing->isChecked());
    emit audio.sampleSharingChanged(sharing->isChecked());
    const auto performance = meterControl->performance();
    performance.save(prefs);
    prefs.sync();
    MixerTheme::select(theme->currentIndex());
    audio.setMeterPerformance(performance);
    if (spectrumMode != spectrum->isChecked()) {
        spectrumMode = spectrum->isChecked();
        for (auto &strip : strips)
            if (strip.panel) strip.panel->setSpectrumMode(spectrumMode);
        syncSpectra();
    }
    refreshTheme();
}
