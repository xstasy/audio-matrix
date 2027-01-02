// One persistent filter host. Every bus and send has its own lifetime, so
// changing an unrelated route never tears down a call or an active player.
#include "live_graph.h"
#include "mic_insert.h"
#include "chat_host.h"
#include "common.h"
#include "devices.h"
#include "discord_a2.h"
#include "formats.h"
#include "nodes_engine.h"
#include "../layout.h"
#include "../panel/delay_settings.h"
#include "../voice/voice_gate.h"

#include <pipewire/impl.h>
#include <pipewire/pipewire.h>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <functional>
#include <memory>

namespace Matrix {
namespace {
using MatrixLayout::Bus;
using MatrixLayout::Layout;
constexpr auto discordKey = "audio.matrix.discord.a2";
constexpr auto maxRequest = 1024 * 1024;
constexpr int sendSettleMs = 150;
QString socketPath() {
    return runtimeDir() + "/audio-matrix-graph-v7.sock";
}
QByteArray json(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

struct LoopLock {
    pw_thread_loop *loop;
    explicit LoopLock(pw_thread_loop *l) : loop(l) { pw_thread_loop_lock(loop); }
    ~LoopLock() { pw_thread_loop_unlock(loop); }
};

class Host {
    struct Filter {
        pw_impl_module *module = nullptr;
        spa_hook listener{};
        QTimer *repair = nullptr;
        QElapsedTimer lastRetry;
        static void destroyed(void *data) {
            auto *filter = static_cast<Filter *>(data);
            filter->module = nullptr;
            spa_hook_remove(&filter->listener);
            // PipeWire calls this on its loop thread. Rebuild on the graph
            // thread, after both endpoints have left the registry.
            if (filter->repair)
                QMetaObject::invokeMethod(filter->repair, "start", Qt::QueuedConnection);
        }
        ~Filter() {
            if (module) {
                repair = nullptr; // Intentional removal, including layout rollback.
                pw_impl_module_destroy(module);
            }
        }
    };
    struct Sink {
        pw_impl_node *node = nullptr;
        pw_proxy *proxy = nullptr;
        ~Sink() {
            if (proxy)
                pw_proxy_destroy(proxy);
            if (node)
                pw_impl_node_destroy(node);
        }
    };
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    std::unique_ptr<MicInsert> mic;
    QHash<QString, std::shared_ptr<Filter>> filters;
    QHash<QString, std::shared_ptr<Sink>> sinks;

  public:
    QTimer repairTimer;
    Host() {
        repairTimer.setInterval(sendSettleMs);
        repairTimer.setSingleShot(true);
        pw_init(nullptr, nullptr);
        loop = pw_thread_loop_new("audio-matrix", nullptr);
        if (loop)
            context = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0);
        if (context)
            core = pw_context_connect(context, nullptr, 0);
        if (core)
            mic = std::make_unique<MicInsert>(core);
        if (!core || pw_thread_loop_start(loop) < 0)
            throw Error("Cannot connect the Audio Matrix graph to PipeWire.");
    }
    ~Host() {
        pw_thread_loop_stop(loop);
        mic.reset();
        filters.clear();
        sinks.clear();
        pw_core_disconnect(core);
        pw_context_destroy(context);
        pw_thread_loop_destroy(loop);
    }

    QSet<QString> lostSends() {
        LoopLock lock(loop);
        QSet<QString> lost;
        for (auto it = filters.cbegin(); it != filters.cend(); ++it) {
            const auto &filter = *it.value();
            // A persistently failing module must not start a reload loop.
            if (!filter.module && filter.repair &&
                (!filter.lastRetry.isValid() || filter.lastRetry.hasExpired(5000)))
                lost.insert(it.key());
        }
        return lost;
    }

    void load(const QString &name, const QJsonObject &args, bool retry = false) {
        static const pw_impl_module_events events{PW_VERSION_IMPL_MODULE_EVENTS, Filter::destroyed, nullptr,
                                                  nullptr, nullptr};
        const auto bytes = json(args);
        LoopLock lock(loop);
        auto filter = std::make_shared<Filter>();
        if (name.startsWith("bus_"))
            filter->repair = &repairTimer;
        if (retry)
            filter->lastRetry.start();
        filter->module =
            pw_context_load_module(context, "libpipewire-module-filter-chain", bytes.constData(), nullptr);
        if (!filter->module)
            throw Error("Could not load filter " + name);
        pw_impl_module_add_listener(filter->module, &filter->listener, &events, filter.get());
        filters.insert(name, std::move(filter));
    }

    void create(QJsonObject props) {
        props["audio.matrix.owner"] = "audio-matrix";
        const auto name = props["node.name"].toString();
        const auto bytes = json(props);
        LoopLock lock(loop);
        auto *factory = pw_context_find_factory(context, "adapter");
        if (!factory)
            throw Error("The PipeWire adapter factory is unavailable.");
        auto sink = std::make_shared<Sink>();
        sink->node = static_cast<pw_impl_node *>(
            pw_impl_factory_create_object(factory, nullptr, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE,
                                          pw_properties_new_string(bytes.constData()), PW_ID_ANY));
        if (!sink->node)
            throw Error("Could not create channel " + name);
        sink->proxy = pw_core_export(core, PW_TYPE_INTERFACE_Node, nullptr, sink->node, 0);
        if (!sink->proxy)
            throw Error("Could not publish channel " + name);
        sinks.insert(name, std::move(sink));
    }

    void rename(const Bus &bus) {
        LoopLock lock(loop);
        auto sink = sinks.value(bus.endpoint());
        if (!sink)
            return; // Legacy server-owned sink. Its next startup uses the new label.
        const auto label = bus.name.toUtf8();
        const spa_dict_item item{"node.description", label.constData()};
        const spa_dict props = SPA_DICT_INIT(&item, 1);
        if (pw_impl_node_update_properties(sink->node, &props) < 0)
            throw Error("Could not rename " + bus.endpoint());
    }

    bool owns(const QString &name) const { return sinks.contains(name); }
    PublishedBus publishedBus(const QString &name) {
        LoopLock lock(loop);
        const auto sink = sinks.value(name);
        if (!sink)
            return {PW_ID_ANY, 0, 0};
        const auto *info = pw_impl_node_get_info(sink->node);
        return {pw_proxy_get_bound_id(sink->proxy), info->n_input_ports, info->n_output_ports};
    }
    void drop(const QString &name) {
        LoopLock lock(loop);
        filters.remove(name);
        sinks.remove(name);
    }
};

using Nodes = QMap<QString, QJsonObject>;
Nodes snapshot(const QJsonArray &objects = dumpGraph()) {
    Nodes result;
    for (const auto &item : objects) {
        const auto object = item.toObject();
        if (object["type"] != "PipeWire:Interface:Node")
            continue;
        const auto info = object["info"].toObject();
        auto props = info["props"].toObject();
        const auto name = props["node.name"].toString();
        if (!name.startsWith("bus_") && name != "voice_in" && name != "voice_out")
            continue;
        if (result.contains(name))
            throw Error("Duplicate PipeWire endpoint " + name);
        props["id"] = object["id"];
        props["state"] = info["state"];
        result.insert(name, props);
    }
    return result;
}

// Restoring the default sink or Voice Mic can rebuild the EasyEffects
// pipelines. Their cleanup can request deletion of old numeric link IDs
// after PipeWire has already reassigned them to newly published ports.
struct EffectsStartup {
    QSet<qint64> clients;
    QString preferred;

