#include "formats.h"
#include "devices.h"
#include "../layout.h"
#include "../panel/delay_settings.h"
#include "common.h"
#include "nodes.h"

#include <QElapsedTimer>
#include <QDebug>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QThread>
#include <algorithm>

namespace Matrix {
namespace {

const QRegularExpression OutputTarget{
    QStringLiteral(R"regex("target\.object"\s*:\s*"((?:alsa_output|bluez_output)\.[^"]+)")regex")};
const QRegularExpression VoiceTarget{
    QStringLiteral(R"regex("node\.name"\s*:\s*"voice_in"[^}]*"target\.object"\s*:\s*"([^"]+)")regex")};
const QRegularExpression HardwareOutput{
    QStringLiteral(R"(\A(?:alsa_output|bluez_output)\.[\w.:+-]+\z)"),
    QRegularExpression::UseUnicodePropertiesOption};
const QRegularExpression HardwareInput{
    QStringLiteral(R"(\A(?:alsa_input|bluez_input)\.[\w.:+-]+\z)"),
    QRegularExpression::UseUnicodePropertiesOption};
constexpr qint64 InvalidPulseIndex = 4294967295LL;

QString configLockPath() {
    // Keep using the existing lock so the watcher and a live edit serialize.
    return runtimeDir() + QStringLiteral("/audio-matrix-mic.lock");
}

QJsonArray pactlList(const QString &kind) {
    auto document = parseJson(run(QStringLiteral("pactl"), {"-f", "json", "list", kind}));
    if (!document.isArray())
        throw Error(QStringLiteral("Invalid PulseAudio %1 list").arg(kind));
    return document.array();
}

QJsonObject pulseDevice(const QString &kind, const QString &name) {
    for (const auto &value : pactlList(kind)) {
        const auto object = value.toObject();
        if (object.value("name").toString() == name)
            return object;
    }
    return {};
}

QJsonObject physicalDevices(const QString &kind, bool (*isHardware)(const QString &)) {
    QJsonObject result;
    for (const auto &value : pactlList(kind)) {
        const auto object = value.toObject();
        const auto name = object.value("name").toString();
        if (isHardware(name))
            result.insert(name, object);
    }
    return result;
}

QJsonObject descriptions(const QJsonObject &devices) {
    QJsonObject names;
    for (auto device = devices.begin(); device != devices.end(); ++device)
        names.insert(device.key(), device.value().toObject().value("description"));
    return names;
}

QHash<QString, QJsonObject> streamsByNode() {
    QHash<QString, QJsonObject> streams;
    for (const auto &value : pactlList("sink-inputs")) {
        const auto stream = value.toObject();
        streams.insert(stream.value("properties").toObject().value("node.name").toString(), stream);
    }
    return streams;
}

void restartFilters() {
    run("systemctl", {"--user", "restart", "audio-matrix.service"}, 30000);
}

using Destinations = QList<QPair<QString, QString>>;

void waitForOutputs(const Destinations &destinations, const QJsonObject &sinks) {
    // Pulse acknowledges stream moves before WirePlumber has settled the links.
    QElapsedTimer timer;
    timer.start();
    do {
        const auto actual = streamsByNode();
        bool verified = true;
        for (const auto &[node, sink] : destinations) {
            if (!actual.contains(node) ||
                    actual.value(node).value("sink") != sinks.value(sink).toObject().value("index")) {
                verified = false;
                break;
            }
        }
        if (verified)
            return;
        QThread::msleep(80);
    } while (timer.elapsed() < 2400);
    throw Error(QStringLiteral("Route verification failed"));
}

void switchOutput(const QString &config, const QStringList &saved, const QJsonObject &sinks, int slot,
                  const QString &device) {
    const auto layout = MatrixLayout::load();
    if (!layout.enabled(slot)) throw Error("That output is disabled");
    if (!sinks.contains(device))
        throw Error(QStringLiteral("Device disappeared"));
    if (saved.size() != 2 * OutputChannels.size())
        throw Error(QStringLiteral("Unexpected routing configuration"));
    for (qsizetype index = 0; index < saved.size(); ++index) {
        if (saved[index] != saved[index % 2])
            throw Error(QStringLiteral("Unexpected routing configuration"));
    }

    const auto previous = saved.mid(0, 2);
    auto selected = previous;
    if (device == selected[1 - slot])
        selected.swapItemsAt(0, 1);
    else
        selected[slot] = device;
    if (selected == previous)
        return;

    const auto updated = replaceOutputTargets(config, selected);
    Destinations destinations;
    for (int output = 0; output < 2; ++output) {
        if (!layout.enabled(output) || previous[output] == selected[output])
            continue;
        for (const auto &channel : layout.buses)
            destinations.append({QStringLiteral("bus_%1_%2_out").arg(channel.id, OutputSlotTags[output]), selected[output]});
    }

    const auto running = streamsByNode();
    for (const auto &route : destinations)
        if (!running.contains(route.first))
            throw Error("The playback route is unavailable. No outputs changed.");
    QList<QPair<QString, QString>> moved;
    try {
        for (const auto &[node, sink] : destinations) {
            const auto stream = running.value(node);
            const auto index = QString::number(stream.value("index").toInteger());
            run("pactl", {"move-sink-input", index, sink});
            moved.prepend({index, QString::number(stream.value("sink").toInteger())});
        }
        waitForOutputs(destinations, sinks);
        writeText(configPath(), updated);
        for (int i = 0; i < 2; ++i)
            if (layout.enabled(i) && previous[i] != selected[i]) {
                eq::flushOutput(i);
                MatrixMeters::restoreDelay(i, selected[i]);
            }
    } catch (...) {
        bool complete = true;
        for (const auto &[index, sink] : moved)
            complete &= query("pactl", {"move-sink-input", index, sink}).exitCode == 0;
        if (!complete) throw Error("The switch failed and a previous output is no longer available.");
        throw;
    }
}

QJsonObject voiceCapture() {
    for (const auto &value : pactlList("source-outputs")) {
        const auto stream = value.toObject();
        if (stream.value("properties").toObject().value("node.name").toString() == QLatin1String("voice_in"))
            return stream;
    }
    return {};
}

bool waitForSource(qint64 index, int attempts = 30) {
    for (int attempt = 0; attempt < attempts; ++attempt) {
        QThread::msleep(80);
        if (voiceCapture().value("source").toInteger(InvalidPulseIndex) == index)
            return true;
    }
    return false;
}

bool manualCapture(const QJsonObject &capture) {
    return capture["properties"].toObject()["node.autoconnect"].toVariant().toString() == "false";
}

qint64 uniqueNode(const QJsonArray &graph, const QString &wanted) {
    qint64 result = 0;
    for (const auto &value : graph) {
        const auto node = value.toObject();
        if (node["type"] != "PipeWire:Interface:Node" ||
            node["info"].toObject()["props"].toObject()["node.name"] != wanted)
            continue;
        if (result) return 0;
        result = node["id"].toInteger();
    }
    return result;
}

struct MicRoute {
    qint64 source, voice;
    QSet<qint64> inputs;
    bool confirmed = false;

    MicRoute(const QJsonArray &graph, const QString &name)
        : source(uniqueNode(graph, name)), voice(uniqueNode(graph, "voice_in")) {
        if (!source || !voice) return;
        NodePairs unconfirmed;
        for (const auto &[from, to] : connections(graph, &unconfirmed))
            if (to == voice) inputs.insert(from);
        confirmed = inputs.size() == 1 && inputs.contains(source) && !unconfirmed.contains({source, voice});
    }

    bool needsRepair() const {
        return source && voice && !confirmed &&
               (inputs.isEmpty() || (inputs.size() == 1 && inputs.contains(source)));
    }
};

// A capture started without autoconnect ignores Pulse moves. A normal
// capture can also retain its Pulse index after its PipeWire link was lost.
QJsonArray ensureMicConnected(const QString &name, const QString &previous = {}, const QString &original = {},
                              const QString &updated = {}, bool *createdLinks = nullptr) {
    auto graph = dumpGraph();
    const MicRoute route(graph, name);
    const auto source = route.source, voice = route.voice;
    if (!source || !voice)
        throw Error(QStringLiteral("Cannot identify the microphone safely"));
    qint64 old = 0;
    if (!route.inputs.isEmpty() && route.inputs != QSet<qint64>{source}) {
        if (previous.isEmpty() || route.inputs.size() != 1 || !route.inputs.contains(uniqueNode(graph, previous)))
            throw Error(QStringLiteral("Voice Mic is connected to a different source"));
        old = *route.inputs.cbegin();
        graph = editLinks(graph, old, 0, voice);
    }
    bool added = false;
    try {
        if (!route.confirmed) {
            graph = editLinks(graph, source, voice, 0, "audio", createdLinks);
            added = !route.inputs.contains(source);
        }
        if (!updated.isEmpty() && updated != original) {
            if (readText(configPath()) != original)
                throw Error(QStringLiteral("Audio configuration changed during switch"));
            writeText(configPath(), updated);
        }
    } catch (...) {
        if (added)
            graph = editLinks(graph, source, 0, voice);
        if (old)
            editLinks(graph, old, voice);
        throw;
    }
    return graph;
}

// The session manager can own a link even after an explicit Pulse move.
// Record ownership separately from commands this recovery actually issued.
QString micStatus(const QJsonArray &graph, const MicRoute &route) {
    QString owner = "unknown", state = "unknown", muted = "unknown", output = "unknown";
    QSet<qint64> managers;
    qint64 client = -1;
    for (const auto &value : graph) {
        const auto object = value.toObject();
        const auto info = object["info"].toObject();
        const auto props = info["props"].toObject();
        if (object["type"] == "PipeWire:Interface:Client" && props["application.process.binary"] == "wireplumber")
            managers.insert(object["id"].toInteger());
        if (object["type"] == "PipeWire:Interface:Link" &&
            info["output-node-id"].toInteger() == route.source && info["input-node-id"].toInteger() == route.voice) {
            state = info["state"].toString("unknown");
            client = props["client.id"].toInteger(-1);
        }
        if (object["type"] == "PipeWire:Interface:Node" && props["node.name"] == "voice_out") {
            output = info["state"].toString("unknown");
            for (const auto &param : info["params"].toObject()["Props"].toArray()) {
                const auto mute = param.toObject()["mute"];
                if (mute.isBool()) muted = mute.toBool() ? "yes" : "no";
            }
        }
    }
    if (managers.contains(client)) owner = "wireplumber";
    return QStringLiteral("source_id=%1 owner=%2 link=%3 voice_out=%4 voice_mute=%5")
        .arg(route.source).arg(owner, state, output, muted);
}

QString replaceMicTarget(QString config, const QRegularExpressionMatch &target, const QString &name) {
    if (!target.hasMatch())
        throw Error(QStringLiteral("Missing Voice Mic configuration"));
    return config.replace(target.capturedStart(1), target.capturedLength(1), name);
}

void moveMicrophone(const QString &name, qint64 index, bool reload) {
    const auto path = configPath();
    const auto original = readText(path);
    const auto target = microphoneTarget(original);
    const auto updated = replaceMicTarget(original, target, name);
    if (reload) {
        writeText(path, updated);
        try {
            restartFilters();
            if (!waitForSource(index))
                throw Error(QStringLiteral("Voice Mic did not connect after reload"));
            ensureMicConnected(name);
        } catch (...) {
            if (readText(path) == updated) {
                writeText(path, original);
                restartFilters();
            }
            throw;
        }
        return;
    }

    const auto capture = voiceCapture();
    if (capture.isEmpty())
        throw Error(QStringLiteral("Voice Mic capture is offline"));
    const auto previous = capture.value("source").toInteger(InvalidPulseIndex);
    if (manualCapture(capture) || previous == index) {
        ensureMicConnected(name, target.captured(1), original, updated);
        return;
    }

    const auto stream = QString::number(capture.value("index").toInteger());
    try {
        run("pactl", {"move-source-output", stream, name}, 3000);
        // The Pulse bridge may lag a move. Judge the result by the cable.
        waitForSource(index);
        ensureMicConnected(name);
        if (readText(path) != original)
            throw Error(QStringLiteral("Audio configuration changed during switch"));
        if (updated != original)
            writeText(path, updated);
    } catch (...) {
        if (previous != InvalidPulseIndex && readText(path) == original)
            query("pactl", {"move-source-output", stream, QString::number(previous)}, 3000);
        throw;
    }
}

} // namespace

QStringList outputTargets(const QString &config) {
    QStringList result;
    auto targets = OutputTarget.globalMatch(config);
    while (targets.hasNext())
        result.append(targets.next().captured(1));
    return result;
}

QString replaceOutputTargets(const QString &config, const QStringList &targets) {
    if (targets.size() != 2)
        throw Error(QStringLiteral("Expected two output targets"));
    QString updated;
    updated.reserve(config.size());
    qsizetype start = 0;
    qsizetype output = 0;
    auto matches = OutputTarget.globalMatch(config);
    while (matches.hasNext()) {
        const auto match = matches.next();
        updated += QStringView{config}.mid(start, match.capturedStart(1) - start);
        updated += targets[output % 2];
        start = match.capturedEnd(1);
        ++output;
    }
    if (output != 2 * OutputChannels.size())
        throw Error(QStringLiteral("Unexpected Audio Matrix output configuration"));
    updated += QStringView{config}.mid(start);
    return updated;
}

QRegularExpressionMatch microphoneTarget(const QString &config) {
    return VoiceTarget.match(config);
}

bool isHardwareOutput(const QString &name) { return HardwareOutput.match(name).hasMatch(); }
bool isHardwareInput(const QString &name) { return HardwareInput.match(name).hasMatch(); }

int outputCommand(const QStringList &args) {
    if (args.isEmpty()) {
        const auto config = readText(configPath());
        const auto devices = physicalDevices("sinks", isHardwareOutput);
        printJson({{"selected", QJsonArray::fromStringList(outputTargets(config).mid(0, 2))},
                   {"devices", descriptions(devices)}});
        return 0;
    }
    bool valid = false;
    const auto slot = args.first().toInt(&valid);
    if (args.size() != 2 || !valid || slot < 0 || slot > 1)
        throw Error(QStringLiteral("Usage: outputs [0|1 DEVICE]"));
    FileLock lock(configLockPath());
    const auto config = readText(configPath());
    if (!Playback::reservation().isEmpty()) throw Error("End bit-perfect playback before switching devices.");
    switchOutput(config, outputTargets(config), physicalDevices("sinks", isHardwareOutput), slot, args[1]);
    return 0;
}

QString selectedMicrophone() {
    const auto config = readText(configPath());
    const auto target = microphoneTarget(config);
    if (!target.hasMatch())
        throw Error(QStringLiteral("Missing Voice Mic configuration"));
    const auto name = target.captured(1);
    return name == DisconnectedMic ? QString{} : name;
}

void disconnectMicrophoneUnlocked() {
    const auto path = configPath();
    const auto config = readText(path);
    writeText(path, replaceMicTarget(config, microphoneTarget(config), DisconnectedMic));
}

void disconnectMicrophone() {
    FileLock lock(configLockPath());
    disconnectMicrophoneUnlocked();
}

void switchMicrophoneUnlocked(const QString &name, bool reload) {
    const auto source = pulseDevice("sources", name);
    const auto index = source.value("index").toInteger(InvalidPulseIndex);
    if (index == InvalidPulseIndex)
        throw Error(QStringLiteral("The microphone is offline."));
    if (name.contains(QLatin1Char('"')) || name.contains(QLatin1Char('\\')) || name.contains(QLatin1Char('\n')))
        throw Error(QStringLiteral("Invalid microphone device name"));
    moveMicrophone(name, index, reload);
}

void switchMicrophone(const QString &name, bool reload) {
    FileLock lock(configLockPath());
    switchMicrophoneUnlocked(name, reload);
}

void MicRecoveryTrace::report(const QString &message) const {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    qInfo().noquote() << QStringLiteral("mic-recovery %1 trigger=%2 elapsed_ms=%3 attempt=%4 move=%5")
        .arg(message, trigger).arg(ms).arg(attempts).arg(move);
}

MicRecovery MicRecoveryTrace::retry(const QString &reason) {
    if (lastWait != reason || attempts % 60 == 0)
        report("event=waiting reason=" + reason);
    lastWait = reason;
    return MicRecovery::Retry;
}

MicRecovery recoverMicrophone(MicRecoveryTrace &trace, const QJsonArray &snapshot) {
    FileLock lock(configLockPath(), true);
    if (!lock.locked())
        return snapshot.isEmpty() ? trace.retry("busy") : MicRecovery::Retry;

    const auto path = configPath();
    const auto original = readText(path);
    const auto target = microphoneTarget(original);
    const auto name = target.captured(1);
    if (!isHardwareInput(name)) {
        if (snapshot.isEmpty()) trace.report("event=stopped reason=no-selected-mic");
        return MicRecovery::WaitForEvent;
    }
    // The watchdog already has a snapshot. Avoid polling Pulse when the
    // headset is offline, the cable is healthy, or another input is in use.
    if (!snapshot.isEmpty()) {
        const MicRoute route(snapshot, name);
        if (!route.needsRepair())
            return MicRecovery::WaitForEvent;
    }
    const auto source = pulseDevice("sources", name);
    const auto index = source.value("index").toInteger(InvalidPulseIndex);
    const auto capture = index == InvalidPulseIndex ? QJsonObject{} : voiceCapture();
    const auto graph = dumpGraph();
    const MicRoute route(graph, name);
    // A missing or ambiguous endpoint, an existing alternative input, or a
    // confirmed cable needs no timer. A new port or unlink will wake us up.
    if (readText(path) != original) {
        trace.report("event=stopped reason=selection-changed");
        return MicRecovery::WaitForEvent;
    }
    if (!route.needsRepair()) {
        if (route.confirmed)
            trace.report("event=linked direct_link=no " + micStatus(graph, route));
        else if (!route.source || !route.voice)
            trace.report("event=stopped reason=missing-or-ambiguous-endpoint");
        else
            trace.report("event=stopped reason=different-input");
        return MicRecovery::WaitForEvent;
    }
    // Pulse can lag behind the native ports without a second port event.
    if (index == InvalidPulseIndex || capture.isEmpty())
        return trace.retry(index == InvalidPulseIndex ? "source-not-ready" : "capture-not-ready");
    // Let WirePlumber negotiate the device layout first. A move can be
    // ignored or acknowledged without actually connecting any audio ports.
    if (route.inputs.isEmpty() && !manualCapture(capture) && capture["source"].toInteger(InvalidPulseIndex) != index) {
        const auto stream = capture["index"].toInteger(InvalidPulseIndex);
        if (stream == InvalidPulseIndex) return trace.retry("capture-not-ready");
        // Give the move a short head start, then verify the actual link.
        // Waiting for the full manual-switch timeout can stall several retries.
        trace.move = "requested";
        trace.report(QStringLiteral("event=move-request source_id=%1").arg(route.source));
        if (!query("pactl", {"move-source-output", QString::number(stream), name}, 3000).exitCode) {
            trace.move = "accepted";
            waitForSource(index, 3);
        } else {
            trace.move = "rejected";
        }
    }
    if (readText(path) != original) {
        trace.report("event=stopped reason=selection-changed");
        return MicRecovery::WaitForEvent;
    }
    bool created = false;
    const auto verified = ensureMicConnected(name, {}, {}, {}, &created);
    trace.report(QStringLiteral("event=linked direct_link=%1 ").arg(created ? "yes" : "no")
                 + micStatus(verified, MicRoute(verified, name)));
    return MicRecovery::WaitForEvent;
}

int microphoneCommand(const QStringList &args) {
    if (args.isEmpty()) {
        const auto devices = physicalDevices("sources", isHardwareInput);
        printJson({{"selected", selectedMicrophone()}, {"devices", descriptions(devices)}});
        return 0;
    }
    const bool reload = args.size() == 2 && args[1] == QLatin1String("--reload");
    if ((!reload && args.size() != 1) || !isHardwareInput(args[0]))
        throw Error(QStringLiteral("Usage: microphones [DEVICE [--reload]]"));
    switchMicrophone(args[0], reload);
    return 0;
}

} // namespace Matrix
