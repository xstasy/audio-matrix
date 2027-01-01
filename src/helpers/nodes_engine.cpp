#include "nodes_engine.h"
#include "common.h"

#include <QJsonDocument>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>
#include <memory>
#include <tuple>
#include <unistd.h>

namespace Matrix {
namespace {
const QRegularExpression helperName(QStringLiteral("^matrix_patch_(\\d+)_(\\d+)_(in|out)$"));
const QStringList speakers{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};

QString identifier(const QJsonValue &value) {
    return value.isString() ? value.toString() : QString::number(value.toInteger());
}

qint64 number(const QJsonValue &value, qint64 fallback = 0) {
    if (!value.isString())
        return value.toInteger(fallback);
    bool ok = false;
    const auto parsed = value.toString().toLongLong(&ok);
    return ok ? parsed : fallback;
}

bool controlPort(const QJsonObject &props) {
    const auto dsp = props["format.dsp"].toString().toLower();
    return props["port.control"].toBool() || dsp.contains("midi") || dsp.contains("control");
}

bool ownsHelper(const QJsonObject &props) {
    return props["matrix.patch.converter"].toBool() && props["node.virtual"].toBool() && patchHelper(props);
}

bool matrixBus(const QJsonObject &props) {
    static const QRegularExpression bus(QStringLiteral("^bus_(game|chat|media|aux|x[0-9a-f]{12})$"));
    return props["audio.matrix.owner"] == "audio-matrix" && props["factory.name"] == "support.null-audio-sink" &&
           props["media.class"] == "Audio/Sink" && number(props["audio.channels"]) == speakers.size() &&
           bus.match(props["node.name"].toString()).hasMatch();
}

struct Graph {
    QJsonArray objects;
    QHash<qint64, QJsonObject> nodes, ports;
    QSet<qint64> idlePlayback;
    QHash<NodePair, QJsonObject> links;
    QHash<NodePair, NodePairs> between;
    QHash<QPair<QString, QString>, QMap<QString, qint64>> helpers;
    QHash<NodePair, NodePair> converters;

    explicit Graph(const QJsonArray &objects) : objects(objects) {
        QHash<QString, qint64> serials;
        for (const auto &entry : objects) {
            const auto obj = entry.toObject();
            const auto info = obj["info"].toObject();
            const auto props = info["props"].toObject();
            const auto kind = obj["type"].toString().section(':', -1);
            const auto id = number(obj["id"]);
            if (kind == "Node") {
                nodes.insert(id, props);
                if (props["media.class"] == "Stream/Output/Audio" &&
                    (info["state"] == "idle" || info["state"] == "suspended"))
                    idlePlayback.insert(id);
                if (props.contains("object.serial"))
                    serials.insert(identifier(props["object.serial"]), id);
                if (ownsHelper(props)) {
                    const auto match = helperName.match(props["node.name"].toString());
                    helpers[{match.captured(1), match.captured(2)}].insert(match.captured(3), id);
                }
            } else if (kind == "Port" && props.contains("node.id")) {
                ports.insert(id, props);
            } else if (kind == "Link" && info.contains("output-port-id") && info.contains("input-port-id")) {
                links.insert({number(info["output-port-id"]), number(info["input-port-id"])}, info);
            }
        }
        for (auto it = links.cbegin(); it != links.cend(); ++it) {
            const auto [out, in] = it.key();
            const auto from = ports.value(out);
            const auto to = ports.value(in);
            if (controlPort(from) || controlPort(to))
                continue;
            const auto src = number(it.value()["output-node-id"], number(from["node.id"]));
            const auto dst = number(it.value()["input-node-id"], number(to["node.id"]));
            if (src && dst)
                between[{src, dst}].insert(it.key());
        }
        for (auto it = helpers.cbegin(); it != helpers.cend(); ++it) {
            const auto [source, target] = it.key();
            if (serials.contains(source) && serials.contains(target) && it.value().size() == 2)
                converters.insert({serials.value(source), serials.value(target)},
                                  {it.value().value("in"), it.value().value("out")});
        }
    }