    void inspect(const QJsonArray &objects, const Layout &layout) {
        for (const auto &value : objects) {
            const auto obj = value.toObject();
            const auto p = obj["info"].toObject()["props"].toObject();
            if (p["node.name"] == "easyeffects_source" || p["node.name"] == "easyeffects_sink") {
                const auto id = p["client.id"].toInteger(-1);
                if (id >= 0)
                    clients.insert(id);
            }
            if (obj["type"] != "PipeWire:Interface:Metadata")
                continue;
            for (const auto &entry : obj["metadata"].toArray()) {
                const auto m = entry.toObject();
                if (m["subject"].toInteger(-1) == 0 && m["key"] == "default.configured.audio.sink")
                    preferred = m["value"].toObject()["name"].toString();
            }
        }
        if (!preferred.startsWith("bus_") || layout.index(preferred.mid(4)) < 0)
            preferred = layout.buses.first().endpoint();
    }

    void settle() const {
        // Only watch effects-owned nodes and links. Unrelated app activity
        // must not hold up startup, even if the effects process misbehaves.
        QElapsedTimer total, quiet;
        total.start();
        QSet<qint64> last;
        do {
            QSet<qint64> serials;
            for (const auto &value : dumpGraph()) {
                const auto obj = value.toObject();
                if (obj["type"] != "PipeWire:Interface:Node" && obj["type"] != "PipeWire:Interface:Link")
                    continue;
                const auto props = obj["info"].toObject()["props"].toObject();
                if (clients.contains(props["client.id"].toInteger(-1)))
                    serials.insert(props["object.serial"].toInteger());
            }
            if (!quiet.isValid() || serials != last) {
                last = std::move(serials);
                quiet.start();
            } else if (quiet.elapsed() >= sendSettleMs) {
                return;
            }
            QThread::msleep(35);
        } while (total.elapsed() < 750);
        qWarning() << "EasyEffects links still changing during Audio Matrix startup";
    }
};

void verify(const QSet<QString> &expected, const QSet<QString> &absent = {},
            const std::function<void(const Nodes &)> &repair = {}) {
    QElapsedTimer timer;
    timer.start();
    QString problem;
    do {
        const auto nodes = snapshot();
        problem.clear();
        for (const auto &name : expected) {
            if (!nodes.contains(name) || nodes.value(name)["state"] == "error") {
                problem = name;
                break;
            }
        }
        for (const auto &name : absent)
            if (nodes.contains(name)) {
                problem = name;
                break;
            }
        if (problem.isEmpty())
            return;
        if (repair && timer.elapsed() >= sendSettleMs)
            repair(nodes);
        QThread::msleep(35);
    } while (timer.elapsed() < 2600);
    throw Error("PipeWire could not verify " + problem + ".");
}

QSet<QString> names(const Layout &layout) {
    QSet<QString> result{"voice_in", "voice_out"};
    if (layout.a2)
        result.insert("bus_stream");
    for (const auto &bus : layout.buses) {
        result.insert(bus.endpoint());
        for (int out = 0; out < 3; ++out) {
            if (!layout.enabled(out))
                continue;
            result.insert(bus.send(out));
            result.insert(bus.send(out).chopped(2) + "out");
        }
    }
    return result;
}

bool muted(const Bus &bus, int output) {
    QSettings settings(settingsDir() + "/LocalAudio/Mixer.ini", QSettings::IniFormat);
    const bool hold = output == 2 && bus.id != "game" && bus.id != "media";
    const bool result = settings.value(bus.send(output) + "/routeMuted", hold).toBool();
    if (settings.status() != QSettings::NoError)
        throw Error("Cannot read saved send mutes.");
    return result;
}

// Keep the exact configuration file as the source of device choices and
// microphone processing. Generate playback instances from the first send.
struct Templates {
    QJsonObject voice, send, sink;
    QStringList targets;
    Templates(const QString &buses, const QString &config) {
        const auto definitions = readText(buses);
        const auto objects = parseJson(definitions.mid(definitions.indexOf('=') + 1).toUtf8()).array();
        if (!objects.isEmpty())
            sink = objects.first().toObject()["args"].toObject();
        const auto source = filterConfig(readText(config));
        targets = outputTargets(source).mid(0, 2);
        const auto first = source.indexOf("\"libpipewire-module-filter-chain\"");
        const auto start = source.lastIndexOf('{', first);
        if (first < 0 || start < 0 || targets.size() != 2 ||
            sink["factory.name"] != "support.null-audio-sink")
            throw Error("Missing Audio Matrix channel templates.");
        const auto modules = parseJson("[" + source.mid(start).toUtf8()).array();
        for (const auto &entry : modules) {
            const auto args = entry.toObject()["args"].toObject();
            const auto input = args["capture.props"].toObject()["node.name"].toString();
            if (input == "voice_in")
                voice = args;
            if (input == "bus_game_maxwell_in")
                send = args;
        }
        if (voice.isEmpty() || send.isEmpty())
            throw Error("Missing Voice Mic or playback filter.");
        // LADSPA can hint at the maximum but cannot express a 95% default
        // within 0–99%. Supply it in memory for existing and new graphs.
        auto graph = voice["filter.graph"].toObject();
        auto nodes = graph["nodes"].toArray();
        for (auto item : nodes) {
            auto node = item.toObject();
            if (node["label"] != "audio_matrix_voice")
                continue;
            auto control = node["control"].toObject();
            if (!control.contains("vadThreshold"))
                control["vadThreshold"] = voice::VoiceGate::defaultPercent;
            node["control"] = control;
            item = node;
        }
        graph["nodes"] = nodes;
        voice["filter.graph"] = graph;
        targets.append("bus_stream");
    }

