// The broker owns only the local control socket. A separate worker per caller
// contains their filter graph and external code, and exits with its owner.
#include "../participant_profile.h"
#include "../voice/participant_dsp.h"
#include "../voice/participant_deep.h"
#include <QCoreApplication>
#include <QDir>
#include <QLibrary>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QProcess>
#include <QSet>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <csignal>
#include <fcntl.h>
#include <memory>
#include <pipewire/impl.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace {
QString runtime() { return QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation); }
QString infoFile(const QString &id) { return runtime() + "/audio-matrix-participants/" + id + ".json"; }

struct Graph {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    spa_hook listener{}, coreListener{};
    QHash<uint32_t, QString> nodes;
    QSet<uint32_t> sinks;
    QHash<uint32_t, QPair<uint32_t, uint32_t>> links;
    std::atomic<bool> failed{false};
    bool running = false;
    QString sink, source;
    bool start(const QString &target, const QString &library, const QString &id) {
        source = "fluxer-user-" + id;
        sink = target;
        pw_init(nullptr, nullptr);
        loop = pw_thread_loop_new("participant", nullptr);
        if (!loop)
            return false;
        context = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0);
        if (!context || !(core = pw_context_connect(context, nullptr, 0)) ||
            !(registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0)))
            return false;
        static const auto coreEvents = [] {
            pw_core_events e{};
            e.version = PW_VERSION_CORE_EVENTS;
            e.error = [](void *data, uint32_t id, int, int error, const char *) {
                if (id == PW_ID_CORE && (error == -EPIPE || error == -ECONNRESET))
                    static_cast<Graph *>(data)->failed = true;
            };
            return e;
        }();
        pw_core_add_listener(core, &coreListener, &coreEvents, this);
        static const auto events = [] {
            pw_registry_events e{};
            e.version = PW_VERSION_REGISTRY_EVENTS;
            e.global = [](void *data, uint32_t id, uint32_t, const char *type, uint32_t,
                          const spa_dict *props) {
                auto &g = *static_cast<Graph *>(data);
                if (!props)
                    return;
                auto get = [&](const char *key) { return QString::fromUtf8(spa_dict_lookup(props, key)); };
                if (!strcmp(type, PW_TYPE_INTERFACE_Node)) {
                    g.nodes[id] = get(PW_KEY_NODE_NAME);
                    if (get(PW_KEY_MEDIA_CLASS) == "Audio/Sink")
                        g.sinks.insert(id);
                } else if (!strcmp(type, PW_TYPE_INTERFACE_Link))
                    g.links[id] = {get(PW_KEY_LINK_OUTPUT_NODE).toUInt(), get(PW_KEY_LINK_INPUT_NODE).toUInt()};
            };
            e.global_remove = [](void *data, uint32_t id) {
                auto &g = *static_cast<Graph *>(data);
                g.nodes.remove(id);
                g.sinks.remove(id);
                g.links.remove(id);
            };
            return e;
        }();
        pw_registry_add_listener(registry, &listener, &events, this);
        const QJsonArray stereo{"FL", "FR"};
        QJsonObject capture{{"node.name", sink},           {"node.description", "Audio Matrix · Voice input"},
                            {"media.class", "Audio/Sink"}, {"node.virtual", true},
                            {"priority.session", -1000},   {"node.link-group", sink},
                            {"audio.channels", 2},         {"audio.position", stereo},
                            {"node.pause-on-idle", true},  {"channelmix.upmix", false}};
        // Keep this filter chain alive while the graph replaces Chat. Without
        // linger, WirePlumber destroys the stream when its only target vanishes.
        QJsonObject output{{"node.name", sink + "_out"}, {"target.object", "bus_chat"},
                           {"node.dont-fallback", true}, {"node.dont-move", true},
                           {"node.linger", true},
                           {"node.passive", true},       {"node.link-group", sink},
                           {"audio.channels", 2},        {"audio.position", stereo},
                           {"channelmix.upmix", false},  {"stream.dont-remix", true}};
        QJsonObject node{
            {"type", "ladspa"}, {"name", "voice"}, {"plugin", library}, {"label", "audio_matrix_participant"}};
        QJsonObject config{{"audio.rate", 48000},
                           {"filter.graph", QJsonObject{{"nodes", QJsonArray{node}}}},
                           {"capture.props", capture},
                           {"playback.props", output}};
        auto args = QJsonDocument(config).toJson(QJsonDocument::Compact);
        if (!pw_context_load_module(context, "libpipewire-module-filter-chain", args.constData(), nullptr))
            return false;
        running = pw_thread_loop_start(loop) >= 0;
        return running;
    }
    bool connected() {
        pw_thread_loop_lock(loop);
        int count = 0;
        bool wrong = false;
        QSet<uint32_t> writers;
        const auto input = nodes.key(sink, PW_ID_ANY);
        for (auto link : std::as_const(links)) {
            if (link.second == input && nodes.value(link.first) == source)
                writers.insert(link.first);
            if (nodes.value(link.first) != sink + "_out")
                continue;
            if (nodes.value(link.second) == "bus_chat")
                ++count;
            else
                wrong = true;
        }
        // An old routing service can restore a standalone cable directly
        // to Chat, bypassing both effects and mute. Only a writer already
        // linked to this caller's private sink belongs to us. A standalone
        // stream with the same username or ID must keep its own routes.
        if (!writers.isEmpty()) {
            for (auto it = links.cbegin(); it != links.cend(); ++it) {
                if (writers.contains(it->first) && it->second != input && sinks.contains(it->second))
                    pw_registry_destroy(registry, it.key());
            }
        }
        const bool ready = !wrong && count >= 2 && input != PW_ID_ANY;
        pw_thread_loop_unlock(loop);
        return ready;
    }
    ~Graph() {
        if (running)
            pw_thread_loop_stop(loop);
        if (registry)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        if (core)
            pw_core_disconnect(core);
        if (context)
            pw_context_destroy(context);
        if (loop)
            pw_thread_loop_destroy(loop);
    }
};