    NodePairs cable(qint64 source, qint64 target) const {
        auto result = between.value({source, target});
        const auto converter = converters.constFind({source, target});
        if (converter != converters.cend()) {
            result.unite(between.value({source, converter.value().first}));
            result.unite(between.value({converter.value().second, target}));
        }
        return result;
    }
};

struct PortLayout {
    QStringList roles;
    QHash<QString, qint64> ids;
};

PortLayout portsFor(const Graph &graph, qint64 node, const QString &direction, const QString &media) {
    const auto props = graph.nodes.value(node);
    const auto kind = props["media.class"].toString().toLower().split('/');
    if ((kind.contains("audio") || kind.contains("video")) && !kind.contains(media))
        throw Error(QStringLiteral("Incompatible media types"));
    QList<std::tuple<qint64, qint64, QString>> selected;
    for (auto it = graph.ports.cbegin(); it != graph.ports.cend(); ++it) {
        const auto &port = it.value();
        if (number(port["node.id"]) != node || controlPort(port))
            continue;
        const auto name = port["port.name"].toString();
        auto side = port["port.direction"].toString();
        if (side.isEmpty())
            side = name.startsWith("output_") || name.startsWith("monitor_") || name.startsWith("capture_")
                       ? QStringLiteral("out") : QStringLiteral("in");
        if (side != direction)
            continue;
        const auto dsp = port["format.dsp"].toString().toLower();
        if ((dsp.contains("video") && media != "video") ||
            ((dsp.contains("audio") || port.contains("audio.channel")) && media != "audio"))
            continue;
        auto role = port["audio.channel"].toString();
        if (!speakers.contains(role))
            role = name.section('_', -1);
        selected.append({number(port["port.id"], it.key()), it.key(), role});
    }
    if (selected.isEmpty())
        throw Error(QStringLiteral("No compatible %1 ports available").arg(media));
    std::sort(selected.begin(), selected.end());
    if (media == "video") {
        if (selected.size() != 1)
            throw Error(QStringLiteral("Ambiguous video ports"));
        return {{"video"}, {{"video", std::get<1>(selected.front())}}};
    }
    QStringList roles;
    bool hasSpeakerRole = false;
    for (const auto &[order, id, role] : selected) {
        roles.append(role);
        hasSpeakerRole |= speakers.contains(role);
    }
    if (roles.size() == 1) {
        roles = {"MONO"};
    } else if (!hasSpeakerRole && (roles.size() == 2 || roles.size() == 6 || roles.size() == 8)) {
        const auto position = props["audio.position"];
        auto positionText = position.toString();
        if (position.isArray())
            positionText = QString::fromUtf8(QJsonDocument(position.toArray()).toJson(QJsonDocument::Compact));
        static const QRegularExpression positionCode(QStringLiteral("[A-Z0-9]+"));
        auto matches = positionCode.globalMatch(positionText);
        QStringList positions;
        while (matches.hasNext())
            positions.append(matches.next().captured());
        roles = positions.size() == roles.size() &&
                        std::all_of(positions.cbegin(), positions.cend(), [](const auto &r) { return speakers.contains(r); })
                    ? positions : speakers.mid(0, roles.size());
    }
    PortLayout layout{roles, {}};
    for (qsizetype i = 0; i < roles.size(); ++i) {
        const auto &role = roles[i];
        if (layout.ids.contains(role) || (!speakers.contains(role) && role != "MONO"))
            throw Error(QStringLiteral("Unrecognized or ambiguous speaker layout"));
        layout.ids.insert(role, std::get<1>(selected[i]));
    }
    return layout;
}

std::optional<NodePairs> directLinks(const PortLayout &outputs, const PortLayout &inputs) {
    if (outputs.ids.contains("MONO") && !inputs.ids.contains("MONO")) {
        const auto mono = outputs.ids.value("MONO");
        if (inputs.ids.contains("FC"))
            return NodePairs{{mono, inputs.ids.value("FC")}};
        if (inputs.ids.contains("FL") && inputs.ids.contains("FR"))
            return NodePairs{{mono, inputs.ids.value("FL")}, {mono, inputs.ids.value("FR")}};
        throw Error(QStringLiteral("No front speakers for mono"));
    }
    if (outputs.roles.size() > inputs.roles.size())
        return std::nullopt; // A narrower destination needs a real downmix.
    static const QHash<QString, QString> alternate{{"SL", "RL"}, {"SR", "RR"}, {"RL", "SL"}, {"RR", "SR"}};
    NodePairs result;
    for (const auto &role : outputs.roles) {
        const auto name = inputs.ids.contains(role) ? role : alternate.value(role);
        if (!inputs.ids.contains(name) || (name != role && outputs.ids.contains(name)))
            throw Error(QStringLiteral("No destination for %1").arg(role));
        result.insert({outputs.ids.value(role), inputs.ids.value(name)});
    }
    return result;
}

bool sameRoles(const PortLayout &left, const PortLayout &right) {
    return QSet<QString>(left.roles.begin(), left.roles.end()) == QSet<QString>(right.roles.begin(), right.roles.end());
}

QStringList missingBusPorts(const Graph &graph, qint64 node, bool includeMonitors = false) {
    QStringList playback = speakers, monitors = includeMonitors ? speakers : QStringList{};
    for (const auto &p : graph.ports) {
        if (number(p["node.id"]) != node || controlPort(p))
            continue;
        if (p["port.direction"] == "in")
            playback.removeOne(p["audio.channel"].toString());
        else if (p["port.direction"] == "out")
            monitors.removeOne(p["audio.channel"].toString());
    }
    for (auto &role : playback)
        role.prepend("playback_");
    for (auto &role : monitors)
        role.prepend("monitor_");
    return playback + monitors;
}

bool incompleteBus(const Graph &graph, qint64 node) {
    return matrixBus(graph.nodes.value(node)) && !missingBusPorts(graph, node).isEmpty();
}

std::optional<NodePairs> desired(const Graph &graph, qint64 source, qint64 target, const QString &media) {
    const auto outputs = portsFor(graph, source, "out", media);
    const auto inputs = portsFor(graph, target, "in", media);
    if (incompleteBus(graph, target))
        throw Error(QStringLiteral("The channel is missing playback ports"));
    const auto direct = directLinks(outputs, inputs);
    if (direct)
        return direct;
    const auto converter = graph.converters.constFind({source, target});
    if (converter == graph.converters.cend())
        return std::nullopt;
    const auto left = portsFor(graph, converter.value().first, "in", media);
    const auto right = portsFor(graph, converter.value().second, "out", media);
    if (!sameRoles(outputs, left) || !sameRoles(inputs, right))
        throw Error(QStringLiteral("Downmix ports do not match the requested layout"));
    NodePairs result;
    for (const auto &role : outputs.roles)
        result.insert({outputs.ids.value(role), left.ids.value(role)});
    for (const auto &role : inputs.roles)
        result.insert({right.ids.value(role), inputs.ids.value(role)});
    return result;
}

bool healthy(const Graph &graph, const NodePairs &pairs, bool allowIdle = true) {
    return std::all_of(pairs.cbegin(), pairs.cend(), [&](const auto &pair) {
        const auto found = graph.links.constFind(pair);
        if (found == graph.links.cend() || !found.value()["error"].toString().isEmpty())
            return false;
        const auto state = found.value()["state"];
        // A paused player can leave all its links in init until it supplies audio.
        // Check the actual output port owner, including on a downmix cable.
        if (allowIdle && state == "init")
            return graph.idlePlayback.contains(number(graph.ports.value(pair.first)["node.id"]));
        return state.isUndefined() || state.isNull() || state == QJsonValue("paused") || state == QJsonValue("active");
    });
}

QString compact(const QJsonDocument &doc) {
    return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
}

Graph startConverter(const Graph &graph, qint64 source, qint64 target) {
    const auto outputs = portsFor(graph, source, "out", "audio");
    const auto inputs = portsFor(graph, target, "in", "audio");
    const auto from = graph.nodes.value(source).value("object.serial");
    const auto to = graph.nodes.value(target).value("object.serial");
    if (from.isUndefined() || to.isUndefined())
        throw Error(QStringLiteral("Cannot identify endpoints for the downmix"));
    const auto prefix = QStringLiteral("matrix_patch_%1_%2").arg(identifier(from), identifier(to));
    const QJsonObject common{{"node.autoconnect", false}, {"node.virtual", true},
                             {"node.dont-reconnect", true}, {"matrix.patch.converter", true}};
    auto capture = common;
    capture.insert("node.name", prefix + "_in");
    capture.insert("channelmix.normalize", true);
    capture.insert("channelmix.mix-lfe", true);
    const QJsonObject format{{"mediaType", "audio"}, {"mediaSubtype", "raw"}, {"format", "F32"},
                             {"channels", outputs.roles.size()}, {"position", QJsonArray::fromStringList(outputs.roles)}};
    capture.insert("node.param.PortConfig", QJsonObject{{"direction", "Input"}, {"mode", "dsp"}, {"format", format}});
    auto playback = common;
    playback.insert("node.name", prefix + "_out");
    playback.insert("audio.channels", inputs.roles.size());
    const auto positions = QJsonArray::fromStringList(inputs.roles);
    playback.insert("audio.position", positions);
    playback.insert("adapter.auto-port-config", QJsonObject{{"mode", "dsp"}, {"position", "preserve"}});

    auto process = std::make_unique<QProcess>();
    process->setStandardInputFile(QProcess::nullDevice());
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    process->setChildProcessModifier([] { ::setsid(); });
    process->start("pw-loopback", {"-n", prefix, "-c", QString::number(inputs.roles.size()),
                                  "-m", compact(QJsonDocument(positions)), "-i", compact(QJsonDocument(capture)),
                                  "-o", compact(QJsonDocument(playback))});
    if (!process->waitForStarted(3000))
        throw Error(QStringLiteral("Cannot start audio downmix: %1").arg(process->errorString()));
    for (int attempt = 0; attempt < 30; ++attempt) {
        if (process->state() == QProcess::NotRunning || process->waitForFinished(0))
            break;
        Graph live(dumpGraph());
        if (live.converters.contains({source, target})) {
            try {
                if (desired(live, source, target, "audio")) {
                    // The helper remains owned by this logical cable, even when Nodes closes.
                    auto *running = process.release();
                    QObject::connect(running, &QProcess::finished, running, &QObject::deleteLater);
                    return live;
                }
            } catch (const Error &) {
                // PipeWire may still be publishing the converter's ports.
            }
        }
        QThread::msleep(25);
    }
    process->terminate();
    if (!process->waitForFinished(1000)) {
        process->kill();
        process->waitForFinished(1000);
    }
    throw Error(QStringLiteral("Could not configure audio downmix"));
}

bool destroyOwned(const Graph &graph, qint64 node) {
    const auto props = graph.nodes.value(node);
    if (!ownsHelper(props) || !props.contains("object.serial"))
        return false;
    try {
        const auto current = Graph(dumpGraph()).nodes.value(node);
        if (current["object.serial"] == props["object.serial"] && current["node.name"] == props["node.name"]) {
            run("pw-cli", {"destroy", QString::number(node)}, 3000);
            return true;
        }
    } catch (const std::exception &error) {
        qWarning("Could not remove detached downmix: %s", error.what());
    }
    return false;
}

bool layoutChanged(const Graph &graph, const NodePair &ends, const NodePair &converter) {
    try {
        const auto [source, target] = ends;
        const auto outputs = portsFor(graph, source, "out", "audio");
        const auto inputs = portsFor(graph, target, "in", "audio");
        if (outputs.roles.size() < number(graph.nodes.value(source).value("audio.channels")) ||
            inputs.roles.size() < number(graph.nodes.value(target).value("audio.channels")))
            return false;
        return !sameRoles(outputs, portsFor(graph, converter.first, "in", "audio")) ||
               !sameRoles(inputs, portsFor(graph, converter.second, "out", "audio"));
    } catch (const Error &) {
        return false;
    }
}

void link(const NodePair &pair, bool connect, bool passive = false) {
    QStringList args;
    if (!connect)
        args.append("-d");
    else if (passive)
        args.append("-P");
    args << QString::number(pair.first) << QString::number(pair.second);
    run("pw-link", args, 3000);
}

bool sameNode(const Graph &before, const Graph &now, qint64 id) {
    const auto a = before.nodes.value(id), b = now.nodes.value(id);
    return !a.isEmpty() && !b.isEmpty() && a["object.serial"] == b["object.serial"] &&
           a["node.name"] == b["node.name"];
}

bool samePorts(const Graph &before, const Graph &now, const NodePairs &pairs, bool afterLink = false) {
    for (const auto &pair : pairs) {
        for (const auto id : {pair.first, pair.second}) {
            const auto original = before.ports.value(id);
            const auto current = now.ports.value(id);
            if (original.isEmpty() || current.isEmpty())
                return false;
            for (const auto key : {"node.id", "port.name", "port.direction", "port.id", "audio.channel"}) {
                if (original[key] != current[key])
                    return false;
            }
            const auto node = number(original["node.id"]);
            if (!sameNode(before, now, node)) return false;
            if (original["object.serial"] == current["object.serial"]) continue;
            // On first negotiation pw-dump replaces an exported sink port's registry
            // serial with the graph host's local serial. Only allow that transition
            // after our own addition, with the exact same bus and playback channel.
            if (!afterLink || before.links.contains(pair) || id != pair.second ||
                !matrixBus(now.nodes.value(node)) || !matrixBus(before.nodes.value(node)) ||
                original["port.direction"] != "in" || !original.contains("port.id") ||
                !original.contains("object.path") || original["object.path"] != current["object.path"] ||
                !before.nodes.value(node).contains("object.serial"))
                return false;
        }
    }
    return true;
}

// Rebuilding playback ports also replaces the monitors. Only the normal
// sends and meters automatically follow those new ports.
bool busInUse(const Graph &graph, qint64 target) {
    const auto name = graph.nodes.value(target)["node.name"].toString();
    const QStringList followers{name + "_maxwell_in", name + "_spdif_in", name + "_stream_in", "matrix_meter_" + name};
    for (auto it = graph.between.cbegin(); it != graph.between.cend(); ++it) {
        const auto [from, to] = it.key();
        if (to == target || (from == target && !followers.contains(graph.nodes.value(to)["node.name"].toString())))
            return true;
    }
    return false;
}

// A newly published bus has no route to guard. Verify both sides there,
// while playback edits only require a complete set of inputs.
void restoreBusPorts(Graph &graph, qint64 target, std::optional<NodePair> route = {}) {
    const auto [source, old] = route.value_or(NodePair{});
    const auto name = graph.nodes.value(target)["node.name"].toString();
    const auto original = graph.cable(source, old);
    const auto refresh = [&] {
        Graph live(dumpGraph());
        if ((route && !sameNode(graph, live, source)) || !sameNode(graph, live, target) ||
            !matrixBus(live.nodes.value(target)) || !live.nodes.value(target).contains("object.serial") ||
            (old && (!sameNode(graph, live, old) || original != live.cable(source, old) ||
                     !samePorts(graph, live, original))))
            throw Error(QStringLiteral("The connection changed while checking playback ports"));
        graph = std::move(live);
    };
    QThread::msleep(40);
    refresh();
    const auto missing = missingBusPorts(graph, target, !route);
    if (missing.isEmpty()) return;
    if (!route)
        qWarning().noquote() << "New Audio Matrix bus" << name << "is missing" << missing.join(", ");
    if (busInUse(graph, target))
        throw Error(route ? QStringLiteral("%1 is missing playback ports and is in use").arg(name)
                          : QStringLiteral("%1 is in use. Leaving its players and monitors connected.").arg(name));
    QJsonObject config;
    bool running = false;
    for (const auto &value : graph.objects) {
        const auto obj = value.toObject();
        if (number(obj["id"]) != target) continue;
        const auto info = obj["info"].toObject();
        running = info["state"] == "running";
        const auto params = info["params"].toObject();
        for (const auto &param : params["PortConfig"].toArray()) {
            const auto entry = param.toObject();
            if (entry["direction"] == "Input" && entry["mode"] == "dsp" && entry["monitor"].toBool() &&
                entry["format"].toObject()["position"].toArray() == QJsonArray::fromStringList(speakers))
                config = entry;
        }
    }
    if (config.isEmpty()) throw Error(QStringLiteral("Cannot identify the playback layout of %1").arg(name));
    // A passive send can keep the adapter running even with no players.
    // PipeWire rejects PortConfig while the adapter is processing.
    if (running) {
        run("pw-cli", {"send-command", QString::number(target), "Suspend", "{}"});
        refresh();
        if (busInUse(graph, target))
            throw Error(QStringLiteral("%1 became busy while restoring ports").arg(name));
    }
    run("pw-cli", {"set-param", QString::number(target), "PortConfig", compact(QJsonDocument(config))});
    for (int attempt = 0; attempt < 15; ++attempt) {
        QThread::msleep(30);
        refresh();
        if (missingBusPorts(graph, target, !route).isEmpty()) {
            if (!route)
                qInfo() << "Restored all playback and monitor ports on" << name;
            return;
        }
    }
    throw Error(QStringLiteral("Could not restore all ports on %1").arg(name));
}

Graph verify(const Graph &before, const NodePairs &present, const NodePairs &absent) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        Graph now(dumpGraph());
        if (!samePorts(before, now, present | absent, true))
            throw Error(QStringLiteral("Ports changed during the edit"));
        const auto missing = std::none_of(absent.cbegin(), absent.cend(), [&](const auto &pair) {
            return now.links.contains(pair);
        });
        if (healthy(now, present) && missing)
            return now;
        QThread::msleep(30);
    }
    throw Error(QStringLiteral("PipeWire could not confirm all channels"));
}