    QJsonObject playback(const Bus &bus, int output) const {
        auto result = send;
        const auto group = bus.send(output).chopped(3);
        const auto label = bus.name + " · A" + QString::number(output);
        result["node.description"] = label;
        result["media.name"] = label;
        auto capture = result["capture.props"].toObject();
        capture["node.name"] = group + "_in";
        capture["node.link-group"] = group;
        capture["target.object"] = bus.endpoint();
        // The format watcher connects only committed, unmuted sends. Never
        // let a temporary route start sharing a live app during Apply.
        capture["node.autoconnect"] = false;
        capture["adapter.auto-port-config"] = QJsonObject{{"mode", "dsp"}, {"position", "preserve"}};
        result["capture.props"] = capture;
        auto playback = result["playback.props"].toObject();
        playback["node.name"] = group + "_out";
        playback["node.link-group"] = group;
        playback["target.object"] = targets[output];
        result["playback.props"] = playback;
        auto graph = result["filter.graph"].toObject();
        auto nodes = graph["nodes"].toArray();
        auto pre = nodes.first().toObject();
        auto control = pre["control"].toObject();
        control["Mult"] = muted(bus, output) ? 0 : 1;
        control["route"] = bus.slot * 3 + output;
        pre["control"] = control;
        nodes[0] = pre;
        graph["nodes"] = nodes;
        result["filter.graph"] = graph;
        return result;
    }
};

bool activeShare() {
    for (const auto &entry : dumpGraph()) {
        const auto node = entry.toObject();
        if (node["type"] != "PipeWire:Interface:Node")
            continue;
        const auto props = node["info"].toObject()["props"].toObject();
        if (props["media.class"] == "Stream/Input/Audio" &&
            (props["node.name"] == "discord_capture" || props["application.name"] == "discord_capture"))
            return true;
    }
    return false;
}

void discordPolicy(bool enabled) {
    run("pw-metadata", {"-n", "default", "0", discordKey, enabled ? "true" : "false", "Spa:String"});
}

QJsonObject topology(const Layout &layout) {
    auto result = MatrixLayout::toJson(layout);
    result.remove("rules");
    return result;
}

class GraphService {
    Host host;
    Layout current;
    QString definitions, config;
    QMap<QString, QJsonValue> legacy;