struct Processing {
    ParticipantDsp dsp;
    std::atomic<float> gain{0};
    std::atomic<bool> connected{false};
    std::atomic<bool> active{false};
    std::atomic<unsigned> callbacks{0};
    void render(float *left, float *right, unsigned frames) {
        if (active.load()) {
            callbacks.fetch_add(1);
            dsp.process(left, right, frames, connected.load() && gain.load() > 0);
            callbacks.fetch_add(1);
        }
        // Apply mute last, even if a plugin generates noise or has a tail.
        const float level = connected.load() ? gain.load() : 0.f;
        for (float *p : {left, right}) {
            for (unsigned i = 0; i < frames; i++)
                p[i] = level && std::isfinite(p[i]) ? std::clamp(p[i] * level, -1.f, 1.f) : 0.f;
        }
    }
};
Processing *current = nullptr;
volatile std::sig_atomic_t stopping = 0;
int worker(const QString &id, const QString &sink, bool safe) {
    // Native plugins sometimes write to stdout. Keep the control channel separate.
    int fd = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    if (fd < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
        return 1;
    auto *control = fdopen(fd, "w");
    if (!control)
        return 1;
    std::signal(SIGTERM, [](int) { stopping = 1; });
    const auto parent = getppid();
    if (parent <= 1 || prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() != parent)
        return 1;
    const auto bin = QCoreApplication::applicationDirPath();
    auto file = QFileInfo(bin + "/participant-filter.so").canonicalFilePath();
    if (file.isEmpty())
        file = QFileInfo(bin + "/../lib/audio-matrix/participant-filter.so").canonicalFilePath();
    QLibrary plugin(file);
    using Bind = void (*)(void (*)(float *, float *, unsigned));
    auto bind = reinterpret_cast<Bind>(plugin.resolve("audio_matrix_set_participant_renderer"));
    if (!bind)
        return 2;
    Processing processor;
    current = &processor;
    bind([](float *l, float *r, unsigned n) { current->render(l, r, n); });
    Graph graph;
    if (!graph.start(sink, file, id))
        return 3;
    QJsonObject previous;
    QByteArray last;
    bool valid = false;
    QString warning;
    QTimer timer;
    unsigned seen = 0;
    int stalled = 0, heartbeat = 0;
    auto poll = [&] {
        if (stopping) {
            QCoreApplication::quit();
            return;
        }
        // Idle sinks have an even counter. A callback stuck in third-party
        // code never advances past its odd counter. Let the broker retry dry.
        const auto count = processor.callbacks.load();
        stalled = (count & 1u) && count == seen ? stalled + 1 : 0;
        seen = count;
        if (stalled > 25)
            std::_Exit(5);
        if (graph.failed) {
            QCoreApplication::exit(4);
            return;
        }
        const auto profile = ParticipantProfile::load(id);
        if (!profile) {
            valid = false;
            processor.gain = 0.f;
            warning = "Saved settings unavailable. Voice paused.";
        } else if (!valid || *profile != previous) {
            valid = true;
            const bool muted = (*profile)["muted"].toBool();
            if (muted != previous["muted"].toBool()) processor.dsp.resetCues();
            if (muted)
                processor.gain = 0.f;
            auto next = *profile;
            // A native worker failure can also come from the optional
            // denoiser. Do not reload it when recovering this caller.
            if (safe) {
                next["plugins"] = QJsonArray{};
                next.remove("vocalCues");
                if (next["denoise"] == "deep")
                    next["denoise"] = "rnnoise";
            }
            auto effects = [](QJsonObject value) {
                value.remove("muted");
                value.remove("volume");
                return value;
            };
            if (previous.isEmpty() || effects(previous) != effects(*profile)) {
                processor.active = processor.dsp.configure(next);
            }
            previous = *profile;
            processor.gain = muted ? 0.f : float(std::pow(10., next["volume"].toDouble() / 20.));
        }
        if (valid) {
            auto warnings = processor.dsp.warnings();
            if (safe) {
                warnings.prepend("Voice processing restarted. External effects bypassed for this call.");
                if (previous.value("vocalCues")["enabled"].toBool())
                    warnings.append("Vocal Cues bypassed for this call.");
                if (previous["denoise"] == "deep")
                    warnings.append("DeepFilterNet bypassed. Using RNNoise.");
            }
            if (!processor.active)
                warnings.append("Voice effects unavailable. Playing without effects.");
            warning = warnings.join(" · ");
        }
        const bool connected = valid && graph.connected();
        if (processor.connected.exchange(connected) != connected) processor.dsp.resetCues();
        if (valid && !processor.connected)
            warning = "Waiting for Chat";
        const auto line =
            QJsonDocument(QJsonObject{{"ready", processor.connected.load()}, {"warning", warning},
                                      {"cueModel", processor.dsp.cueModel()}})
                .toJson(QJsonDocument::Compact);
        if (line != last || ++heartbeat >= 16) {
            heartbeat = 0;
            last = line;
            fprintf(control, "%s\n", line.constData());
            fflush(control);
        }
    };
    QObject::connect(&timer, &QTimer::timeout, poll);
    timer.start(60);
    return QCoreApplication::exec();
}

struct Caller : QObject {
    QString id, username, sink, warning;
    QLocalSocket *owner;
    QProcess process;
    bool ready = false, safe = false;
    int cueModel = -1;
    int attempts = 0;
    QTimer watchdog;
    Caller(QString key, QString name, QLocalSocket *socket)
        : id(std::move(key)), username(std::move(name)), owner(socket) {
        watchdog.setSingleShot(true);
        watchdog.setInterval(5000);
        connect(&watchdog, &QTimer::timeout, &process, &QProcess::kill);
        connect(&process, &QProcess::readyReadStandardOutput, this, [this] {
            while (process.canReadLine()) {
                auto value = QJsonDocument::fromJson(process.readLine()).object();
                if (!value["ready"].isBool())
                    continue;
                watchdog.start();
                if (ready == value["ready"].toBool() && warning == value["warning"].toString() &&
                    cueModel == value["cueModel"].toInt(-1))
                    continue;
                cueModel = value["cueModel"].toInt(-1);
                ready = value["ready"].toBool();
                warning = value["warning"].toString();
                publish();
            }
        });
        connect(&process, &QProcess::readyReadStandardError, this, [this] { process.readAllStandardError(); });
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            watchdog.stop();
            ready = false;
            warning = "Participant processing stopped. Voice paused.";
            publish();
            safe = safe || code == 5 || status == QProcess::CrashExit;
            if (++attempts <= 4)
                QTimer::singleShot(250 * attempts, this, [this] { start(); });
        });
        start();
    }
    ~Caller() override {
        process.disconnect(this);
        if (process.state() != QProcess::NotRunning) {
            process.terminate();
            if (!process.waitForFinished(200)) {
                process.kill();
                process.waitForFinished(200);
            }
        }
        QFile::remove(infoFile(id));
    }
    void start() {
        cueModel = -1;
        sink = "matrix_participant_" + QUuid::createUuid().toString(QUuid::Id128);
        watchdog.start();
        process.start(QCoreApplication::applicationFilePath(),
                      {"--worker", id, sink, safe ? "safe" : "normal"});
        publish();
    }
    void publish() {
        if (owner->state() == QLocalSocket::ConnectedState) {
            owner->write(
                QJsonDocument(QJsonObject{{"op", "route"}, {"id", id}, {"target", ready ? sink : QString{}}})
                    .toJson(QJsonDocument::Compact) +
                '\n');
        }
        QSaveFile out(infoFile(id));
        if (out.open(QIODevice::WriteOnly)) {
            QJsonObject info{{"id", id},
                             {"username", username},
                             {"pid", QCoreApplication::applicationPid()},
                             {"status", !ready              ? "waiting"
                                        : warning.isEmpty() ? "ready"
                                                            : "warning"},
                             {"warning", warning}, {"cueModel", cueModel}};
            out.write(QJsonDocument(info).toJson(QJsonDocument::Compact));
            out.commit();
        }
    }
};