QList<NodePair> ordered(const NodePairs &pairs) {
    auto result = pairs.values();
    std::sort(result.begin(), result.end());
    return result;
}

void restore(const Graph &before, const NodePairs &added, const NodePairs &removed) {
    const Graph now(dumpGraph());
    for (const auto &pair : ordered(added | removed)) {
        const bool want = removed.contains(pair);
        if (now.links.contains(pair) != want && samePorts(before, now, NodePairs{pair}, true)) {
            try {
                link(pair, want, before.links.value(pair)["props"].toObject()["link.passive"].toBool());
            } catch (const Error &) {
                // Keep restoring the other channels and verify all of them below.
            }
        }
    }
    verify(before, removed, added);
}
} // namespace

void checkNewBusPorts(const QHash<QString, PublishedBus> &buses) {
    const Graph published(dumpGraph());
    for (auto it = buses.cbegin(); it != buses.cend(); ++it) {
        const auto [id, inputs, monitors] = it.value();
        const auto props = published.nodes.value(id);
        if (!matrixBus(props) || props["node.name"] != it.key() || !props.contains("object.serial")) {
            qWarning() << "Cannot confirm the identity of newly published bus" << it.key();
            continue;
        }
        if (missingBusPorts(published, id, true).isEmpty())
            continue;
        qInfo() << "Checking incomplete PipeWire registry for" << it.key() << "node" << id
                << "serial" << props["object.serial"].toInteger() << "local adapter reported"
                << inputs << "inputs and" << monitors << "monitors at publication";
        // Pin each bus to the original snapshot, even if an earlier repair
        // refreshed the registry. One failure must not take down the host.
        auto graph = published;
        try {
            restoreBusPorts(graph, id);
        } catch (const Error &error) {
            qWarning() << "Could not restore startup ports on" << it.key() << error.what();
        }
    }
}