    void repairSends(const Layout &layout, const Nodes &nodes) {
        const auto lost = host.lostSends();
        if (lost.isEmpty())
            return;
        const Templates t(definitions, config);
        for (const auto &bus : layout.buses) {
            for (int out = 0; out < 3; ++out) {
                const auto name = bus.send(out);
                if (!layout.enabled(out) || !lost.contains(name) || nodes.contains(name) ||
                    nodes.contains(name.chopped(2) + "out"))
                    continue;
                qWarning() << "Recreating dropped Audio Matrix send" << name;
                host.load(name, t.playback(bus, out), true);
            }
        }
    }

    void stage(const Layout &next, QStringList &created, bool boot = false) {
        const Templates t(definitions, config);
        const auto objects = dumpGraph();
        const auto existing = snapshot(objects);
        EffectsStartup effects;
        if (boot) {
            if (existing.contains("voice_in") || existing.contains("voice_out"))
                throw Error("A previous Audio Matrix filter host is still running.");
            effects.inspect(objects, next);
            host.load("voice_in", MicInsert::processed(t.voice));
            host.load("voice_out", MicInsert::output(t.voice));
        }
        for (int i = 0; i < 3; ++i)
            if (next.enabled(i) && (boot || !current.enabled(i)))
                MatrixMeters::restoreDelay(i, t.targets[i]);
        auto add = [&](QJsonObject sink) {
            const auto key = sink["node.name"].toString();
            if (existing.contains(key)) {
                const auto props = existing.value(key);
                const bool original = (key == "bus_stream" || Layout{}.index(key.mid(4)) >= 0);
                if (!boot || !original || props["media.class"] != "Audio/Sink" ||
                    props["factory.name"] != "support.null-audio-sink" ||
                    !props["monitor.channel-volumes"].toVariant().toBool() ||
                    props["priority.session"].toVariant().toInt() != sink["priority.session"].toInt() ||
                    props["audio.channels"].toVariant().toInt() != sink["audio.channels"].toInt())
                    throw Error("The name " + key + " is already in use.");
                legacy.insert(key, props["object.serial"]);
                return;
            }
            host.create(sink);
            created.append(key);
        };
        auto addBus = [&](const Bus &bus) {
            auto sink = t.sink;
            sink["node.name"] = bus.endpoint();
            sink["node.description"] = bus.name;
            add(sink);
        };
        if (!effects.clients.isEmpty()) {
            addBus(next.buses[next.index(effects.preferred.mid(4))]);
            verify({"voice_in", "voice_out", effects.preferred});
            effects.settle();
        }
        if (next.a2 && (boot || !current.a2))
            add(streamBus());
        for (const auto &bus : next.buses) {
            const bool fresh = boot || current.index(bus.id) < 0;
            if (fresh && (effects.clients.isEmpty() || bus.endpoint() != effects.preferred))
                addBus(bus);
            for (int out = 0; out < 3; ++out) {
                if (!next.enabled(out) || (!fresh && current.enabled(out)))
                    continue;
                const auto name = bus.send(out);
                if (existing.contains(name))
                    throw Error("The send " + name + " already exists.");
                host.load(name, t.playback(bus, out));
                created.append(name);
            }
        }
        // The event loop cannot deliver the repair timer while staging.
        verify(names(next), {}, [&](const Nodes &nodes) { repairSends(next, nodes); });
        // A node can be present even if individual ports disappeared during
        // publication. Never reconfigure a pre-existing sink during Apply.
        QHash<QString, PublishedBus> published;
        for (const auto &bus : next.buses)
            if (created.contains(bus.endpoint()))
                published.insert(bus.endpoint(), host.publishedBus(bus.endpoint()));
        if (!published.isEmpty()) {
            try {
                checkNewBusPorts(published);
            } catch (const Error &error) {
                qWarning() << "Could not inspect newly published Audio Matrix ports:" << error.what();
            }
        }
    }

