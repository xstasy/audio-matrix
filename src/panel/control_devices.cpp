#include "control_devices.h"

#include <alsa/asoundlib.h>
#include <QLocalSocket>
#include <QtWidgets>
#include <algorithm>

namespace {
constexpr int pitch = SND_SEQ_EVENT_PITCHBEND;
constexpr int note = SND_SEQ_EVENT_NOTEON;
constexpr int cc = SND_SEQ_EVENT_CONTROLLER;

QString format(const QString &id, int value) {
    if (id.endsWith(".gain"))
        return QString::number(value / 10., 'f', 1) + " dB";
    return QString::number(value);
}

QByteArray line(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}
} // namespace

ControlDevices::ControlDevices(Controls &controls) : QObject(&controls), c(controls) {
    clock.start();
    const auto count = c.config.beginReadArray("midi");
    for (int i = 0; i < count; ++i) {
        c.config.setArrayIndex(i);
        Binding b;
        b.id = c.config.value("id").toString();
        b.device = c.config.value("device").toString();
        b.type = c.config.value("type").toInt();
        b.channel = c.config.value("channel").toInt();
        b.number = c.config.value("number").toInt();
        const auto mode = c.config.value("mode").toInt();
        b.feedback = c.config.value("feedback").toBool();
        if (mode < Binding::Button || mode > Binding::Mackie || b.id.isEmpty() || b.device.isEmpty() ||
            b.channel < 0 || b.channel > 15 || b.number < 0 || b.number > 127 ||
            (b.type != note && b.type != cc && b.type != pitch))
            continue;
        b.mode = Binding::Mode(mode);
        bindings.append(b);
    }
    c.config.endArray();
}

ControlDevices::~ControlDevices() {
    for (auto *socket : server.findChildren<QLocalSocket *>())
        socket->disconnect(this);
    if (seq)
        snd_seq_close(seq);
}

void ControlDevices::save() {
    c.config.beginWriteArray("midi", bindings.size());
    int i = 0;
    for (const auto &b : std::as_const(bindings)) {
        c.config.setArrayIndex(i++);
        c.config.setValue("id", b.id);
        c.config.setValue("device", b.device);
        c.config.setValue("type", b.type);
        c.config.setValue("channel", b.channel);
        c.config.setValue("number", b.number);
        c.config.setValue("mode", int(b.mode));
        c.config.setValue("feedback", b.feedback);
    }
    c.config.endArray();
    c.config.sync();
}

QStringList ControlDevices::descriptions(const QString &id) const {
    QStringList names;
    for (const auto &b : bindings)
        if (b.id == id)
            names.append(QString("%1 · Ch %2 · %3")
                             .arg(b.device)
                             .arg(b.channel + 1)
                             .arg(b.type == pitch
                                      ? "Fader"
                                      : (b.type == note ? "Note " : "CC ") + QString::number(b.number)));
    return names;
}

QStringList ControlDevices::assignedIds() const {
    auto result = subscribers.values();
    for (const auto &binding : bindings)
        result << binding.id;
    return result;
}

void ControlDevices::forget(const QString &id) {
    if (bindings.removeIf([&](const Binding &b) { return b.id == id; })) {
        save();
        scanPorts();
    }
}

QString ControlDevices::status() const {
    return (error.isEmpty() ? QString("MIDI · %1 connected").arg(ports.size()) : error) +
           (server.isListening() ? QString("   ·   Deck controls · %1 watching").arg(subscribers.size())
                                 : "   ·   Controller socket unavailable");
}

QString ControlDevices::socketName() {
    return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/audio-matrix-controls";
}