bool patchHelper(const QJsonObject &props) {
    return helperName.match(props["node.name"].toString()).hasMatch();
}

NodePairs connections(const QJsonArray &objects, NodePairs *unconfirmed) {
    const Graph graph(objects);
    QSet<qint64> hidden;
    for (const auto &nodes : graph.helpers) {
        for (const auto id : nodes)
            hidden.insert(id);
    }
    NodePairs result;
    for (auto it = graph.between.cbegin(); it != graph.between.cend(); ++it) {
        if (!hidden.contains(it.key().first) && !hidden.contains(it.key().second))
            result.insert(it.key());
    }
    for (auto it = graph.converters.cbegin(); it != graph.converters.cend(); ++it) {
        const auto [source, target] = it.key();
        const auto [capture, playback] = it.value();
        if (graph.between.contains({source, capture}) && graph.between.contains({playback, target}))
            result.insert(it.key());
    }
    if (unconfirmed) {
        unconfirmed->clear();
        for (const auto &route : result) {
            if (!healthy(graph, graph.cable(route.first, route.second), false))
                unconfirmed->insert(route);
        }
    }
    return result;
}

PatchState patchState(const QJsonArray &objects, qint64 source, qint64 target, const QString &media) {
    const Graph graph(objects);
    try {
        const auto pairs = desired(graph, source, target, media);
        if (pairs && !pairs->isEmpty() && healthy(graph, *pairs) && *pairs == graph.cable(source, target))
            return PatchState::Complete;
    } catch (const Error &) {
        if (media == "audio" && incompleteBus(graph, target))
            return busInUse(graph, target) ? PatchState::WaitingForIdle : PatchState::NeedsPorts;
        // The edit path reports other layout errors.
    }
    return PatchState::NeedsLinks;
}

