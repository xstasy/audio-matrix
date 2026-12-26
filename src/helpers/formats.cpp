#include <QFileSystemWatcher>
#include "formats.h"
#include "rate_node.h"
#include "common.h"
#include "devices.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QSettings>
#include <chrono>
#include <QTimer>
#include <memory>
namespace Matrix {
namespace Playback {
namespace {
QString policyFile() {
    return settingsDir() + "/LocalAudio/Playback.ini";
}
QString stateFile() {
    return runtimeDir() + "/audio-matrix-formats.json";
}
QString wakeFile() {
    return runtimeDir() + "/audio-matrix-format-request";
}
QString lockFile() {
    return runtimeDir() + "/audio-matrix-formats.lock";
}
QString nodeName(int slot) {
    return "matrix_format_" + QString::number(slot);
}

void save(const QString &path, const QJsonObject &object) {
    writeText(path, QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
}
void join(int from, int to, bool passive = false) {
    QStringList args;
    if (passive)
        args << "-P";
    args << QString::number(from) << QString::number(to);
    run("pw-link", args);
}
void unlink(const Link &link) {
    run("pw-link", {"-d", QString::number(link.id)});
}
int configured(const QString &device) {
    QSettings settings(policyFile(), QSettings::IniFormat);
    return settings.value(device + "/rate", 0).toInt();
}
QString deviceText(const Format &format) {
    if (!format.valid())
        return "Idle · format unverified";
    return QString("%1-bit · %2").arg(format.bits).arg(label(format.rate));
}
QJsonObject details(const Graph &graph, const Node &sink) {
    QJsonArray choices, streams;
    const auto supported = sink.capabilities();
    for (const auto &mode : supported)
        choices.append(QJsonObject{{"rate", mode.rate}, {"label", label(mode.rate)}, {"bits", mode.bits}});
    for (const auto &stream : graph.nodes) {
        if (!stream.application() || !stream.outputs.contains("FL") || !stream.outputs.contains("FR"))
            continue;
        const auto format = negotiated(stream.format);
        if (!format.rate)
            continue;
        QString title = stream.props["application.name"].toString(stream.name);
        const auto media = stream.props["media.name"].toString();
        if (!media.isEmpty() && title != media)
            title += " · " + media.left(40);
        streams.append(QJsonObject{{"token", stream.token},
                                   {"title", title + " · " + label(format.rate)},
                                   {"name", stream.name},
                                   {"id", stream.id}});
    }
    const auto actual = sink.active();
    return {{"actual", deviceText(actual)},      {"rate", actual.rate}, {"depth", actual.bits}, {"rates", choices},
            {"selected", configured(sink.name)}, {"streams", streams},  {"token", sink.token}};
}

// Persist only the identity of the ports we remove. Reused numeric node IDs
// must never reconnect a subsequently opened application.
QJsonArray snapshot(const Graph &graph, const Node &source, const Node &sink) {
    QJsonArray saved;
    for (const auto &link : graph.links) {
        if (link.source != source.id && link.target != sink.id)
            continue;
        const auto &a = graph.nodes.value(link.source);
        const auto &b = graph.nodes.value(link.target);
        if (a.name.startsWith("matrix_format_") || b.name.startsWith("matrix_format_"))
            continue;
        if (!graph.ports.contains(link.from) || !graph.ports.contains(link.to))
            throw Error("Unsupported stream layout. Leave the current routes in place.");
        saved.append(
            QJsonArray{a.token, graph.ports.value(link.from), b.token, graph.ports.value(link.to), link.passive});
    }
    return saved;
}
void restore(const Graph &graph, QJsonObject session) {
    for (const auto &value : session["links"].toArray()) {
        const auto pair = value.toArray();
        const auto a = graph.identified(pair.at(0).toString()), b = graph.identified(pair.at(2).toString());
        if (!a || !b)
            continue;
        int from = graph.ports.key(pair.at(1).toString(), -1), to = graph.ports.key(pair.at(3).toString(), -1);
        if (from < 0 || to < 0 || graph.connected(from, to))
            continue;
        join(from, to, pair.at(4).toBool());
    }
    if (!QFile::remove(reservationPath()))
        throw Error("Could not release playback reservation.");
}

// Disconnect at the capture end. This leaves the playback target intact for
// the existing switch/repair helpers without coupling the two device clocks.
bool synchronizeSends(const Graph &graph, const QJsonObject &session) {
    QSettings settings(settingsDir() + "/LocalAudio/Mixer.ini", QSettings::IniFormat);
    bool changed = false;
    for (const auto &bus : OutputChannels) {
        const auto *src = graph.named("bus_" + bus);
        if (!src)
            continue;
        for (const auto &tag : OutputSlotTags + QStringList{"stream"}) {
            const auto name = "bus_" + bus + "_" + tag + "_in";
            const auto *in = graph.named(name);
            if (!in || in->inputs.isEmpty())
                continue;
            const bool inactive =
                settings.value(name + "/routeMuted", tag == "stream" && (bus == "chat" || bus == "aux")).toBool();
            const bool exclusive = session["tag"].toString() == tag;
            if (inactive || exclusive) {
                for (const auto &link : graph.links) {
                    if (link.source != src->id || link.target != in->id)
                        continue;
                    unlink(link);
                    changed = true;
                }
            } else {
                for (auto it = in->inputs.cbegin(); it != in->inputs.cend(); ++it) {
                    const int port = src->outputs.value(it.key(), -1);
                    if (port < 0 || graph.connected(port, it.value()))
                        continue;
                    join(port, it.value(), true);
                    changed = true;
                }
            }
        }
    }
    return changed;
}

struct Output {
    std::unique_ptr<RateNode> follower;
    Demand demand;
    QString token, error;
    Format target;
    Formats modes;
    QJsonArray original;
    qint64 lastRequest = 0;
    bool restored = false;
    void release(const Node *sink) {
        if (sink && sink->token == token && !original.isEmpty()) {
            const QJsonDocument params(QJsonObject{{"params", original}});
            run("pw-cli", {"set-param", QString::number(sink->id), "Props",
                           QString::fromUtf8(params.toJson(QJsonDocument::Compact))});
        }
        original = {};
    }
    void bind(const Node *device) {
        if (!device || token != device->token) {
            *this = Output{};
            if (device) {
                token = device->token;
                modes = device->capabilities();
            }
        }
    }
    void follow(int slot, int hz, int bits) {
        if (!hz) {
            follower.reset();
            return;
        }
        if (!follower || follower->rate != hz || follower->bits != bits) {
            follower.reset();
            follower = std::make_unique<RateNode>(nodeName(slot), hz, bits);
        }
    }
    void request(const Node &sink, Format desired, int mix, qint64 now) {
        if (!desired.valid())
            return;
        const auto current = sink.active();
        if (target.rate == desired.rate && target.name == desired.name) {
            if (current.rate == target.rate && current.bits >= target.bits)
                error.clear();
            if (current.valid() && (current.rate != target.rate || current.bits < target.bits) &&
                now - lastRequest > 1800) {
                error = "Device did not accept " + deviceText(target) + " · using " + deviceText(current);
                if (!restored) {
                    // Release the rejected override once, without restarting the session.
                    restored = true;
                    release(&sink);
                }
            }
            return;
        }
        lastRequest = now;
        target = desired;
        restored = false;
        error.clear();
        if (sink.pcmPath().isEmpty())
            return;
        // Rewriting live ALSA props even for an unchanged 48 kHz mode can
        // empty EnumFormat and break PulseAudio device discovery for Discord.
        // With no existing override there is also nothing to restore on idle.
        if (original.isEmpty() && !needsPcmOverride(desired, current, sink.enumeration, mix))
            return;
        // EnumFormat strings come from the server. Only pass known PCM names
        // to SPA's text parser.
        static const QSet<QString> allowed{"S16LE", "S24LE", "S24_32LE", "S32LE", "F32LE",
                                           "S16BE", "S24BE", "S24_32BE", "S32BE", "F32BE"};
        if (!allowed.contains(desired.name)) {
            error = "Unsupported hardware sample format";
            return;
        }
        const auto params =
            QString(R"({ params = [ "audio.rate" %1 "audio.allowed-rates" "[ %1 ]" "audio.format" "%2" ] })")
                .arg(desired.rate)
                .arg(desired.name);
        if (original.isEmpty())
            original = sink.hardwareSettings;
        try {
            run("pw-cli", {"set-param", QString::number(sink.id), "Props", params});
        } catch (...) {
            target = {};
            throw;
        }
        if (current.valid() && (current.rate != desired.rate || current.bits < desired.bits))
            run("pw-cli", {"send-command", QString::number(sink.id), "Suspend", "{}"});
    }
};

QString strictIssue(const Node &source, const Node &sink, const Formats &modes) {
    const auto format = negotiated(source.format);
    if (!source.application() || source.channels() != 2 || sink.channels() != 2 || !source.outputs.contains("FL") ||
        !source.outputs.contains("FR") || !sink.inputs.contains("FL") || !sink.inputs.contains("FR"))
        return "Requires a stereo source and output";
    if (!format.valid() || !modes.contains(format.rate))
        return "Source rate unavailable on this output";
    if (configured(sink.name) && configured(sink.name) != format.rate)
        return "Fixed rate differs from source";
    if (!format.name.startsWith('F') && (format.bits > 24 || format.bits > modes.value(format.rate).bits))
        return "Output precision is too low";
    if (!source.unity(false) || !sink.unity(true))
        return "Muted or software gain is active";
    return {};
}

class Manager {
    Output outputs[2];
    Demand sharedDemand;
    QElapsedTimer time;
    QJsonObject lastState;
    qint64 statusTime = -10000;
    QString blocked;
    QString sessionId;

    QString direct(int slot, const Graph &graph, const QJsonObject &session, const Node *sink, qint64 now) {
        auto &output = outputs[slot];
        const auto *app = graph.identified(session["sourceToken"].toString());
        const auto *gate = graph.named(nodeName(slot));
        const auto key = session["key"].toString();
        if (sessionId != key) {
            sessionId = key;
            blocked.clear();
            output.follower.reset();
            gate = nullptr;
        }
        const bool same = sink && app && sink->token == session["sinkToken"].toString();
        // First remove all competing links, including auto-restored links.
        bool changed = false;
        for (const auto &link : graph.links) {
            const bool source = app && link.source == app->id;
            const bool dest = sink && link.target == sink->id;
            const bool onGate = gate && (link.source == gate->id || link.target == gate->id);
            if (!source && !dest && !onGate)
                continue;
            if (same && gate && output.follower && output.follower->bits) {
                bool expected = false;
                for (const auto &channel : QStringList{"FL", "FR"}) {
                    if ((link.from == app->outputs.value(channel, -1) &&
                         link.to == gate->inputs.value(channel, -1)) ||
                        (link.from == gate->outputs.value(channel, -1) &&
                         link.to == sink->inputs.value(channel, -1)))
                        expected = true;
                }
                if (expected)
                    continue;
                if (output.follower->open)
                    blocked = "A competing connection interrupted direct playback";
            }
            if (output.follower)
                output.follower->open = false;
            unlink(link);
            changed = true;
        }
        if (!same)
            blocked = "Stream or device replaced · end session and select again";
        if (!blocked.isEmpty()) {
            output.follow(slot, 0, 0);
            return blocked;
        }
        if (changed)
            return "Isolating playback";
        if (!app->running && app->format.isEmpty()) {
            if (output.follower)
                output.follower->open = false;
            return "Waiting for playback";
        }
        const auto issue = strictIssue(*app, *sink, output.modes);
        if (!issue.isEmpty()) {
            output.follow(slot, 0, 0);
            return blocked = issue;
        }
        const int hz = negotiated(app->format).rate;
        const auto desired = output.modes.value(hz);
        output.request(*sink, desired, hz, now);
        if (!output.error.isEmpty()) {
            output.follow(slot, 0, 0);
            return blocked = output.error;
        }
        if (!output.follower || output.follower->rate != hz || !output.follower->bits)
            gate = nullptr;
        output.follow(slot, hz, desired.bits);
        auto &filter = *output.follower;
        if (!gate)
            return "Preparing direct playback";
        if (filter.incompatible) {
            filter.open = false;
            return blocked = "Samples exceed output precision";
        }
        for (const auto &channel : QStringList{"FL", "FR"}) {
            if (!gate->inputs.contains(channel) || !gate->outputs.contains(channel))
                return "Preparing direct playback";
            int from = app->outputs.value(channel), in = gate->inputs.value(channel);
            int out = gate->outputs.value(channel), to = sink->inputs.value(channel);
            if (!graph.connected(from, in)) {
                filter.open = false;
                join(from, in);
                changed = true;
            }
            if (!graph.connected(out, to)) {
                filter.open = false;
                join(out, to);
                changed = true;
            }
        }
        if (changed)
            return "Checking direct path";
        const auto device = sink->active();
        // A follower device can need adaptive rate conversion even at the
        // nominal graph rate. Require the selected hardware to drive the graph.
        // PipeWire can omit node.driver-id on the driver itself. Both
        // followers must identify the selected output as their driver.
        const bool verified = device.rate == hz && device.bits >= desired.bits &&
                              sink->driver() == sink->id && app->driver() == sink->id && gate->driver() == sink->id &&
                              filter.observed == hz && app->running;
        filter.open = verified;
        if (!app->running)
            return "Paused · output reserved";
        if (!verified)
            return "Blocked · waiting for a matching hardware clock";
        return "Bit-perfect · " + app->name;
    }

  public:
    Manager() { time.start(); }
    void failClosed() {
        for (auto &o : outputs)
            if (o.follower)
                o.follower->open = false;
    }
    void reconcile() {
        const auto now = time.elapsed();
        const auto names = outputTargets(readText(configPath())).mid(0, 2);
        if (names.size() != 2)
            return;
        FileLock lock(runtimeDir() + "/audio-matrix-format-edit.lock");
        const auto session = reservation();
        const int strict = names.indexOf(session["output"].toString());
        auto graph = Graph(dumpGraph());
        if (session["exit"].toBool()) {
            failClosed();
            if (strict >= 0)
                outputs[strict].follower.reset();
            restore(graph, session);
            sessionId.clear();
            return;
        }
        if (synchronizeSends(graph, session))
            graph = Graph(dumpGraph());
        // Restore the previous device before taking a fresh snapshot for a
        // swapped slot. Overrides are scoped to this output selection.
        bool released = false;
        for (int i : {0, 1}) {
            auto &output = outputs[i];
            const auto *previous = graph.identified(output.token);
            if (previous && previous->name != names[i] && !output.original.isEmpty()) {
                output.release(previous);
                released = true;
            }
        }
        if (released)
            graph = Graph(dumpGraph());
        const Node *sinks[2]{};
        int rates[2]{}, demand[2]{}, fixed[2]{};
        QSet<int> paths[2];
        for (int i : {0, 1}) {
            const auto *sink = sinks[i] = graph.named(names[i]);
            auto &output = outputs[i];
            output.bind(sink);
            if (strict == i)
                continue;
            if (!sink || output.modes.isEmpty())
                continue;
            paths[i] = graph.sources(sink->id);
            demand[i] = output.demand.update(graph.demand(paths[i]), now);
            fixed[i] = configured(names[i]);
            rates[i] = fixed[i] ? fixed[i] : selectRate(output.modes, demand[i]);
        }
        // Nodes already joined through a common bus, A2 or an external patch
        // share one driver. Hardware fallbacks never raise the source mix.
        const bool shared = strict < 0 && sinks[0] && sinks[1] &&
                            (paths[0].intersects(paths[1]) || sinks[0]->driver() == sinks[1]->driver());
        // Maintain a separate high-water mark for the common graph. A player
        // finishing on A0 must not switch the clock during an ongoing A1 call.
        const int sharedRate =
            shared ? sharedDemand.update(std::max(graph.demand(paths[0]), graph.demand(paths[1])), now) : 0;
        if (!shared)
            sharedDemand = {};
        QJsonObject state;
        for (int i : {0, 1}) {
            auto &output = outputs[i];
            const auto *sink = sinks[i];
            QString message;
            if (strict == i) {
                message = direct(i, graph, session, sink, now);
            } else if (sink && rates[i]) {
                const int mix = std::clamp(shared && sharedRate ? sharedRate : rates[i], 8000, 192000);
                if (!output.modes.contains(rates[i])) {
                    message = "Saved rate unavailable";
                    output.follow(i, 0, 0);
                } else {
                    output.request(*sink, output.modes.value(rates[i]), mix, now);
                    output.follow(i, mix, 0);
                    const auto *pin = graph.named(nodeName(i));
                    if (pin && pin->inputs.contains("FL") && sink->outputs.contains("FL")) {
                        const int from = sink->outputs["FL"], to = pin->inputs["FL"];
                        if (!graph.connected(from, to))
                            join(from, to, true);
                    }
                    if (!output.error.isEmpty())
                        message = output.error;
                    else if (output.follower->observed && output.follower->observed != mix)
                        message = "Mixer running at " + label(output.follower->observed);
                    else if (demand[i] && (mix != rates[i] || demand[i] != mix))
                        message = "Resampling · mixer " + label(mix);
                }
            } else {
                output.follow(i, 0, 0);
                output.release(sink);
                output.target = {};
            }
            auto actual = sink ? sink->active() : Format{};
            if (strict == i && !message.startsWith("Bit-perfect") && !message.startsWith("Blocked"))
                message = "Strict · " + message;
            state[names[i]] = QJsonObject{{"actual", deviceText(actual)},
                                          {"message", message},
                                          {"strict", strict == i},
                                          {"rate", rates[i]},
                                          {"mix", output.follower ? output.follower->observed.load() : 0}};
        }
        if (state != lastState || now - statusTime >= 3000) {
            save(stateFile(), state);
            statusTime = now;
            lastState = state;
        }
    }
};

int watch() {
    FileLock owner(lockFile(), true);
    if (!owner.locked())
        return 0;
    Manager manager;
    QProcess monitor;
    monitor.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    monitor.start("pw-dump", {"-m", "-N"});
    if (!monitor.waitForStarted())
        throw Error("Could not monitor the playback graph.");
    QTimer settle, periodic;
    QFileSystemWatcher settings;
    QDir().mkpath(settingsDir() + "/LocalAudio");
    settings.addPath(settingsDir() + "/LocalAudio");
    // A stable directory watch catches the atomic rename of the request.
    settings.addPath(runtimeDir());
    QByteArray lastRequest;
    auto changed = [&](const QString &path) {
        if (path == runtimeDir()) {
            QFile signal(wakeFile());
            if (!signal.open(QIODevice::ReadOnly))
                return;
            const auto value = signal.readAll();
            if (value == lastRequest)
                return;
            lastRequest = value;
        }
        settle.start(30);
    };
    QObject::connect(&settings, &QFileSystemWatcher::directoryChanged, changed);
    settle.setSingleShot(true);
    auto refresh = [&] {
        try {
            manager.reconcile();
        } catch (const std::exception &e) {
            manager.failClosed();
            qWarning("Audio format check failed: %s", e.what());
        }
    };
    QObject::connect(&monitor, &QProcess::readyReadStandardOutput, [&] {
        const auto event = monitor.readAllStandardOutput();
        // Our own pw-dump queries add and remove Client objects. Ignore them.
        if (!settle.isActive() && (event.contains(":Node") || event.contains(":Link") || event.contains(":Port")))
            settle.start(90);
    });
    QObject::connect(&monitor, &QProcess::finished, [] { QCoreApplication::exit(1); });
    QObject::connect(&settle, &QTimer::timeout, refresh);
    QObject::connect(&periodic, &QTimer::timeout, refresh);
    periodic.start(1800);
    settle.start(1);
    return QCoreApplication::exec();
}
} // namespace
} // namespace Playback
int formatsCommand(const QStringList &args) {
    using namespace Playback;
    if (args == QStringList{"watch"})
        return watch();
    if (args.size() < 2 || !isHardwareOutput(args[1]))
        throw Error("Expected a physical output.");
    const auto op = args[0], device = args[1];
    auto names = outputTargets(readText(configPath())).mid(0, 2);
    const int slot = names.indexOf(device);
    if (slot < 0)
        throw Error("Output is no longer selected.");
    FileLock lock(runtimeDir() + "/audio-matrix-format-edit.lock");
    auto session = reservation();
    if (op == "exit" && session["output"].toString() == device) {
        session["exit"] = true;
        save(reservationPath(), session);
        writeText(wakeFile(), "exit");
        return 0;
    }
    const Graph graph(dumpGraph());
    const auto *sink = graph.named(device);
    if (op == "info") {
        auto info = sink ? details(graph, *sink) : QJsonObject{{"actual", "Offline"}};
        info["reserved"] = session.value("output").toString() == device;
        info["busy"] = !session.isEmpty();
        printJson(info);
        return 0;
    }
    if (!sink || sink->capabilities().isEmpty())
        throw Error("No verified PCM formats for this device.");
    if (!session.isEmpty() && (op != "set" || session["output"].toString() == device))
        throw Error("End the bit-perfect session before changing formats.");
    FileLock service(lockFile(), true);
    if (service.locked())
        throw Error("The Audio Matrix format service is offline.");
    if (op == "set" && args.size() == 3) {
        bool ok = false;
        const int rate = args[2].toInt(&ok);
        if (!ok || (rate && !sink->capabilities().contains(rate)))
            throw Error("Unsupported rate.");
        QSettings config(policyFile(), QSettings::IniFormat);
        config.setValue(device + "/rate", rate);
        config.sync();
        if (config.status() != QSettings::NoError)
            throw Error("Could not save output preference.");
        return 0;
    }
    if (op == "direct" && args.size() == 4 && args[3] == sink->token) {
        const auto *source = graph.identified(args[2]);
        if (!source || !source->application())
            throw Error("Stream changed. Choose the player again.");
        const auto saved = snapshot(graph, *source, *sink);
        save(reservationPath(),
             {{"output", device},
              {"app", source->name},
              {"tag", OutputSlotTags[slot]},
              {"sourceToken", source->token},
              {"sinkToken", sink->token},
              {"links", saved},
              {"key", QString::number(std::chrono::steady_clock::now().time_since_epoch().count())}});
        writeText(wakeFile(), reservation().value("key").toString());
        return 0;
    }
    throw Error("Output changed. Select it again.");
}
} // namespace Matrix
