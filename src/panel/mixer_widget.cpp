#include "mixer_theme.h"
#include "mixer_widget.h"
#include "filter_settings.h"
#include "channel_strip.h"
#include "gain.h"
#include "nodes_visibility.h"

#include <QtWidgets>
#include <algorithm>
#include <utility>

#ifdef MATRIX_KDE_SHORTCUTS
#include <KGlobalAccel>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#endif

namespace {
constexpr int firstVirtualChannel = 1;
constexpr int lastVirtualChannel = 4;
constexpr int micHoldMs = 500;
constexpr int gainStep = 10; // Fader units are tenths of a decibel.

#ifdef MATRIX_KDE_SHORTCUTS
void showPlasmaOsd(const QString &method, const QVariantList &arguments) {
    auto message = QDBusMessage::createMethodCall("org.kde.plasmashell", "/org/kde/osdService",
                                                  "org.kde.osdService", method);
    message.setArguments(arguments);
    QDBusConnection::sessionBus().asyncCall(message);
}
#endif

int mixerKey(const QKeyEvent &event) {
#ifdef Q_OS_LINUX
    // The default XKB map uses touchpad symbols for the physical FK22/FK23 keys.
    if (event.key() == Qt::Key_TouchpadOn && event.nativeScanCode() == 200)
        return Qt::Key_F22;
    if (event.key() == Qt::Key_TouchpadOff && event.nativeScanCode() == 201)
        return Qt::Key_F23;
#endif
    return event.key();
}

void drawOutput(QPainter &pen, bool speaker) {
    if (speaker) {
        QPolygonF cone;
        cone << QPointF(2, 9) << QPointF(6, 9) << QPointF(12, 4) << QPointF(12, 20) << QPointF(6, 15)
             << QPointF(2, 15);
        pen.drawPolygon(cone);
        pen.drawArc(9, 6, 9, 12, -52 * 16, 104 * 16);
        pen.drawArc(4, 2, 18, 20, -46 * 16, 92 * 16);
    } else {
        pen.drawArc(3, 3, 18, 18, 0, 180 * 16);
        pen.drawRoundedRect(3, 12, 5, 8, 2, 2);
        pen.drawRoundedRect(16, 12, 5, 8, 2, 2);
    }
}
void drawStream(QPainter &pen) {
    pen.drawRoundedRect(2, 3, 20, 15, 2, 2);
    pen.drawLine(8, 21, 16, 21);
    pen.drawLine(12, 18, 12, 21);
}

QIcon routeIcon(bool speaker, bool stream = false) {
    QPixmap pix(48, 48);
    pix.fill(Qt::transparent);
    pix.setDevicePixelRatio(2);
    QPainter pen(&pix);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.setPen(QPen(mixerTheme().icon, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (stream)
        drawStream(pen);
    else
        drawOutput(pen, speaker);
    pen.end();
    return QIcon(pix);
}

QPixmap stripIcon(int index, QColor ink = mixerTheme().accent) {
    QPixmap pic(48, 48);
    pic.fill(Qt::transparent);
    pic.setDevicePixelRatio(2);
    QPainter pen(&pic);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.setPen(QPen(ink, 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int x, int y, int a, int b) { pen.drawLine(x, y, a, b); };
    auto dot = [&](int x, int y, int r) {
        pen.setBrush(ink);
        pen.drawEllipse(QPoint(x, y), r, r);
        pen.setBrush(Qt::NoBrush);
    };
    switch (index) {
    case 0:
        pen.drawRoundedRect(9, 2, 6, 12, 3, 3);
        pen.drawArc(5, 4, 14, 14, 180 * 16, 180 * 16);
        line(12, 18, 12, 22);
        break;
    case 1: {
        QPainterPath pad;
        pad.moveTo(5, 6);
        pad.cubicTo(3, 6, 0, 19, 3, 19);
        pad.lineTo(8, 15);
        pad.lineTo(16, 15);
        pad.lineTo(21, 19);
        pad.cubicTo(24, 19, 21, 6, 19, 6);
        pad.closeSubpath();
        pen.drawPath(pad);
        line(5, 11, 9, 11);
        line(7, 9, 7, 13);
        dot(16, 12, 1);
        dot(19, 9, 1);
        break;
    }
    case 2:
        pen.drawRoundedRect(3, 4, 18, 13, 3, 3);
        line(7, 17, 7, 21);
        line(7, 21, 12, 17);
        line(7, 9, 17, 9);
        line(7, 12, 14, 12);
        break;
    case 3:
        line(9, 17, 9, 5);
        line(9, 5, 19, 3);
        line(19, 3, 19, 15);
        dot(6, 17, 3);
        dot(16, 15, 3);
        break;
    case 4:
        for (int k = 0; k < 5; k++) {
            int h = std::array{3, 7, 10, 5, 2}[k];
            line(4 + k * 4, 12 - h, 4 + k * 4, 12 + h);
        }
        break;
    case -1: // Master switch, visually distinct from the individual destinations.
        pen.drawArc(QRectF(3, 3, 18, 18), 125 * 16, 290 * 16);
        line(12, 2, 12, 12);
        break;
    case 7:
        drawStream(pen);
        break;
    case 5:
    case 6:
        drawOutput(pen, index == 6);
        break;
    }
    pen.end();
    return pic;
}
} // namespace

static QString gainText(int position) {
    if (position == Gain::silence)
        return "−∞ dB";
    return (position > 0 ? "+" : "") + QString::number(position / 10., 'f', 1) + " dB";
}

void MixerWidget::showEndpoint(int index) {
    auto &strip = strips[index];
    const auto &state = audio.endpoint(index);
    const bool available = state.id != AudioSession::noDevice;
    strip.panel->fader->setEnabled(available && !(index >= 5 && index <= 6 && reserved[index-5]));
    strip.mute->setEnabled(available);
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
    strip.mute->setChecked(state.muted);
    strip.mute->setToolTip((state.muted ? "Unmute " : "Mute ") + strip.title);
}
void MixerWidget::showApplicationCounts() {
    for (int index = firstVirtualChannel; index <= lastVirtualChannel; ++index) {
        const auto &state = audio.endpoint(index);
        if (state.offline)
            continue;
        QSet<QString> names;
        for (const auto &app : audio.applications())
            if (app.sink == state.id)
                names.insert(app.name);
        strips[index].detail->setToolTip(
            QString::number(names.size()) +
            (names.size() == 1 ? " app · Assign applications" : " apps · Assign applications"));
    }
}
void MixerWidget::showMeters(bool updateReadout) {
    for (int index = 0; index < AudioSession::endpointCount; ++index) {
        auto &strip = strips[index];
        const auto &state = audio.endpoint(index);
        strip.panel->fader->showLevels(state.peaks);
        if (updateReadout && state.id != AudioSession::noDevice)
            strip.panel->setReadings(state.peaks);
    }
}
void MixerWidget::resetMeter(int index) {
    strips[index].panel->fader->showLevels({});
    strips[index].panel->setReadings({});
}
void MixerWidget::showApplicationMenu(int index) {
    QMenu menu(this);
    menu.addSection("Route playback to " + strips[index].title);
    if (audio.applications().isEmpty())
        menu.addAction("No playback streams")->setEnabled(false);
    for (const auto &app : audio.applications()) {
        QString from = "Other";
        for (int endpoint = 1; endpoint < AudioSession::endpointCount; ++endpoint)
            if (audio.endpoint(endpoint).id == app.sink)
                from = strips[endpoint].title;
        auto *action = menu.addAction(app.name + "   ·   " + from);
        action->setCheckable(true);
        action->setChecked(app.sink == audio.endpoint(index).id);
        connect(action, &QAction::triggered, this,
                [this, index, application = app.index] { audio.moveApplication(application, index); });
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
        QFrame#balance {background:transparent;border:1px solid transparent}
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
    for (int i = 0; i < AudioSession::endpointCount; ++i) {
        auto &strip = strips[i];
        strip.panel->refreshTheme();
        strip.detail->setIcon(stripIcon(i));
        const bool virtualChannel = i >= firstVirtualChannel && i <= lastVirtualChannel;
        strip.mute->setIcon(stripIcon(virtualChannel ? -1 : i, mixerTheme().icon));
    }
    for (auto route : findChildren<QPushButton *>("route"))
        if (route->property("output").toInt() == 2)
            route->setIcon(routeIcon(false, true));
    if (crossfader) {
        styleCrossfader();
        for (auto button : crossfader->findChildren<QPushButton *>())
            if (button->property("channel").isValid())
                button->setIcon(stripIcon(button->property("channel").toInt()));
    }
    updateOutputDisplays();
    window()->update();
}

QWidget *MixerWidget::createCrossfader(FilterSettings &settings) {
    auto bar = new QWidget;
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    crossfader = bar;
    styleCrossfader();
    auto group = [row] {
        auto frame = new QFrame;
        frame->setObjectName("balance");
        row->addWidget(frame);
        auto layout = new QHBoxLayout(frame);
        layout->setContentsMargins(3, 1, 3, 1);
        layout->setSpacing(1);
        return layout;
    };
    auto outputsRow = group();
    auto selector = new QButtonGroup(bar);
    for (int i = 0; i < 2; ++i) {
        auto button = fadeOutputs[i] = new QPushButton;
        button->setFixedSize(30, 28);
        button->setCheckable(true);
        button->setIcon(routeIcon(isSpeaker(i)));
        button->setToolTip(outputCaption(i));
        button->setAccessibleName(QString("Crossfade A%1").arg(i));
        selector->addButton(button, i);
        outputsRow->addWidget(button);
    }
    fadeOutputs[0]->setChecked(true);
    row->addSpacing(6);
    auto sliderRow = group();
    auto slider = new BalanceSlider;
    std::array<QPushButton *, 2> sides{new QPushButton, new QPushButton};
    sliderRow->addWidget(sides[0]);
    sliderRow->addWidget(slider);
    sliderRow->addWidget(sides[1]);

    // Coalesce drag events before issuing PipeWire control updates.
    auto timer = new QTimer(bar);
    timer->setSingleShot(true);
    timer->setInterval(25);
    auto apply = [=, &settings] {
        timer->stop();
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
        auto choose = [this, button, side](int index) {
            const auto title = strips[index].title;
            button->setIcon(stripIcon(index));
            button->setProperty("bus", strips[index].bus);
            button->setProperty("channel", index);
            button->setToolTip(title);
            button->setAccessibleName((side ? "Right channel: " : "Left channel: ") + title);
        };
        choose(side + 1);
        connect(button, &QPushButton::clicked, bar, [this, button, side, sides, choose, apply] {
            QMenu menu(button);
            for (int i = 1; i <= 4; ++i) {
                const auto title = strips[i].title;
                if (strips[i].bus == sides[1 - side]->property("bus").toString())
                    continue;
                auto action = menu.addAction(stripIcon(i), title);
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
    return bar;
}

bool MixerWidget::isSpeaker(int slot) const {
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
    if (outputs.selected != devices->selected)
        emit outputsChanging();
    outputs = std::move(*devices);
    return true;
}
QString MixerWidget::outputName(int slot) const {
    return slot == 2 ? QStringLiteral("bus_stream") : outputs.selected.value(slot);
}
QString MixerWidget::outputLabel(int slot) const {
    return slot == 2 ? QStringLiteral("Stream") : shortName(outputName(slot));
}
QString MixerWidget::outputCaption(int slot) const {
    return "A" + QString::number(slot) + "   ·   " + outputLabel(slot).left(24);
}
void MixerWidget::addOutputEqGroup(QPushButton *group) {
    eqGroups.append(group);
    updateOutputDisplays();
}
void MixerWidget::updateOutputDisplays() {
    for (int slot = 0; slot < 2; ++slot) {
        const int index = 5 + slot;
        auto &strip = strips[index];
        if (audio.bindEndpoint(index, outputs.selected[slot].toUtf8())) {
            strip.edit.invalidate();
            showEndpoint(index);
        }

        QPixmap pixmap(48, 48);
        pixmap.fill(Qt::transparent);
        pixmap.setDevicePixelRatio(2);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(mixerTheme().accent, 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        drawOutput(painter, isSpeaker(slot));
        painter.end();
        outputButtons[slot]->setIcon(pixmap);
        if (auto *button = fadeOutputs[slot]) {
            button->setIcon(routeIcon(isSpeaker(slot)));
            button->setToolTip(outputCaption(slot));
        }

        auto *button = outputButtons[slot];
        button->setToolTip(outputCaption(slot));
        auto icon = routeIcon(isSpeaker(slot));
        strip.mute->setIcon(icon);
        for (auto route : findChildren<QPushButton *>("route")) {
            if (route->property("output").toInt() != slot)
                continue;
            route->setIcon(icon);
            route->setAccessibleDescription(outputCaption(slot));
        }
        for (int group = slot; group < eqGroups.size(); group += 2) {
            eqGroups[group]->setText(outputCaption(slot));
            eqGroups[group]->setIcon(routeIcon(isSpeaker(slot)));
        }
    }
    emit routingChanged();
}
void MixerWidget::updateFormats() {
    const auto state = outputClient.status();
    for (int slot : {0, 1}) {
        const auto device = state[outputName(slot)].toObject();
        const bool direct = device["strict"].toBool();
        if (reserved[slot] != direct) {
            reserved[slot] = direct;
            audio.reserveOutput(5 + slot, direct);
            showEndpoint(5 + slot);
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
            it.value() + (it.key() == outputs.selected[1 - slot] ? "   (swap A0 and A1)" : ""));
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
    if (!outputClient.select(slot, action->data().toString()))
        QMessageBox::warning(this, "Outputs",
                             "Could not switch devices. Check that the device is connected.");
    if (scanOutputs())
        updateOutputDisplays();
}

MixerWidget::MixerWidget(QTabWidget *tabs, FilterSettings &settings)
    : QWidget(tabs), tabs(tabs), filters(settings) {
    const QSettings prefs("LocalAudio", "Display");
    MixerTheme::select(prefs.value("theme", 0).toInt());
    audio.setMeterRefreshOverride(prefs.value("meterRefreshHz", 0).toInt());
    QString hp = "usb-Audeze_LLC_Audeze_Maxwell_XBOX_Dongle_0000000000000000-00.";
    QStringList devices = {"voice_out",
                           "bus_game",
                           "bus_chat",
                           "bus_media",
                           "bus_aux",
                           "alsa_output." + hp + "analog-stereo",
                           "alsa_output.usb-Generic_USB_Audio-00.HiFi__SPDIF__sink"};
    QStringList titles = {"Microphone", "Game", "Chat", "Media", "Aux", "A0", "A1"};
    outputs.selected = devices.mid(5);
    devices << "bus_stream";
    titles << "A2";
    scanOutputs();
    devices[5] = outputs.selected[0];
    devices[6] = outputs.selected[1];
    setObjectName("mixer");
    styleMixer();
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 12, 0, 0);
    auto row = new QHBoxLayout;
    row->setSpacing(3);
    root->addLayout(row);
    for (int i = 0; i < titles.size(); ++i) {
        const int group = i == 0 ? 0 : i <= lastVirtualChannel ? 1 : 2;
        if (i == firstVirtualChannel || i == lastVirtualChannel + 1)
            row->addSpacing(5);
        row->addWidget(createStrip(group, i, devices[i], titles[i]), 1);
    }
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
    qApp->installEventFilter(this);
#ifdef MATRIX_KDE_SHORTCUTS
    registerGlobalShortcuts();
#endif
    connect(&audio, &AudioSession::endpointChanged, this, &MixerWidget::showEndpoint);
    connect(&audio, &AudioSession::applicationsChanged, this, &MixerWidget::showApplicationCounts);
    connect(&audio, &AudioSession::metersUpdated, this, &MixerWidget::showMeters);
    connect(&audio, &AudioSession::meterReset, this, &MixerWidget::resetMeter);
    updateOutputDisplays();
    audio.start();
    auto *formatTimer = new QTimer(this);
    connect(formatTimer, &QTimer::timeout, this, &MixerWidget::updateFormats);
    formatTimer->start(750);
    updateFormats();
}

#ifdef MATRIX_KDE_SHORTCUTS
void MixerWidget::registerGlobalShortcuts() {
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()->isServiceRegistered("org.kde.kglobalaccel").value())
        return;

    auto registerAction = [this](const QString &id, const QString &label, Qt::Key key) {
        auto *action = new QAction(label, this);
        action->setObjectName(id);
        action->setProperty("componentName", "audio-matrix");
        action->setProperty("componentDisplayName", "Audio Matrix");
        if (!KGlobalAccel::setGlobalShortcut(action, QKeySequence(key)) ||
            KGlobalAccel::self()->shortcut(action).isEmpty())
            qWarning() << "Audio Matrix global shortcut unavailable for" << label;
        return action;
    };
    auto *channel = registerAction("select-channel", "Select channel or hold to mute microphone", Qt::Key_F22);
    channel->setAutoRepeat(false);
    connect(KGlobalAccel::self(), &KGlobalAccel::globalShortcutActiveChanged, this,
            [this, channel](QAction *action, bool active) {
                if (action == channel)
                    channelKeyChanged(active, true);
            });
    auto *down = registerAction("lower-channel-gain", "Lower selected channel gain", Qt::Key_F23);
    auto *up = registerAction("raise-channel-gain", "Raise selected channel gain", Qt::Key_F24);
    connect(down, &QAction::triggered, this, [this] { stepSelectedGain(-gainStep); });
    connect(up, &QAction::triggered, this, [this] { stepSelectedGain(gainStep); });
}
#endif

bool MixerWidget::eventFilter(QObject *object, QEvent *event) {
    const auto type = event->type();
    if (type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease)
        return QWidget::eventFilter(object, event);

    const auto &keyEvent = *static_cast<QKeyEvent *>(event);
    const int key = mixerKey(keyEvent);
    const bool releasingChannel = key == Qt::Key_F22 && type == QEvent::KeyRelease;
    if (key < Qt::Key_F22 || key > Qt::Key_F24 || (keyEvent.modifiers() && !releasingChannel))
        return QWidget::eventFilter(object, event);

    event->accept();
    if (type == QEvent::ShortcutOverride)
        return true;

    if (key == Qt::Key_F22) {
        if (!keyEvent.isAutoRepeat())
            channelKeyChanged(type == QEvent::KeyPress, false);
    } else if (type == QEvent::KeyPress) {
        stepSelectedGain(key == Qt::Key_F23 ? -gainStep : gainStep);
    }
    return true;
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
        if (previous + 1 < AudioSession::endpointCount)
            next = previous + 1;
    }
    selectedChannel = next;
    strips[next].panel->setKeyboardSelected(true);
    tabs->setCurrentWidget(this);
#ifdef MATRIX_KDE_SHORTCUTS
    if (channelKeyGlobal && !window()->isActiveWindow())
        showPlasmaOsd("showText", {QStringLiteral("audio-volume-high"),
                                   QStringLiteral("Audio Matrix · ") + strips[next].title});
#endif
}

void MixerWidget::finishMicHold() {
    channelKeyPress.invalidate();
#ifdef MATRIX_KDE_SHORTCUTS
    const auto &endpoint = audio.endpoint(AudioSession::microphone);
    const bool wasMuted = endpoint.muted;
#endif
    strips[AudioSession::microphone].mute->click();
#ifdef MATRIX_KDE_SHORTCUTS
    if (endpoint.muted != wasMuted) {
        const auto icon = endpoint.muted ? QStringLiteral("microphone-sensitivity-muted")
                                          : QStringLiteral("microphone-sensitivity-high");
        const auto text = endpoint.muted ? QStringLiteral("Voice Mic muted")
                                         : QStringLiteral("Voice Mic unmuted");
        showPlasmaOsd("showText", {icon, text});
    }
#endif
}

void MixerWidget::stepSelectedGain(int tenthsDb) {
    if (!selectedChannel)
        return;
    const int index = *selectedChannel;
    const auto &strip = strips[index];
    auto *fader = strip.panel->fader;
    if (!fader->isEnabled())
        return;
#ifdef MATRIX_KDE_SHORTCUTS
    const auto &endpoint = audio.endpoint(index);
    const auto previousVolume = endpoint.volume;
#endif
    fader->setValue(fader->value() + tenthsDb);
#ifdef MATRIX_KDE_SHORTCUTS
    // Plasma already shows its system volume bar when the default sink changes.
    if (index <= lastVirtualChannel && endpoint.volume != previousVolume && !audio.isDefaultSink(index)) {
        const int percent = qRound(100. * endpoint.volume / PA_VOLUME_NORM);
        const auto icon = percent == 0 ? QStringLiteral("audio-volume-muted")
                                       : QStringLiteral("audio-volume-high");
        showPlasmaOsd("mediaPlayerVolumeChanged",
                      {percent, QStringLiteral("Audio Matrix · ") + strip.title, icon});
    }
#endif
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
        b->setToolTip("Input offline");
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
    b->setToolTip(key.isEmpty() ? QStringLiteral("Disconnected") : choices[key].toString("Offline"));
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
    auto card = strip.panel = new ChannelStrip(title, i == AudioSession::microphone, i != 7);
    auto b = strip.detail = card->header;
    b->setIcon(stripIcon(i));
    b->setAccessibleName(title);
    if (group == 1) {
        b->setToolTip("Assign applications to " + title);
        connect(b, &QPushButton::clicked, this, [this, i] { showApplicationMenu(i); });
    } else if (group == 2 && i < 7) {
        outputButtons[i - 5] = b;
        connect(b, &QPushButton::clicked, this, [this, i] { chooseOutput(i - 5); });
    } else if (!i) {
        b->setText("Mic");
        refreshMicrophone();
        connect(&audio, &AudioSession::captureDevicesChanged, this, &MixerWidget::refreshMicrophone,
                Qt::QueuedConnection);
        connect(b, &QPushButton::clicked, this, [this] { updateMicrophone(true); });
    } else {
        b->setAccessibleName("A2 Stream");
    }
    card->fader->setEnabled(false);
    card->fader->setAccessibleName(title + " gain");
    strip.mute = card->addMute(group == 1 ? "M" : "Mute");
    strip.mute->setIcon(group == 1 ? QIcon(stripIcon(-1, mixerTheme().icon))
                                   : QIcon(stripIcon(i, mixerTheme().icon)));
    strip.mute->setToolTip("Mute " + title);
    strip.mute->setEnabled(false);
    strip.mute->setObjectName("mute");
    strip.mute->setAccessibleName("Mute " + title);
    if (group == 1) {
        strip.mute->setAccessibleName("Mute " + title + " on all outputs");
        for (int out = 0; out < 3; out++) {
            QString dev = QString("A%1").arg(out);
            QString node = name + (out == 2 ? "_stream_in" : out ? "_spdif_in" : "_maxwell_in");
            const QString path = strip.title + " → " + dev;
            const int bus = i - firstVirtualChannel;
            auto button = sends[bus][out] = card->addMute(dev);
            button->setObjectName("route");
            button->setAccessibleName("Mute " + path);
            button->setProperty("path", node);
            button->setProperty("output", out);
            button->setIcon(routeIcon(out < 2 && isSpeaker(out), out == 2));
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
        if (!audio.setMuted(i, muted))
            return;
        auto &strip = strips[i];
        strip.edit.restart();
        strip.mute->setToolTip((muted ? "Unmute " : "Mute ") + strip.title);
    });
    return card;
}

void MixerWidget::preferences() {
    QSettings prefs("LocalAudio", "Display");
    QDialog d(this);
    d.setWindowTitle("Settings");
    d.setMinimumWidth(530);
    auto form = new QFormLayout(&d);
    form->setSpacing(16);
    form->setContentsMargins(24, 22, 24, 22);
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

    auto refreshRate = new QComboBox;
    refreshRate->setObjectName("meterRefreshHz");
    refreshRate->addItem("Match display", 0);
    for (int hz : {30, 60, 120, 144, 240, 480, 540, 720, 1000})
        refreshRate->addItem(QString("%1 Hz").arg(hz), hz);
    const int overrideHz = audio.meterRefreshOverride();
    if (refreshRate->findData(overrideHz) < 0)
        refreshRate->addItem(QString("%1 Hz").arg(overrideHz), overrideHz);
    refreshRate->setCurrentIndex(refreshRate->findData(overrideHz));
    form->addRow("Meter refresh", refreshRate);

    QLineEdit *names[2];
    QComboBox *icons[2];
    auto devices = outputs.selected;
    for (int i = 0; i < 2; i++) {
        auto row = new QHBoxLayout;
        auto key = devices[i];
        auto edit = names[i] = new QLineEdit(prefs.value(key + "/name").toString());
        edit->setPlaceholderText(outputs.choices.value(key, key));
        edit->setMaxLength(48);
        row->addWidget(edit);
        auto icon = icons[i] = new QComboBox;
        icon->addItem("Auto");
        icon->addItem(routeIcon(false), "Headphones");
        icon->addItem(routeIcon(true), "Speakers");
        icon->setCurrentIndex(prefs.value(key + "/icon", 0).toInt());
        row->addWidget(icon);
        form->addRow(QString("A%1 output name").arg(i), row);
    }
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
    automatic->setChecked(recovery.value("automatic", true).toBool());
    full->setChecked(recovery.value("full", true).toBool());
    layout->addRow(automatic);
    layout->addRow(full);
    auto status = new QLabel;
    status->setWordWrap(true);
    auto repair = new QPushButton("Recover audio services");
    repair->setToolTip("Checks A2, restarts screen-sharing portals and may interrupt audio. Uses saved settings.");
    layout->addRow("Recovery status", status);
    layout->addRow(repair);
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
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted)
        return;
    if (restoreNodes->isChecked())
        Nodes::resetHiddenNodes();
    for (int i = 0; i < 2; i++) {
        prefs.setValue(devices[i] + "/name", names[i]->text().trimmed());
        prefs.setValue(devices[i] + "/icon", icons[i]->currentIndex());
    }
    recovery.setValue("automatic", automatic->isChecked());
    recovery.setValue("full", full->isChecked());
    prefs.setValue("theme", theme->currentIndex());
    const int requestedHz = refreshRate->currentData().toInt();
    prefs.setValue("meterRefreshHz", requestedHz);
    prefs.sync();
    MixerTheme::select(theme->currentIndex());
    audio.setMeterRefreshOverride(requestedHz);
    refreshTheme();
}