    void retire(const Layout &previous, const Layout &next) {
        for (const auto &bus : previous.buses) {
            const bool removed = next.index(bus.id) < 0;
            for (int i = 0; i < 3; ++i)
                if (previous.enabled(i) && (removed || !next.enabled(i)))
                    host.drop(bus.send(i));
        }
        auto drop = [&](const QString &name) {
            if (host.owns(name))
                host.drop(name);
            else {
                const auto props = snapshot().value(name);
                if (!legacy.contains(name) || props["object.serial"] != legacy.value(name))
                    throw Error("The old channel was replaced. Please try again.");
                run("pw-cli", {"destroy", QString::number(props["id"].toInt())});
                legacy.remove(name);
            }
        };
        for (const auto &bus : previous.buses)
            if (next.index(bus.id) < 0)
                drop(bus.endpoint());
        if (previous.a2 && !next.a2)
            drop("bus_stream");
    }

  public:
    GraphService(QString buses, QString path) : definitions(std::move(buses)), config(std::move(path)) {
        QObject::connect(&host.repairTimer, &QTimer::timeout, &host.repairTimer, [this] {
            try {
                repairSends(current, snapshot());
            } catch (const std::exception &error) {
                qWarning() << "Could not restore Audio Matrix sends:" << error.what();
            }
        });
        current = MatrixLayout::load();
        QStringList started;
        stage(current, started, true);
        if (!current.a2)
            discordPolicy(false);
        else if (QFileInfo::exists(MatrixLayout::path()))
            discordPolicy(true);

        // Older source installs placed the static four-sink template in
        // the main PipeWire config. Keep its running nodes until logout,
        // but do not let that file resurrect a deleted bus at next boot.
        const auto dropIn = settingsDir() + "/pipewire/pipewire.conf.d/10-channels.conf";
        const QFileInfo existing(dropIn);
        if (existing.isFile() && !existing.isSymLink() &&
            existing.canonicalFilePath() != QFileInfo(definitions).canonicalFilePath() &&
            readText(dropIn) == readText(definitions) && !QFile::rename(dropIn, dropIn + ".disabled"))
            qWarning("Could not retire the static 10-channels.conf copy. Preserve its existing backup.");
    }