void ControlDevices::start() {
    server.setSocketOptions(QLocalServer::UserAccessOption);
    const auto path = socketName();
    // The panel process already holds the per-user single-instance lock.
    QLocalServer::removeServer(path);
    server.listen(path);
    connect(&server, &QLocalServer::newConnection, this, [this] {
        while (auto *client = server.nextPendingConnection()) {
            client->setReadBufferSize(4096);
            connect(client, &QLocalSocket::disconnected, this, [this, client] {
                subscribers.remove(client);
                delivered.remove(client);
                client->deleteLater();
                if (subscribers.isEmpty() && bindings.isEmpty())
                    update.stop();
            });
            connect(client, &QLocalSocket::readyRead, this, [this, client] {
                while (client->canReadLine()) {
                    const auto request = QJsonDocument::fromJson(client->readLine()).object();
                    if (request.isEmpty() || client->bytesToWrite() > 65536) {
                        client->abort();
                        return;
                    }
                    respond(client, request);
                }
                if (client->bytesAvailable() >= 4096)
                    client->abort();
            });
        }
    });
    connect(&update, &QTimer::timeout, this, &ControlDevices::refresh);
    update.setInterval(50);
    connect(&scan, &QTimer::timeout, this, &ControlDevices::scanPorts);
    scan.setInterval(2000);
    hotplug.setSingleShot(true);
    connect(&hotplug, &QTimer::timeout, this, &ControlDevices::scanPorts);
    if (!bindings.isEmpty())
        scanPorts();
}

QJsonObject ControlDevices::state(const QString &id) const {
    auto a = c.actions.value(id);
    const auto available = c.actions.contains(id) && a.enabled();
    QJsonObject result{{"id", id}, {"available", available}, {"label", a.label}};
    if (!available)
        return result;
    auto valueId = id;
    if (a.trigger && (id.endsWith(".up") || id.endsWith(".down"))) {
        valueId = id.section('.', 0, -2);
        if (c.actions.value(valueId).read)
            a = c.actions.value(valueId);
    }
    if (a.read) {
        const auto value = a.read();
        result.insert("value", value);
        result.insert("text", format(valueId, value));
        result.insert("min", a.min);
        result.insert("max", a.max);
        result.insert("step", a.step);
    } else if (a.checked) {
        const bool on = a.checked();
        result.insert("active", on);
        result.insert("text", on ? "On" : "Off");
    }
    return result;
}

void ControlDevices::sendState(QLocalSocket *client, const QString &id) {
    auto bytes = line(state(id));
    if (delivered.value(client) != bytes && client->bytesToWrite() < 16384) {
        delivered.insert(client, bytes);
        client->write(bytes);
    }
}

void ControlDevices::respond(QLocalSocket *client, const QJsonObject &request) {
    const auto op = request.value("op").toString();
    const auto id = request.value("id").toString();
    if (op == "watch") {
        subscribers.insert(client, id);
        delivered.remove(client);
        sendState(client, id);
        update.start();
        return;
    }
    if (op == "list") {
        QJsonArray list;
        for (const auto &key : c.actions.keys())
            list.append(state(key));
        client->write(line({{"actions", list}}));
        return;
    }
    if (op == "trigger")
        c.dispatch(id);
    else if (op == "step")
        c.step(id, request.value("ticks").toInt());
    else if (op == "set" && request.value("value").isDouble())
        c.setValue(id, request.value("value").toInt());
    else if (op != "get") {
        client->write(line({{"error", "Unknown command"}}));
        return;
    }
    client->write(line(state(id)));
}

void ControlDevices::refresh() {
    for (auto *client : subscribers.keys())
        sendState(client, subscribers.value(client));
    if (!seq)
        return;
    for (auto &b : bindings)
        for (const auto &port : std::as_const(ports))
            if (port.name == b.device)
                feedback(b, port);
}

void ControlDevices::resetDevice(const QString &name) {
    for (auto &b : bindings) {
        if (b.device == name) {
            b.previous = b.lastValue = -1;
            b.lastOutput = -1;
            b.lastLabel.clear();
            b.down = b.caught = false;
        }
    }
}