bool cleanPatchConverters(const QJsonArray &objects) {
    const Graph graph(objects);
    QSet<qint64> connected, active;
    for (auto it = graph.between.cbegin(); it != graph.between.cend(); ++it)
        connected.unite({it.key().first, it.key().second});
    for (auto it = graph.converters.cbegin(); it != graph.converters.cend(); ++it) {
        if (!layoutChanged(graph, it.key(), it.value()))
            active.unite({it.value().first, it.value().second});
    }
    bool changed = false;
    for (const auto &halves : graph.helpers) {
        const auto ids = halves.values();
        const QSet<qint64> nodes(ids.begin(), ids.end());
        if (!nodes.isEmpty() && (!active.contains(nodes) || !nodes.intersects(connected)))
            changed |= destroyOwned(graph, *nodes.cbegin());
    }
    return changed;
}

QJsonArray editLinks(const QJsonArray &objects, qint64 source, qint64 target, qint64 old, const QString &media,
                     bool *createdLinks) {
    if (createdLinks) *createdLinks = false;
    Graph graph(objects);
    if (source == target || (media != "audio" && media != "video"))
        throw Error(QStringLiteral("Incompatible connection"));
    if (target == old)
        return objects;
    qint64 created = 0;
    NodePairs added, removed;
    QJsonArray updated;
    try {
        NodePairs wanted;
        if (target) {
            if (media == "audio" && incompleteBus(graph, target))
                restoreBusPorts(graph, target, NodePair{source, old});
            auto pairs = desired(graph, source, target, media);
            if (!pairs) {
                const auto previous = graph;
                graph = startConverter(previous, source, target);
                created = graph.converters.value({source, target}).first;
                if (old && !samePorts(previous, graph, previous.cable(source, old)))
                    throw Error(QStringLiteral("The previous destination changed during the edit"));
                pairs = desired(graph, source, target, media);
                if (!pairs)
                    throw Error(QStringLiteral("Could not configure audio downmix"));
            }
            wanted = *pairs;
        }
        auto drop = old ? graph.cable(source, old) : NodePairs{};
        if (target)
            drop.unite(graph.cable(source, target) - wanted);
        if (drop.isEmpty() && healthy(graph, wanted))
            return graph.objects;
        const Graph live(dumpGraph());
        if (!samePorts(graph, live, wanted | drop))
            throw Error(QStringLiteral("Ports changed, please try again"));
        // Like WirePlumber's node.passive mic link, a repaired cable should
        // only wake the physical microphone when Voice Mic has a consumer.
        const bool passive = graph.nodes.value(target)["node.name"] == "voice_in";
        if (passive) {
            // WirePlumber may have connected the stream during enumeration.
            // Let the watcher read it again instead of racing the new link.
            for (auto it = live.between.cbegin(); it != live.between.cend(); ++it)
                if (it.key().second == target && it.value() != graph.between.value(it.key()))
                    throw Error(QStringLiteral("The microphone connection changed during repair"));
        }
        for (const auto &pair : ordered(wanted)) {
            if (passive && graph.links.contains(pair)) {
                const auto info = live.links.value(pair);
                // Do not cycle a paused or still negotiating microphone.
                if (info["state"] == "error" || !info["error"].toString().isEmpty()) {
                    link(pair, false);
                    graph.links.remove(pair);
                }
            }
            if (!graph.links.contains(pair)) {
                added.insert(pair);
                link(pair, true, passive);
            }
        }
        if (!drop.isEmpty() && !wanted.isEmpty())
            verify(graph, wanted, {});
        for (const auto &pair : ordered(drop)) {
            removed.insert(pair);
            link(pair, false);
        }
        updated = verify(graph, wanted, drop).objects;
        if (createdLinks) *createdLinks = !added.isEmpty();
    } catch (const std::exception &error) {
        bool restored = true;
        try {
            if (!added.isEmpty() || !removed.isEmpty())
                restore(graph, added, removed);
        } catch (const std::exception &) {
            restored = false;
        }
        if (created)
            destroyOwned(graph, created);
        if (!restored)
            throw Error(QStringLiteral("%1. Some links could not be restored.").arg(QString::fromUtf8(error.what())));
        throw;
    }
    if (graph.converters.contains({source, old}) && destroyOwned(graph, graph.converters.value({source, old}).first)) {
        try {
            updated = dumpGraph();
        } catch (const std::exception &error) {
            qWarning("Could not refresh the graph after removing a downmix: %s", error.what());
        }
    }
    return updated;
}
} // namespace Matrix