    void apply(const QJsonObject &request) {
        FileLock layoutLock(runtimeDir() + "/audio-matrix-layout.lock");
        const auto next = MatrixLayout::fromJson(request);
        if (!MatrixLayout::valid(next))
            throw Error("Invalid channel layout.");
        const auto saved = MatrixLayout::load();
        if (topology(saved) != topology(current))
            throw Error("The layout changed outside this service. Reopen the mixer.");
        current = saved;
        if (request.contains("config") && request["config"].toString() != config)
            throw Error("The installed backend uses another configuration.");
        if (QFileInfo::exists(MatrixLayout::path()) &&
            !MatrixLayout::valid(
                MatrixLayout::fromJson(parseJson(readText(MatrixLayout::path()).toUtf8()).object())))
            throw Error("The saved channel layout needs repair.");
        if (!QDir().mkpath(settingsDir() + "/LocalAudio"))
            throw Error("Cannot create settings directory.");
        FileLock rulesLock(settingsDir() + "/LocalAudio/Nodes.lock");
        FileLock micLock(runtimeDir() + "/audio-matrix-mic.lock");
        FileLock formatLock(runtimeDir() + "/audio-matrix-format-edit.lock");
        FileLock discordLock(runtimeDir() + "/audio-matrix-discord.lock");
        const auto reservation = Playback::reservation();
        if (!reservation.isEmpty()) {
            const int exclusive = reservation["tag"].toString() == "spdif" ? 1 : 0;
            if (!next.enabled(exclusive) || next.buses.size() != current.buses.size())
                throw Error("End bit-perfect playback before adding or removing a reserved route.");
            for (const auto &bus : current.buses)
                if (next.index(bus.id) < 0)
                    throw Error("This channel has a reserved route.");
        }
        QString old, replacement = request["replacement"].toString();
        for (const auto &bus : current.buses) {
            const int i = next.index(bus.id);
            if (i >= 0) {
                if (bus.slot != next.buses[i].slot)
                    throw Error("The channel slot changed unexpectedly.");
                continue;
            }
            if (!old.isEmpty() || next.index(replacement) < 0 || next.bySlot(bus.slot).slot >= 0)
                throw Error("Choose one replacement channel before removing a bus.");
            old = bus.endpoint();
            if (next.a2 && !muted(next.buses[next.index(replacement)], 2) && (!current.a2 || muted(bus, 2)) &&
                !request["confirmA2"].toBool())
                throw Error("Confirm that the replacement may send this playback to A2.");
        }
        if (current.a2 != next.a2) {
            if (activeShare())
                throw Error("End the active Discord screen share before changing A2.");
            if (QFileInfo::exists(runtimeDir() + "/audio-matrix-discord.pending"))
                throw Error("The Discord policy upgrade is pending. Finish the current call and retry after "
                            "the upgrade.");
        }

        QStringList created;
        std::function<void()> undo;
        bool discordChanged = false, renamed = false, retired = false;
        QSaveFile pending(MatrixLayout::path());
        const auto contents = QJsonDocument(MatrixLayout::toJson(next)).toJson();
        if (!pending.open(QIODevice::WriteOnly) || pending.write(contents) != contents.size() ||
            !pending.flush())
            throw Error("Could not stage channel settings.");
        try {
            stage(next, created);
            if (!old.isEmpty())
                undo = transferBus(old, "bus_" + replacement);
            for (const auto &bus : next.buses) {
                const auto index = current.index(bus.id);
                if (index >= 0 && bus.name != current.buses[index].name) {
                    renamed = true;
                    host.rename(bus);
                }
            }
            if (current.a2 != next.a2) {
                if (activeShare())
                    throw Error("End the active Discord screen share before changing A2.");
                discordChanged = true;
                changeDiscord(next.a2);
            }
            retired = true;
            retire(current, next);
            verify(names(next), names(current) - names(next));
            if (!pending.commit())
                throw Error("Could not save the new channel layout.");
            current = next;
        } catch (const std::exception &e) {
            const auto message = QString::fromUtf8(e.what());
            QStringList failures;
            auto rollback = [&](auto action) {
                try {
                    action();
                } catch (const std::exception &error) {
                    failures << QString::fromUtf8(error.what());
                }
            };
            if (retired)
                rollback([&] {
                    const auto original = current;
                    current = next;
                    QStringList restored;
                    try {
                        stage(original, restored);
                    } catch (...) {
                        current = original;
                        throw;
                    }
                    current = original;
                });
            if (undo)
                rollback(undo);
            if (renamed)
                rollback([&] {
                    for (const auto &bus : current.buses)
                        host.rename(bus);
                });
            if (discordChanged)
                rollback([&] { changeDiscord(current.a2); });
            for (auto it = created.crbegin(); it != created.crend(); ++it)
                host.drop(*it);
            QSet<QString> staged(created.cbegin(), created.cend());
            rollback([&] { verify(names(current), staged); });
            if (!failures.isEmpty())
                throw Error(message + " Rollback: " + failures.join(" "));
            throw;
        }
    }