void ControlDevices::scanPorts() {
    if (learnId.isEmpty() && bindings.isEmpty()) {
        scan.stop();
        if (subscribers.isEmpty())
            update.stop();
    } else if (!scan.isActive()) {
        scan.start();
    }
    if (!seq) {
        if (learnId.isEmpty() && bindings.isEmpty())
            return;
        if (qApp->platformName() == "offscreen" || qApp->platformName() == "minimal" ||
            snd_seq_open(&seq, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0) {
            error = "MIDI sequencer unavailable";
            return;
        }
        snd_seq_set_client_name(seq, "Audio Matrix");
        local = snd_seq_create_simple_port(seq, "Controls",
                                           SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE |
                                               SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                           SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
        if (local < 0) {
            snd_seq_close(seq);
            seq = nullptr;
            error = "Could not open MIDI port";
            return;
        }
        snd_seq_connect_from(seq, local, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);
        std::vector<pollfd> fds(std::max(0, snd_seq_poll_descriptors_count(seq, POLLIN)));
        snd_seq_poll_descriptors(seq, fds.data(), fds.size(), POLLIN);
        for (const auto &fd : fds) {
            auto *notifier = new QSocketNotifier(fd.fd, QSocketNotifier::Read, this);
            connect(notifier, &QSocketNotifier::activated, this, &ControlDevices::receive);
        }
    }
    error.clear();
    QList<Port> found;
    snd_seq_client_info_t *client;
    snd_seq_port_info_t *port;
    snd_seq_client_info_alloca(&client);
    snd_seq_port_info_alloca(&port);
    snd_seq_client_info_set_client(client, -1);
    while (snd_seq_query_next_client(seq, client) == 0) {
        const int owner = snd_seq_client_info_get_client(client);
        if (owner == snd_seq_client_id(seq) || owner == SND_SEQ_CLIENT_SYSTEM)
            continue;
        snd_seq_port_info_set_client(port, owner);
        snd_seq_port_info_set_port(port, -1);
        while (snd_seq_query_next_port(seq, port) == 0) {
            const auto caps = snd_seq_port_info_get_capability(port);
            if (!(caps & SND_SEQ_PORT_CAP_READ) || !(caps & SND_SEQ_PORT_CAP_SUBS_READ) ||
                !(snd_seq_port_info_get_type(port) & SND_SEQ_PORT_TYPE_MIDI_GENERIC))
                continue;
            const QString name = QString::fromUtf8(snd_seq_client_info_get_name(client)) + " / " +
                                 QString::fromUtf8(snd_seq_port_info_get_name(port));
            if (!learnId.isEmpty() || std::any_of(bindings.cbegin(), bindings.cend(),
                                                  [&](const auto &b) { return b.device == name; }))
                found.append(
                    {owner, snd_seq_port_info_get_port(port), name, bool(caps & SND_SEQ_PORT_CAP_WRITE)});
        }
    }
    // Do not guess which of two devices with identical persistent names owns a strip.
    QSet<QString> names, ambiguous;
    for (const auto &p : std::as_const(found)) {
        if (names.contains(p.name))
            ambiguous.insert(p.name);
        names.insert(p.name);
    }
    if (!ambiguous.isEmpty()) {
        error = "Identically named MIDI ports were skipped";
        found.removeIf([&](const auto &p) { return ambiguous.contains(p.name); });
    }
    const auto contains = [](const QList<Port> &list, const Port &p) {
        return std::any_of(list.cbegin(), list.cend(), [&](const auto &entry) {
            return p.name == entry.name && p.client == entry.client && p.port == entry.port;
        });
    };
    for (const auto &p : std::as_const(ports))
        if (!contains(found, p)) {
            snd_seq_disconnect_from(seq, local, p.client, p.port);
            resetDevice(p.name);
        }
    found.removeIf([&](const Port &p) {
        if (contains(ports, p))
            return false;
        const int rc = snd_seq_connect_from(seq, local, p.client, p.port);
        if (rc < 0 && rc != -EBUSY) {
            error = "Could not subscribe to " + p.name;
            return true;
        }
        resetDevice(p.name);
        return false;
    });
    ports = found;
    if (!bindings.isEmpty() && !update.isActive())
        update.start();
    refresh();
}

void ControlDevices::receive() {
    snd_seq_event_t *event = nullptr;
    while (snd_seq_event_input(seq, &event) >= 0 && event) {
        if (event->source.client == SND_SEQ_CLIENT_SYSTEM) {
            if (event->type == SND_SEQ_EVENT_PORT_EXIT) {
                ports.removeIf([&](const auto &port) {
                    if (port.client != event->data.addr.client || port.port != event->data.addr.port)
                        return false;
                    resetDevice(port.name);
                    return true;
                });
            }
            if (event->type == SND_SEQ_EVENT_PORT_EXIT || event->type == SND_SEQ_EVENT_PORT_START)
                hotplug.start(100);
            continue;
        }
        if (event->type != cc && event->type != note && event->type != SND_SEQ_EVENT_NOTEOFF &&
            event->type != pitch)
            continue;
        Binding b;
        for (const auto &p : std::as_const(ports))
            if (p.client == event->source.client && p.port == event->source.port)
                b.device = p.name;
        if (b.device.isEmpty())
            continue;
        const bool isNote = event->type == note || event->type == SND_SEQ_EVENT_NOTEOFF;
        b.type = isNote ? note : event->type;
        b.channel = isNote ? event->data.note.channel : event->data.control.channel;
        b.number = isNote ? event->data.note.note : b.type == pitch ? 0 : event->data.control.param;
        int value = isNote ? (event->type == note ? event->data.note.velocity : 0)
                           : event->data.control.value + (b.type == pitch ? 8192 : 0);
        incoming(b, value);
    }
}

int ControlDevices::Binding::resolution() const {
    return type == pitch ? 16383 : 127;
}

int ControlDevices::Binding::normalized(const Controls::Action &a) const {
    if (a.read)
        return qRound(double(a.read() - a.min) * resolution() / (a.max - a.min));
    return a.checked && a.checked() ? resolution() : 0;
}

bool ControlDevices::Binding::matches(const Binding &other) const {
    return device == other.device && type == other.type && channel == other.channel && number == other.number;
}

bool ControlDevices::Binding::feedbackEcho(int value, qint64 now) const {
    // Never suppress a real release after a press. Echoing a zero LED value
    // would otherwise leave a mute button latched until the next press.
    return !(mode == Button && down && value == 0) && lastOutput >= 0 && now - lastOutput < 130 &&
           lastValue == value;
}

void ControlDevices::incoming(const Binding &key, int value) {
    if (value < 0 || value > key.resolution())
        return;
    if (!learnId.isEmpty()) {
        if (!candidate && (key.type != note || value > 0)) {
            candidate = key;
            candidate->id = learnId;
            emit learned();
        }
        return;
    }
    for (auto &b : bindings) {
        if (!key.matches(b))
            continue;
        const auto action = c.actions.value(b.id);
        if ((!action.trigger && !action.write) || !action.enabled())
            return;
        if (b.feedbackEcho(value, clock.elapsed()))
            return;
        if (b.mode == Binding::Button) {
            const bool down = value > 0;
            if (b.down == down)
                return;
            b.down = down;
            const auto callback = down ? action.trigger : action.release;
            if (callback)
                callback();
            return;
        }
        if (!action.read || !action.write)
            return;
        if (b.mode == Binding::Relative) {
            const int ticks = value < 64 ? value : value == 64 ? 0 : value - 128;
            if (ticks)
                c.step(b.id, ticks);
            return;
        }
        const int target = b.normalized(action);
        const int previous = std::exchange(b.previous, value);
        const int tolerance = std::max(1, b.resolution() / (action.max - action.min));
        if (b.mode == Binding::Pickup) {
            if (b.caught && std::abs(target - previous) > tolerance)
                b.caught = false;
            if (!b.caught && std::abs(value - target) > tolerance &&
                (previous < 0 || (target - previous) * (target - value) > 0))
                return;
            b.caught = true;
        }
        const auto desired = action.min + qRound(double(value) * (action.max - action.min) / b.resolution());
        if (desired != action.read())
            action.write(desired);
        return;
    }
}

void ControlDevices::feedback(Binding &b, const Port &port) {
    if (!port.duplex || !b.feedback)
        return;
    const auto a = c.actions.value(b.id);
    if (!a.enabled() || (!a.read && !a.checked))
        return;
    auto send = [&](snd_seq_event_t *event) {
        snd_seq_ev_set_source(event, local);
        snd_seq_ev_set_dest(event, port.client, port.port);
        snd_seq_ev_set_direct(event);
        return snd_seq_event_output_direct(seq, event) >= 0;
    };
    const auto value = b.normalized(a);
    if (value != b.lastValue) {
        snd_seq_event_t event{};
        if (b.type == pitch)
            snd_seq_ev_set_pitchbend(&event, b.channel, value - 8192);
        else if (b.type == cc)
            snd_seq_ev_set_controller(&event, b.channel, b.number, value);
        else
            snd_seq_ev_set_noteon(&event, b.channel, b.number, value);
        if (send(&event)) {
            b.lastValue = value;
            b.lastOutput = clock.elapsed();
        }
    }
    if (b.mode == Binding::Mackie && b.channel < 8 && a.read) {
        const auto label = a.label.left(6).leftJustified(7) + format(b.id, a.read()).left(6).leftJustified(7);
        if (label != b.lastLabel) {
            for (int row = 0; row < 2; ++row) {
                // Mackie Control Universal LCD, two rows of 56 printable ASCII cells.
                QByteArray data = QByteArray::fromHex("f00000661412");
                data += char(row * 56 + b.channel * 7);
                for (auto ch : label.mid(row * 7, 7))
                    data += ch.unicode() >= 32 && ch.unicode() <= 126 ? ch.toLatin1() : ' ';
                data += char(0xf7);
                snd_seq_event_t event{};
                snd_seq_ev_set_sysex(&event, data.size(), data.data());
                if (!send(&event))
                    return;
            }
            b.lastLabel = label;
        }
    }
}

void ControlDevices::learn(QWidget *parent, const QString &id) {
    if (!c.actions.contains(id) || !learnId.isEmpty())
        return;
    learnId = id;
    candidate.reset();
    scanPorts();
    QDialog dialog(parent);
    dialog.setWindowTitle("MIDI Learn");
    auto *box = new QVBoxLayout(&dialog);
    box->addWidget(new QLabel(c.actions.value(id).label));
    auto *message = new QLabel(error.isEmpty() ? "Move a fader or knob, or press a button." : error);
    message->setWordWrap(true);
    message->setMinimumWidth(355);
    box->addWidget(message);
    auto *mode = new QComboBox;
    auto *feedback = new QCheckBox("Send state to LEDs, display or motor");
    box->addWidget(mode);
    box->addWidget(feedback);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto *saveButton = buttons->button(QDialogButtonBox::Save);
    saveButton->setEnabled(false);
    box->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(mode, &QComboBox::currentIndexChanged, &dialog, [&] {
        const int type = mode->currentData().toInt();
        feedback->setEnabled(type != Binding::Relative);
        feedback->setChecked(type == Binding::Motor || type == Binding::Mackie);
    });
    connect(this, &ControlDevices::learned, &dialog, [&] {
        auto &key = *candidate;
        QString name = key.device + " · Ch " + QString::number(key.channel + 1);
        if (key.type != pitch)
            name += (key.type == note ? " · Note " : " · CC ") + QString::number(key.number);
        for (const auto &existing : std::as_const(bindings)) {
            if (existing.matches(key) && existing.id != id)
                name += "\nSaving will replace the assignment to " + c.actions.value(existing.id).label + '.';
        }
        if (c.actions.value(id).trigger && key.type != pitch)
            mode->addItem("Button · note or switched CC", Binding::Button);
        else if (c.actions.value(id).write && key.type != note) {
            mode->addItem("Fader or knob · wait for pickup", Binding::Pickup);
            mode->addItem("Motorized fader", Binding::Motor);
            if (key.type == cc)
                mode->addItem("Relative encoder · two’s complement", Binding::Relative);
            else
                mode->addItem("Mackie Control · motor and display", Binding::Mackie);
        } else {
            message->setText(name + "\nChoose a compatible control and try again.");
            candidate.reset();
            return;
        }
        message->setText(name);
        saveButton->setEnabled(true);
    });
    if (dialog.exec() == QDialog::Accepted && candidate && c.actions.contains(id)) {
        candidate->mode = Binding::Mode(mode->currentData().toInt());
        candidate->feedback = feedback->isChecked();
        bindings.removeIf([&](const auto &b) { return b.matches(*candidate); });
        bindings.append(*candidate);
        save();
    }
    learnId.clear();
    candidate.reset();
    scanPorts();
}