int broker() {
    auto name = runtime() + "/audio-matrix-participants-v1.sock";
    QLockFile lock(name + ".lock");
    if (!lock.tryLock(0))
        return 1;
    QDir directory(runtime() + "/audio-matrix-participants");
    if (!directory.mkpath("."))
        return 1;
    for (const auto &file : directory.entryList({"*.json"}, QDir::Files))
        directory.remove(file);
    QLocalServer server;
    QHash<QString, std::shared_ptr<Caller>> calls;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(name);
    if (!server.listen(name))
        return 1;
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&] {
        while (auto *client = server.nextPendingConnection()) {
            client->setReadBufferSize(4097);
            QObject::connect(client, &QLocalSocket::disconnected, &server, [&, client] {
                calls.removeIf([&](auto entry) { return entry.value()->owner == client; });
                client->deleteLater();
            });
            QObject::connect(client, &QLocalSocket::readyRead, &server, [&, client] {
                while (client->canReadLine()) {
                    auto request = QJsonDocument::fromJson(client->readLine()).object();
                    const auto op = request["op"].toString();
                    if (op == "hello" && request["v"].toInt() == 1) {
                        client->setProperty("v1", true);
                        client->write("{\"op\":\"hello\",\"v\":1}\n");
                        continue;
                    }
                    auto id = request["id"].toString();
                    if (!client->property("v1").toBool() || ParticipantProfile::path(id).isEmpty())
                        continue;
                    auto caller = calls.value(id);
                    if (caller && caller->owner != client)
                        continue;
                    if (op == "close") {
                        calls.remove(id);
                        continue;
                    }
                    if (op != "open")
                        continue;
                    const auto username = request["username"].toString().left(96);
                    if (caller) {
                        caller->username = username;
                        caller->publish();
                    } else if (calls.size() < 128)
                        calls.insert(id, std::make_shared<Caller>(id, username, client));
                }
                if (client->bytesAvailable() > 4096)
                    client->abort();
            });
        }
    });
    return QCoreApplication::exec();
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 2 && app.arguments().at(1) == "--caller-denoiser")
        return ParticipantDeep::serve();
    const auto args = app.arguments();
    if (args.size() == 5 && args[1] == "--worker")
        return worker(args[2], args[3], args[4] == "safe");
    return argc == 1 ? broker() : 2;
}