    void changeDiscord(bool enabled) {
        // On opt-out stop the managed clock while its capture is still
        // protected. A failed stop must not release any private stream.
        if (enabled)
            discordPolicy(true);
        setDiscordPlayerEnabled(enabled);
        if (!enabled)
            discordPolicy(false);
    }
};
} // namespace

bool liveGraphRunning() {
    // The host owns the lock throughout startup, before it can listen.
    const auto lock = socketPath() + ".lock";
    return QFileInfo::exists(lock) && !FileLock(lock, true).locked();
}

int graphServiceCommand(const QStringList &args) {
    if (args.size() != 2)
        throw Error("Usage: graph-service BUSES CONFIG");
    FileLock owner(socketPath() + ".lock", true);
    if (!owner.locked())
        throw Error("The Audio Matrix graph is already running.");
    auto path = QFileInfo(args[1]).canonicalFilePath();
    if (path.isEmpty())
        throw Error("The mixer configuration is missing.");
    qputenv("AUDIO_MATRIX_CONFIG", path.toUtf8());
    const auto local = QCoreApplication::applicationDirPath();
    if (qEnvironmentVariableIsEmpty("LADSPA_PATH") && QFileInfo::exists(local + "/voice.so"))
        qputenv("LADSPA_PATH", QFile::encodeName(local));
    // Bind before any playback callbacks, and outlive every filter.
    chat::Host chatEffects;
    GraphService graph(args[0], path);
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(socketPath());
    if (!server.listen(socketPath()))
        throw Error(server.errorString());
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&] {
        while (auto *client = server.nextPendingConnection()) {
            client->setReadBufferSize(maxRequest + 1);
            QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
            QObject::connect(client, &QLocalSocket::readyRead, client, [client, &graph] {
                if (!client->canReadLine() && client->bytesAvailable() <= maxRequest)
                    return;
                QJsonObject reply;
                try {
                    if (client->bytesAvailable() > maxRequest)
                        throw Error("Layout is too large.");
                    const auto request = parseJson(client->readLine()).object();
                    graph.apply(request);
                    reply["ok"] = true;
                } catch (const std::exception &error) {
                    reply["error"] = QString::fromUtf8(error.what());
                }
                client->write(json(reply) + '\n');
                client->disconnectFromServer();
            });
            QTimer::singleShot(30000, client, &QLocalSocket::abort);
        }
    });
    return QCoreApplication::exec();
}

int layoutApplyCommand(const QStringList &args) {
    if (args.isEmpty() || args.size() > 2)
        throw Error("Usage: layout-apply LAYOUT [REPLACEMENT]");
    auto request = parseJson(args.first().toUtf8()).object();
    if (!MatrixLayout::valid(MatrixLayout::fromJson(request)))
        throw Error("Invalid channel layout.");
    request["replacement"] = args.value(1);
    request["config"] = configPath();
    QLocalSocket socket;
    socket.connectToServer(socketPath());
    if (!socket.waitForConnected(1500))
        throw Error("The live channel service is unavailable. The layout has not changed.");
    socket.write(json(request) + '\n');
    while (!socket.canReadLine() && socket.waitForReadyRead(25000)) {
    }
    if (!socket.canReadLine())
        throw Error("No reply from the channel service. Check the saved layout.");
    const auto reply = parseJson(socket.readLine()).object();
    if (!reply["ok"].toBool())
        throw Error(reply["error"].toString("Could not update the layout."));
    printJson(reply);
    return 0;
}
} // namespace Matrix
