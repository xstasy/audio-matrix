#include "formats.h"
#include "nodes.h"
#include "common.h"
#include "devices.h"
#include "nodes_engine.h"
#include "mic_path.h"
#include "../fluxer.h"

#include <QDebug>
#include <QThread>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <exception>
#include <unistd.h>
#include <utility>

namespace Matrix {
namespace {
using Clock = SavedRoutePolicy::Clock;
using namespace std::chrono_literals;
const QRegularExpression sendName(QStringLiteral("^bus_(game|chat|media|aux|x[0-9a-f]{12})_(maxwell|spdif|stream)_(in|out)$"));

QString settingsPath() { return QDir(settingsDir()).filePath(QStringLiteral("LocalAudio/Nodes.json")); }
QString settingsLock() { return QDir(settingsDir()).filePath(QStringLiteral("LocalAudio/Nodes.lock")); }
QString microphoneLock() { return QDir(runtimeDir()).filePath(QStringLiteral("audio-matrix-mic.lock")); }

QString compact(const QJsonArray &array) {
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QString savedKey(const QJsonArray &array) {
    // Match Python's ensure_ascii encoding so old routing rules and node positions remain valid.
    const auto encoded = compact(array);
    QString result;
    for (const QChar c : encoded) {
        if (c.unicode() >= 0x7f)
            result += QStringLiteral("\\u%1").arg(unsigned(c.unicode()), 4, 16, QChar('0'));
        else
            result += c;
    }
    return result;
}

bool mixerBus(const QJsonValue &key) {
    static const QRegularExpression bus("^bus_(game|chat|media|aux|x[0-9a-f]{12})$");
    const auto fields = QJsonDocument::fromJson(key.toString().toUtf8()).array();
    return fields[0] == "audio" && fields[1] == "sink" && bus.match(fields[2].toString()).hasMatch();
}

// Recording and video routes have their own session matching rules.
bool playbackRule(const QJsonObject &rule) {
    const auto endpoint = [](const QJsonValue &key, const QString &kind) {
        const auto fields = QJsonDocument::fromJson(key.toString().toUtf8()).array();
        return fields.size() >= 3 && fields[0] == "audio" && fields[1] == kind && !Fluxer::isCaptureKey(fields);
    };
    return endpoint(rule["source"], "app") && endpoint(rule["target"], "sink");
}

QJsonArray connectionKey(const QJsonObject &rule, const QHash<QString, QString> &uniqueIds = {}) {
    const auto source = rule["source"].toString(), target = rule["target"].toString();
    return {source, rule["sourceId"].toString(uniqueIds.value(source)),
            target, rule["targetId"].toString(uniqueIds.value(target))};
}

void replaceRule(QJsonArray &rules, const QJsonObject &rule) {
    const auto key = connectionKey(rule);
    for (qsizetype i = rules.size(); i-- > 0;)
        if (connectionKey(rules.at(i).toObject()) == key)
            rules.removeAt(i);
    rules.append(rule);
}

// Edits and channel transfers append the new choice. Resolve conflicts in
// file order before reconcile sorts disconnections ahead of connections.
QJsonArray effectiveRules(QJsonArray rules, const QHash<QString, QString> &uniqueIds = {}) {
    QSet<QJsonArray> seen;
    for (qsizetype i = rules.size(); i-- > 0;) {
        auto rule = rules.at(i).toObject();
        if (!playbackRule(rule)) continue;
        // Graph::match treats missing and null tokens alike. A null token
        // must not bypass the ambiguity check for a previously shared name.
        for (const auto *field : {"sourceId", "targetId"}) {
            const auto id = rule.value(field);
            if (id.isNull() || id == QJsonValue("")) rule.remove(field);
        }
        const auto key = connectionKey(rule, uniqueIds);
        if (seen.contains(key)) {
            rules.removeAt(i);
        } else {
            seen.insert(key);
            if (rule != rules.at(i).toObject()) rules[i] = rule;
        }
    }
    return rules;
}

QString identifier(const QJsonValue &value) {
    return value.isString() ? value.toString() : QString::number(value.toInteger());
}

qint64 number(const QJsonValue &value) {
    return value.isString() ? value.toString().toLongLong() : value.toInteger();
}

QString displayName(const QJsonObject &props, const QString &kind) {
    const auto name = props["node.name"].toString();
    if (name == "voice_in")
        return QStringLiteral("Mic processing");
    if (name == "kwin_wayland")
        return QStringLiteral("KWin");
    if (name == "discord_capture")
        return QStringLiteral("Discord capture");
    if (Fluxer::isReader(props))
        return QStringLiteral("Fluxer screen audio");
    if (name == "WEBRTC VoiceEngine" && props["application.process.binary"] == QJsonValue("Discord"))
        return kind == "consumer" ? QStringLiteral("Discord mic") : QStringLiteral("Discord Voice");
    const auto app = props["application.name"].toString();
    if (!app.isEmpty() && (kind == "app" || kind == "consumer"))
        return app;
    const auto nick = props["node.nick"].toString();
    if (!nick.isEmpty() && !nick.startsWith("USB Audio"))
        return nick;
    const auto description = props["node.description"].toString();
    return description.isEmpty() ? name : description;
}

QJsonObject describe(qint64 id, const QJsonObject &props, const QList<QJsonObject> &ports,
                     const QJsonValue &serial, const QString &cookie) {
    const auto name = props["node.name"].toString();
    if (name.isEmpty() || name == "matrix_discord_clock" || name.startsWith("matrix_format_") ||
        name.startsWith("matrix_meter_") || name.startsWith("matrix_spatial_preview") ||
        sendName.match(name).hasMatch() || patchHelper(props))
        return {};
    const auto cls = props["media.class"].toString();
    QString media;
    if (cls.contains("Video"))
        media = "video";
    else if (cls.contains("Audio") || std::any_of(ports.cbegin(), ports.cend(), [](const auto &port) {
                 return !port["audio.channel"].toString().isEmpty();
             }))
        media = "audio";
    else
        return {};

    bool input = false, output = false;
    for (const auto &port : ports) {
        if (!port["port.control"].toBool()) {
            input |= port["port.direction"] == QJsonValue("in");
            output |= port["port.direction"] == QJsonValue("out");
        }
    }
    QString kind = "filter";
    if (name == "voice_in") {
        output = false; // Its monitor bypasses Voice Mic processing.
    } else if (cls.startsWith("Stream/Output/")) {
        kind = "app";
    } else if (cls.startsWith("Stream/Input/")) {
        kind = "consumer";
    } else if (cls.contains("/Sink")) {
        kind = "sink";
    } else if (cls.contains("/Source")) {
        kind = "source";
    }
    auto app = props["application.id"].toString();
    if (app.isEmpty())
        app = props["application.process.binary"].toString();
    if (app.isEmpty())
        app = props["application.name"].toString();
    const auto key = savedKey({media, kind, name, app, props["media.role"].toString(), serial});
    const auto token = cookie + ':' + (props.contains("object.serial") ? identifier(props["object.serial"])
                                                                        : QString::number(id));
    QJsonObject node{{"id", token}, {"key", key}, {"name", displayName(props, kind)}, {"node", name},
                     {"icon", props["application.icon-name"].toString()}, {"kind", kind}, {"media", media},
                     {"input", input}, {"output", output}};
    const QString prefix = QStringLiteral("fluxer-user-");
    if (cls == "Stream/Output/Audio" && name.startsWith(prefix)) {
        // The stable node suffix is lossless even for 64-bit snowflakes.
        // A display name may contain hyphens and may change during a call.
        static const QRegularExpression userId(QStringLiteral(R"(\A[1-9][0-9]{0,19}\z)"));
        const auto id = name.mid(prefix.size());
        const auto suffix = "-" + id;
        const auto stream = props["media.name"].toString();
        if (userId.match(id).hasMatch() && stream.startsWith(prefix) && stream.endsWith(suffix) &&
            stream.size() > prefix.size() + suffix.size()) {
            node["name"] = stream.mid(prefix.size(), stream.size() - prefix.size() - suffix.size());
            node["icon"] = "fluxer";
            node["participantId"] = id;
            node["participantStream"] = stream;
            node["participantManaged"] = props["fluxer.managed"].toVariant().toBool() &&
                                         props["target.object"].toString().startsWith("matrix_participant_");
        }
    }
    return node;
}

class Graph {
public:
    QJsonArray objects;
    QMap<qint64, QJsonObject> nodes;
    QHash<qint64, QList<QJsonObject>> ports;
    QHash<QString, QList<qint64>> byKey, fluxerGroups;
    QHash<qint64, QString> fluxerPlayback;
    QSet<qint64> sessionOnly, privateNodes, processed, participants, fluxerCapture, voiceRecorders;
    NodePairs internal, unconfirmed, links, processedLinks, obsoleteCaptures, micLinks;
    QString coreCookie;

    explicit Graph(const QJsonArray &objects) : objects(objects), links(connections(objects, &unconfirmed)) {
        static const auto session = QUuid::createUuid().toString(QUuid::WithoutBraces);
        auto cookie = session;
        QHash<qint64, QJsonValue> devices;
        QMap<qint64, QJsonObject> raw;
        QHash<QString, QHash<QString, qint64>> filters;
        for (const auto &entry : objects) {
            const auto obj = entry.toObject();
            const auto info = obj["info"].toObject();
            const auto props = info["props"].toObject();
            const auto kind = obj["type"].toString().section(':', -1);
            const auto id = number(obj["id"]);
            if (kind == "Core" && info.contains("cookie")) {
                cookie = identifier(info["cookie"]);
                // Never treat the per-process fallback UUID as proof of a server change.
                coreCookie = info["cookie"].toVariant().toString();
            } else if (kind == "Device") {
                devices.insert(id, props.contains("device.serial") ? props["device.serial"] : QJsonValue(QString()));
            } else if (kind == "Port" && props.contains("node.id")) {
                ports[number(props["node.id"])].append(props);
            } else if (kind == "Node") {
                raw.insert(id, props);
                const auto group = props["node.link-group"].toString();
                if (!group.isEmpty())
                    filters[group][props["media.class"].toString()] = id;
            }
        }
        for (auto it = raw.cbegin(); it != raw.cend(); ++it) {
            const auto id = it.key();
            const auto &props = it.value();
            auto serial = props["device.serial"];
            if (serial.isUndefined() || serial.isNull() || (serial.isString() && serial.toString().isEmpty()))
                serial = devices.value(number(props["device.id"]), QString());
            const auto node = describe(id, props, ports.value(id), serial, cookie);
            if (node.isEmpty())
                continue;
            nodes.insert(id, node);
            const auto name = node["node"].toString();
            if (name.startsWith("matrix_gain_") || name.startsWith("matrix_participant_"))
                privateNodes.insert(id);
            // Standalone callers can be patched freely. Managed voices must
            // stay protected even while their processor is reconnecting.
            if (name.startsWith("fluxer-user-") && props["fluxer.managed"].toVariant().toBool() &&
                props["target.object"].toString().startsWith("matrix_participant_")) {
                participants.insert(id);
                processed.insert(id);
            }
            if (Fluxer::isSink(props) || Fluxer::isReader(props)) fluxerCapture.insert(id);
            if (props["media.class"] == "Stream/Input/Audio" && props["target.object"] == "voice_out")
                voiceRecorders.insert(id);
            byKey[node["key"].toString()].append(id);
            // A new screen share can reuse a name without sharing the same content.
            if (node["media"] == QJsonValue("video") && (props["media.role"] == QJsonValue("Screen") ||
                (node["output"].toBool() && (serial.isNull() || (serial.isString() && serial.toString().isEmpty())))))
                sessionOnly.insert(id);
        }
        // Private processing sinks and their outputs are an implementation
        // detail, not additional patch points. Collapse only a verified
        // owner and its actual live links, never a guessed application.
        for (const auto &[source, target] : links) {
            if (!privateNodes.contains(target) || !nodes.contains(source)) continue;
            const auto sink = raw.value(target);
            const auto owner = sink["audio.matrix.owner"].toVariant().toString();
            const auto input = raw.value(source);
            const bool participant = participants.contains(source) && input["target.object"] == sink["node.name"];
            if (!participant && (owner.isEmpty() || owner != input["object.serial"].toVariant().toString()))
                continue;
            processed.insert(source);
            const auto group = sink["node.link-group"].toString();
            if (group != sink["node.name"].toString()) continue;
            const auto playback = filters.value(group).value("Stream/Output/Audio");
            if (!privateNodes.contains(playback) || raw.value(playback)["node.name"] != group + "_out") continue;
            for (const auto &[from, to] : links)
                if (from == playback && nodes.contains(to) && !privateNodes.contains(to))
                    processedLinks.insert({source, to});
        }
        if (!fluxerCapture.isEmpty())
            selectShare(raw);
        describeMic(raw);
        groupFluxerPlayback(raw);
        for (const auto &group : filters) {
            const auto start = group.value("Stream/Input/Audio");
            const auto end = group.value("Stream/Output/Audio", group.value("Audio/Source"));
            if (start && end)
                internal.insert({start, end});
        }
    }

    // Keep the selector ports private. Draw the processed signal leaving
    // Mic, and only draw a return to Voice Mic when it is actually selected.
    void describeMic(const QMap<qint64, QJsonObject> &raw) {
        MicPath path;
        for (auto it = raw.cbegin(); it != raw.cend(); ++it) {
            const auto name = it->value("node.name").toString();
            if (name == "matrix_mic_processed" || name == "matrix_mic_return")
                privateNodes.insert(it.key());
            else if (name != "voice_in" && name != "voice_out" && !name.startsWith("ee_sie_"))
                continue;
            path.nodes[it.key()] = {name.toUtf8(), quint32(number(it->value("client.id")))};
        }
        const auto mic = path.find("matrix_mic_processed"), input = path.find("matrix_mic_return");
        const auto vin = path.find("voice_in"), out = path.find("voice_out");
        if (mic == MicPath::missing || vin == MicPath::missing) return;
        internal.insert({vin, mic});
        for (const auto &[from, to] : links)
            if (from == mic && to != input) micLinks.insert({vin, to});
        const auto ee = path.find(MicPath::outputLevel);
        if (ee == MicPath::missing || out == MicPath::missing || input == MicPath::missing) return;
        for (const auto &value : objects) {
            const auto obj = value.toObject();
            const auto info = obj["info"].toObject();
            if (obj["type"] == "PipeWire:Interface:Port") {
                const auto p = info["props"].toObject();
                const auto node = quint32(number(p["node.id"]));
                if (node == ee || node == input)
                    path.ports[obj["id"].toInt()] = {node, p["port.name"].toString().toUtf8()};
                continue;
            }
            if (obj["type"] != "PipeWire:Interface:Link") continue;
            const auto to = quint32(number(info["input-node-id"]));
            if (!path.nodes.contains(to)) continue;
            const auto from = quint32(number(info["output-node-id"]));
            const auto inPort = quint32(number(info["input-port-id"]));
            const bool active = info["state"] == "active";
            path.edges[obj["id"].toInt()] = {from, to, quint32(number(info["output-port-id"])), inPort, active};
        }
        if (path.path(mic, ee) == MicPath::Path::Ready &&
            path.connection(path.output(false), path.port(input, "input_AUX1")) == MicPath::Connection::Active &&
            path.connection(path.output(true), path.port(input, "input_AUX2")) == MicPath::Connection::Active)
            micLinks.insert({ee, out});
    }

    // Keep the routing graph, saved keys and stream tokens intact. A group
    // only represents interchangeable generic playback rows in Nodes.
    void groupFluxerPlayback(const QMap<qint64, QJsonObject> &raw) {
        QHash<QJsonArray, QList<qint64>> candidates;
        for (auto it = nodes.cbegin(); it != nodes.cend(); ++it) {
            const auto id = it.key();
            const auto &node = it.value();
            const auto name = node["node"].toString();
            if (processed.contains(id) || !node["output"].toBool() || node["input"].toBool())
                continue;
            const auto props = raw.value(id);
            const auto key = Fluxer::playbackKey(name, props["application.name"].toString(),
                                                 props["application.process.binary"].toString());
            const auto pid = number(props["application.process.id"]);
            if (key.isEmpty() || props["media.class"] != "Stream/Output/Audio" ||
                props.contains("fluxer.user.id") || props["fluxer.managed"].toVariant().toBool() ||
                props["target.object"].toString().startsWith("matrix_participant_"))
                continue;

            // Chromium may omit target.object on a second stream. Compare
            // actual links, excluding any hidden or managed destination.
            QStringList targets;
            bool restricted = false;
            for (const auto &[from, to] : links) {
                if (from != id) continue;
                if (!nodes.contains(to) || privateNodes.contains(to) || fluxerCapture.contains(to) ||
                    nodes.value(to)["node"] == "voice_in") {
                    restricted = true;
                    break;
                }
                targets.append(nodes.value(to)["id"].toString());
            }
            if (restricted) continue;
            // A single player and separately titled notifications follow
            // the saved destination without changing visual grouping.
            fluxerPlayback.insert(id, key);
            if (pid <= 0 || props["media.name"] != "Playback") continue;
            targets.sort();
            candidates[{pid, node["key"], QJsonArray::fromStringList(targets)}].append(id);
        }
        for (const auto &members : std::as_const(candidates)) {
            if (members.size() < 2) continue;
            QStringList tokens;
            for (auto id : members)
                tokens.append(nodes.value(id)["id"].toString());
            tokens.sort();
            fluxerGroups.insert("fluxer-group:" + compact(QJsonArray::fromStringList(tokens)), members);
        }
    }

    void selectShare(const QMap<qint64, QJsonObject> &raw) {
        // Internal sinks can outlive several shares. Only a reader paired to
        // its own sink represents a share. Prefer an actual A2 connection,
        // then a native one and use reader creation order to break ties.
        QHash<QString, qint64> sinks;
        QSet<qint64> monitors;
        for (auto it = raw.cbegin(); it != raw.cend(); ++it) {
            const auto &p = it.value();
            if (Fluxer::isSink(p))
                sinks.insert(p["node.name"].toString(), it.key());
            else if (p["node.name"] == "bus_stream" && p["media.class"] == "Audio/Sink")
                monitors.insert(it.key());
        }
        qint64 reader = 0, sink = 0;
        QPair<int, qint64> best{-1, 0};
        for (const auto id : fluxerCapture) {
            const auto p = raw.value(id);
            if (!Fluxer::isReader(p)) continue;
            const auto paired = sinks.value(p["target.object"].toString());
            const auto owner = raw.value(paired).value("client.id");
            if (!paired || (!owner.isUndefined() && number(owner) != number(p["client.id"]))) continue;
            const bool mixed = std::any_of(monitors.cbegin(), monitors.cend(),
                                           [&](qint64 from) { return links.contains({from, id}); });
            const QPair<int, qint64> rank{mixed ? 2 : links.contains({paired, id}) ? 1 : 0,
                                          number(p["object.serial"])};
            if (rank > best) {
                best = rank;
                reader = id;
                sink = paired;
            }
        }
        privateNodes.unite(fluxerCapture);
        privateNodes.remove(reader);
        // Keep the native app selection intact for opt-out, but only show
        // its cables when the reader really monitors that private sink.
        const bool native = reader && links.contains({sink, reader});
        for (const auto &[from, to] : links) {
            if (monitors.contains(from) && fluxerCapture.contains(to) && to != reader)
                obsoleteCaptures.insert({from, to});
            else if (native && to == sink)
                processedLinks.insert({from, reader});
        }
    }

    QJsonObject snapshot(const QString &warning = {}) const {
        QJsonArray nodeList, cables;
        auto hidden = privateNodes;
        QHash<qint64, QString> representatives;
        for (auto it = fluxerGroups.cbegin(); it != fluxerGroups.cend(); ++it) {
            representatives.insert(it->first(), it.key());
            // All members have identical destinations, so keep one set of cables.
            for (auto id : *it)
                if (id != it->first()) hidden.insert(id);
        }
        for (auto it = nodes.cbegin(); it != nodes.cend(); ++it) {
            if (hidden.contains(it.key())) continue;
            auto node = it.value();
            if (auto group = representatives.value(it.key()); !group.isEmpty()) {
                node["id"] = group;
                node["memberCount"] = fluxerGroups.value(group).size();
            }
            if (processed.contains(it.key()) || fluxerCapture.contains(it.key())) node["readOnly"] = true;
            nodeList.append(node);
        }
        auto sortedLinks = (links | processedLinks | micLinks).values();
        std::sort(sortedLinks.begin(), sortedLinks.end());
        for (const auto &[source, target] : sortedLinks) {
            if (!nodes.contains(source) || !nodes.contains(target) ||
                hidden.contains(source) || hidden.contains(target)) continue;
            QJsonObject cable{{"source", representatives.value(source, nodes.value(source)["id"].toString())},
                              {"target", nodes.value(target)["id"]}};
            if (micLinks.contains({source, target}) || processed.contains(source) ||
                fluxerCapture.contains(source) || fluxerCapture.contains(target))
                cable["readOnly"] = true;
            cables.append(cable);
        }
        return {{"op", "graph"}, {"nodes", nodeList}, {"links", cables}, {"warning", warning}};
    }

    qint64 resolve(const QJsonValue &token) const {
        if (token.isUndefined() || token.isNull() || (token.isString() && token.toString().isEmpty()))
            return 0;
        for (auto it = nodes.cbegin(); it != nodes.cend(); ++it) {
            if (it.value()["id"] == token)
                return it.key();
        }
        throw Error(QStringLiteral("The endpoint went away. Please try again."));
    }

    void validate(qint64 source, qint64 target, qint64 old = 0, bool restoringPorts = false) const {
        if (!source || (!target && !old))
            throw Error(QStringLiteral("Choose a source and destination."));
        if (old && !links.contains({source, old}))
            throw Error(QStringLiteral("The connection has already changed."));
        if (!target)
            return;
        const auto src = nodes.value(source);
        const auto dst = nodes.value(target);
        if (!src["output"].toBool() || (!dst["input"].toBool() && !restoringPorts) || src["media"] != dst["media"])
            throw Error(QStringLiteral("Choose a matching output and input."));
        if (dst["node"] == QJsonValue("voice_in") && !isHardwareInput(src["node"].toString()))
            throw Error(QStringLiteral("Choose a physical microphone for Voice Mic."));
        QHash<qint64, QSet<qint64>> adjacent;
        for (const auto &pair : links | internal) {
            if (pair != NodePair{source, old})
                adjacent[pair.first].insert(pair.second);
        }
        QList<qint64> next{target};
        QSet<qint64> visited;
        while (!next.isEmpty()) {
            const auto id = next.takeLast();
            if (id == source)
                throw Error(QStringLiteral("This cable would create a feedback loop."));
            if (!visited.contains(id)) {
                visited.insert(id);
                next.append(adjacent.value(id).values());
            }
        }
    }

    qint64 match(const QJsonObject &rule, const QString &field) const {
        const auto matches = byKey.value(rule[field].toString());
        const auto token = rule[field + "Id"].toString();
        if (!token.isEmpty()) {
            for (const auto id : matches) {
                if (nodes.value(id)["id"] == QJsonValue(token))
                    return id;
            }
            return 0;
        }
        return matches.size() == 1 ? matches.front() : 0;
    }

    bool expiredPlayback(const QJsonObject &rule) const {
        if (coreCookie.isEmpty() || coreCookie != QString::number(coreCookie.toUInt()) || !playbackRule(rule))
            return false;
        // Only a complete cookie:serial token from another PipeWire server
        // proves that this particular playback stream can no longer return.
        for (const auto *field : {"sourceId", "targetId"}) {
            const auto token = rule[field].toString();
            const auto colon = token.indexOf(':');
            if (colon < 1) continue;
            const auto server = token.first(colon);
            const auto serial = token.sliced(colon + 1);
            if (server != coreCookie && server == QString::number(server.toUInt()) &&
                serial == QString::number(serial.toULongLong()))
                return true;
        }
        return false;
    }

    bool fluxerRoute(const QJsonObject &rule) const {
        // Ignore both directions, including stale session IDs. Otherwise
        // an old workaround can interrupt native capture or add a second mix.
        for (const auto id : fluxerCapture) {
            const auto key = nodes.value(id).value("key");
            if (rule["source"] == key || rule["target"] == key) return true;
        }
        return false;
    }

    QJsonArray updateRules(QJsonArray rules, qint64 source, qint64 target, bool connected) const {
        QJsonObject rule{{"connected", connected}};
        const auto set = [&](const QString &field, qint64 id) {
            const auto node = nodes.value(id);
            rule.insert(field, node["key"]);
            if (sessionOnly.contains(id) || byKey.value(node["key"].toString()).size() > 1)
                rule.insert(field + "Id", node["id"]);
        };
        set("source", source);
        set("target", target);
        if (playbackRule(rule)) {
            replaceRule(rules, rule);
            return rules;
        }
        QJsonArray updated;
        for (const auto &entry : rules) {
            const auto previous = entry.toObject();
            const auto from = match(previous, "source");
            const auto to = match(previous, "target");
            const bool same = previous["source"] == rule["source"] && previous["target"] == rule["target"] &&
                              (!from || from == source) && (!to || to == target);
            if (!same)
                updated.append(entry);
        }
        updated.append(rule);
        return updated;
    }

    QString identity(qint64 source, qint64 target) const {
        QJsonArray result;
        for (const auto id : {source, target}) {
            QStringList keys;
            for (const auto &port : ports.value(id)) {
                const auto serial = port.contains("object.serial") ? port["object.serial"] : port["port.id"];
                keys.append(compact({serial, port["audio.channel"].toString()}));
            }
            std::sort(keys.begin(), keys.end());
            result.append(QJsonArray{nodes.value(id)["id"], QJsonArray::fromStringList(keys)});
        }
        return compact(result);
    }
};

QJsonArray loadRules() {
    const auto path = settingsPath();
    if (!QFileInfo::exists(path))
        return {};
    const auto doc = parseJson(readText(path).toUtf8());
    if (!doc.isArray())
        throw Error(QStringLiteral("Invalid Nodes routing settings."));
    const auto rules = doc.array();
    for (const auto &entry : rules) {
        const auto rule = entry.toObject();
        if (!rule["connected"].isBool() || !rule["source"].isString() || !rule["target"].isString())
            throw Error(QStringLiteral("Invalid Nodes routing settings."));
    }
    return rules;
}

void saveRules(const QJsonArray &rules) {
    writeText(settingsPath(), QString::fromUtf8(QJsonDocument(rules).toJson()));
}

void switchMic(const QString &name) {
    if (name.isEmpty())
        disconnectMicrophoneUnlocked();
    else
        switchMicrophoneUnlocked(name);
}

void validateEdit(const Graph &graph, qint64 source, qint64 target, qint64 old) {
    if (graph.fluxerCapture.contains(source) || graph.fluxerCapture.contains(target) ||
        graph.fluxerCapture.contains(old))
        throw Error("Fluxer screen audio is managed automatically. Use the A2 sends or Fluxer’s audio settings.");
    if (graph.participants.contains(source))
        throw Error("This caller is managed in Fluxer voices. Adjust the caller there.");
    if (graph.processed.contains(source) || graph.privateNodes.contains(source) ||
        graph.privateNodes.contains(target) || graph.privateNodes.contains(old))
        throw Error("This connection is managed by a volume rule. Edit the rule to change it.");
    graph.validate(source, target, old);
    for (auto id : {source, target, old})
        if (Playback::reserved(graph.nodes.value(id)["node"].toString()))
            throw Error("This route is reserved for bit-perfect playback.");
    if (target && graph.links.contains({source, target}))
        throw Error(QStringLiteral("That cable already exists."));
}

// A new cable and a drag of an existing cable must establish the same
// preference. A separate disconnect can leave the new edit without an old bus.
bool rememberFluxerDestination(const Graph &graph, qint64 source, qint64 target, qint64 old, QJsonArray &rules) {
    const auto playback = graph.fluxerPlayback.value(source);
    if (playback.isEmpty()) return false;
    const auto previous = graph.nodes.value(old).value("key");
    const auto destination = graph.nodes.value(target).value("key");
    const bool save = mixerBus(destination);
    if (!save && !mixerBus(previous)) return false;
    for (qsizetype i = rules.size(); i-- > 0;) {
        const auto rule = rules[i].toObject();
        if (rule["source"] == playback) {
            // Disconnecting or moving away from the remembered bus releases it.
            if (save || rule["target"] == previous) rules.removeAt(i);
        } else if (save && mixerBus(rule["target"])) {
            const auto key = QJsonDocument::fromJson(rule["source"].toString().toUtf8()).array();
            if (key[0] == "audio" && key[1] == "app" && key[2] == graph.nodes.value(source)["node"])
                rules.removeAt(i);
        }
    }
    if (save)
        rules.append(QJsonObject{{"source", playback}, {"target", destination}, {"connected", true}});
    return save;
}

// Resolve the saved preference afresh for each graph. The resulting rules
// carry full stream tokens, so an ID reused during an edit still cannot match.
QJsonArray liveRules(const Graph &graph, const QJsonArray &rules) {
    QJsonArray result;
    for (const auto &entry : rules) {
        const auto rule = entry.toObject();
        const auto key = rule["source"].toString();
        if (!key.startsWith("fluxer-playback:")) {
            result.append(entry);
            continue;
        }
        if (!rule["connected"].toBool() || !mixerBus(rule["target"]) || !graph.match(rule, "target"))
            continue;
        for (auto it = graph.fluxerPlayback.cbegin(); it != graph.fluxerPlayback.cend(); ++it) {
            if (it.value() != key) continue;
            const auto src = graph.nodes.value(it.key());
            QJsonObject route{{"source", src["key"]}, {"sourceId", src["id"]},
                              {"target", rule["target"]}, {"connected", true}};
            result.append(route);
            for (const auto &[from, to] : graph.links) {
                if (from != it.key()) continue;
                const auto other = graph.nodes.value(to).value("key");
                if (other == rule["target"] || !mixerBus(other)) continue;
                route["target"] = other;
                route["connected"] = false;
                result.append(route);
            }
        }
    }
    return result;
}

void applyEdit(const Graph &graph, const QList<qint64> &sources, qint64 target, qint64 old, QJsonArray rules) {
    const auto source = sources.first();
    const bool newMic = graph.nodes.value(target)["node"] == QJsonValue("voice_in");
    const bool oldMic = graph.nodes.value(old)["node"] == QJsonValue("voice_in");
    const auto media = graph.nodes.value(source)["media"].toString();
    const bool shared = rememberFluxerDestination(graph, source, target, old, rules);
    const bool replaceBus = shared && mixerBus(graph.nodes.value(old).value("key"));
    for (auto member : sources) {
        validateEdit(graph, member, target, old);
        if (old && !oldMic && !replaceBus)
            rules = graph.updateRules(rules, member, old, false);
        if (target && !newMic && !shared)
            rules = graph.updateRules(rules, member, target, true);
    }
    if (newMic || oldMic) {
        FileLock lock(microphoneLock());
        const auto saved = selectedMicrophone();
        std::optional<QJsonArray> updated;
        try {
            if (newMic)
                switchMic(graph.nodes.value(source)["node"].toString());
            if (old)
                updated = editLinks(graph.objects, source, newMic ? 0 : target, old, media);
            if (oldMic)
                switchMic({});
            if (target && old)
                saveRules(rules);
        } catch (const std::exception &error) {
            bool restored = true;
            try {
                if (updated) {
                    if (newMic)
                        editLinks(*updated, source, old);
                    else if (target)
                        editLinks(*updated, source, 0, target);
                }
            } catch (const std::exception &) {
                restored = false;
            }
            try {
                switchMic(saved);
            } catch (const std::exception &) {
                restored = false;
            }
            if (!restored)
                throw Error(QStringLiteral("%1. Some links could not be restored.").arg(QString::fromUtf8(error.what())));
            throw;
        }
    } else {
        auto updated = graph.objects;
        QList<qint64> applied;
        auto change = [&](qint64 member, qint64 to, qint64 from) {
            if (sources.size() > 1) {
                // The preceding edit can refresh ports. Never use a recycled
                // PipeWire ID, including when rolling earlier members back.
                const Graph current(updated);
                for (auto id : {member, to, from})
                    if (id && current.nodes.value(id)["id"] != graph.nodes.value(id)["id"])
                        throw Error("The playback group changed. Please try again.");
                validateEdit(current, member, to, from);
            }
            updated = editLinks(updated, member, to, from, media);
        };
        try {
            for (auto member : sources) {
                change(member, target, old);
                applied.prepend(member);
            }
            saveRules(rules);
        } catch (const std::exception &error) {
            bool restored = true;
            for (auto member : std::as_const(applied)) {
                try {
                    change(member, old, target);
                } catch (const std::exception &) {
                    restored = false;
                }
            }
            if (!restored)
                throw Error(QStringLiteral("%1. Some links could not be restored.").arg(QString::fromUtf8(error.what())));
            throw;
        }
    }
}

void edit(const QJsonObject &command) {
    if (command["op"] != QJsonValue("edit"))
        throw Error(QStringLiteral("Unknown graph command."));
    QDir().mkpath(QFileInfo(settingsPath()).absolutePath());
    FileLock lock(settingsLock());
    const Graph graph(dumpGraph());
    // Only a group re-derived from this locked snapshot is a valid edit
    // source. Stale or fabricated member lists cannot select other streams.
    auto sources = graph.fluxerGroups.value(command["source"].toString());
    if (sources.isEmpty())
        sources.append(graph.resolve(command["source"]));
    applyEdit(graph, sources, graph.resolve(command["target"]), graph.resolve(command["old"]),
              effectiveRules(loadRules()));
}

void enforceMicDisconnect(Graph &graph) {
    // Live disconnects and older filters can still attract fallback links,
    // including virtual sink monitors. No source is valid without a selection.
    const auto links = graph.links;
    for (const auto &[source, target] : links) {
        if (graph.nodes.value(target)["node"] != QJsonValue("voice_in"))
            continue;
        if (!QFileInfo::exists(configPath()) || !selectedMicrophone().isEmpty())
            break;
        FileLock lock(microphoneLock());
        if (selectedMicrophone().isEmpty())
            graph = Graph(editLinks(graph.objects, source, 0, target));
    }
}

void prepareRoutes(SavedRoutePolicy &policy, Graph &graph) {
    if (cleanPatchConverters(graph.objects)) {
        graph = Graph(dumpGraph());
        policy.seen.clear();
    }
    enforceMicDisconnect(graph);
    // Old manual patches can linger independently of the saved rules and
    // WirePlumber. Remove only redundant A2 monitor cables, never a pool
    // member, an app's native link to it, or the selected reader.
    const auto stale = graph.obsoleteCaptures;
    for (const auto &[source, target] : stale) {
        if (graph.obsoleteCaptures.contains({source, target}))
            graph = Graph(editLinks(graph.objects, source, 0, target));
    }
}

QString reconcile(SavedRoutePolicy &policy, Graph &graph, const QJsonArray &rules, bool recordersOnly = false) {
    if (!recordersOnly)
        prepareRoutes(policy, graph);
    // An ambiguous stream remains ambiguous while either matching token is still present.
    QSet<QString> live;
    for (const auto &node : graph.nodes)
        live.insert(node["id"].toString());
    policy.ambiguous.intersect(live);
    // An unqualified rule can also match a token-specific rule for the
    // same live endpoint. Use this equivalence only during reconciliation.
    QHash<QString, QString> uniqueIds;
    for (auto it = graph.byKey.cbegin(); it != graph.byKey.cend(); ++it) {
        const auto &ids = it.value();
        if (ids.size() > 1) {
            for (const auto id : ids)
                policy.ambiguous.insert(graph.nodes.value(id)["id"].toString());
        } else if (!ids.isEmpty()) {
            const auto token = graph.nodes.value(ids.front())["id"].toString();
            if (!policy.ambiguous.contains(token)) uniqueIds.insert(it.key(), token);
        }
    }

    QList<QJsonObject> ordered;
    for (const auto &rule : effectiveRules(liveRules(graph, rules), uniqueIds))
        ordered.append(rule.toObject());
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto &left, const auto &right) {
        return left["connected"].toBool() < right["connected"].toBool();
    });
    const auto now = Clock::now();
    for (auto it = policy.lastRemove.begin(); it != policy.lastRemove.end();) {
        if (now - it.value() >= 2s)
            it = policy.lastRemove.erase(it);
        else
            ++it;
    }
    QSet<QString> seen;
    QHash<QString, SavedRoutePolicy::Failure> failures;
    QString warning;
    policy.retryAt.reset();
    const auto retry = [&](const QString &key, const SavedRoutePolicy::Failure &failure) {
        failures.insert(key, failure);
        warning = failure.message;
        if (failure.due && (!policy.retryAt || *failure.due < *policy.retryAt))
            policy.retryAt = failure.due;
    };
    for (const auto &rule : ordered) {
        if (graph.fluxerRoute(rule)) continue;
        const auto source = graph.match(rule, "source");
        const auto target = graph.match(rule, "target");
        const auto src = graph.nodes.value(source);
        const auto dst = graph.nodes.value(target);
        const bool recording = src["node"] == "voice_out" && dst["kind"] == "consumer";
        if (recordersOnly && (!recording || !rule["connected"].toBool() || !graph.voiceRecorders.contains(target)))
            continue;
        if (!source || !target || (!rule.contains("sourceId") && policy.ambiguous.contains(src["id"].toString())) ||
            (!rule.contains("targetId") && policy.ambiguous.contains(dst["id"].toString()))) {
            if (graph.byKey.contains(rule["source"].toString()) && graph.byKey.contains(rule["target"].toString()) &&
                !graph.expiredPlayback(rule))
                warning = "A saved route needs relinking. Its stream cannot be identified safely.";
            continue;
        }
        if (graph.privateNodes.contains(source) || graph.privateNodes.contains(target) ||
            graph.processed.contains(source)) continue;
        if (Playback::reserved(src["node"].toString()) || Playback::reserved(dst["node"].toString())) continue;
        if (dst["node"] == QJsonValue("voice_in"))
            continue;
        const auto media = src["media"].toString();
        const auto identity = graph.identity(source, target);
        const auto connect = rule["connected"].toBool();
        // A paused route can be complete before negotiation. Its endpoint and
        // port identities won't change when it resumes, so don't cache it yet.
        const auto remember = [&] {
            if (!graph.unconfirmed.contains({source, target}))
                seen.insert(identity);
        };
        bool restoringPorts = false;
        if (connect) {
            if (!src["output"].toBool()) continue;
            // A default source change can drop Voice Mic from a running call
            // without replacing either port. Check the actual recording links.
            const bool seenBefore = policy.seen.contains(identity);
            const bool lostRecording = recording && !graph.links.contains({source, target});
            // A user may have moved the live recorder elsewhere. Never mix
            // Voice Mic into it while waiting for that input to go away.
            if ((recordersOnly || (lostRecording && seenBefore)) &&
                std::any_of(graph.links.cbegin(), graph.links.cend(),
                            [target](const auto &link) { return link.second == target; })) {
                if (seenBefore) seen.insert(identity);
                continue;
            }
            const bool lostPlayback = graph.fluxerPlayback.contains(source) && !graph.links.contains({source, target});
            const bool cached = seenBefore && !lostRecording && !lostPlayback &&
                                !graph.unconfirmed.contains({source, target});
            const auto state = cached ? PatchState::Complete : patchState(graph.objects, source, target, media);
            if (state == PatchState::Complete) {
                remember();
                continue;
            }
            // Both watchers reconcile on link changes. A busy channel can
            // become idle without changing either endpoint's port identity.
            if (state == PatchState::WaitingForIdle) {
                warning = QStringLiteral("Waiting for %1 to be free to restore missing playback ports.")
                              .arg(dst["name"].toString());
                continue;
            }
            // A verified mixer sink can lose even its last input port.
            restoringPorts = state == PatchState::NeedsPorts;
            if (!dst["input"].toBool() && !restoringPorts) continue;
        } else if (!graph.links.contains({source, target})) {
            continue;
        } else if (policy.lastRemove.contains(identity)) {
            warning = "Another routing tool reconnected a removed cable.";
            continue;
        }

        const auto key = identity + (connect ? "+" : "-");
        const auto previous = policy.failures.constFind(key);
        int attempt = 0;
        if (previous != policy.failures.cend()) {
            attempt = previous->attempt;
            if (!previous->due || *previous->due > now) {
                retry(key, previous.value());
                continue;
            }
        }
        try {
            if (connect) {
                graph.validate(source, target, 0, restoringPorts);
                bool created = false;
                const auto start = Clock::now();
                graph = Graph(editLinks(graph.objects, source, target, 0, media, &created));
                if (recording && created)
                    qInfo().noquote() << QStringLiteral("mic-recovery event=recorder-linked target_id=%1 edit_ms=%2")
                        .arg(target).arg(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
                remember();
            } else {
                graph = Graph(editLinks(graph.objects, source, 0, target, media));
                policy.lastRemove.insert(identity, now);
            }
        } catch (const std::exception &error) {
            SavedRoutePolicy::Failure failure{attempt + 1, {}, QStringLiteral("Could not restore a saved route: %1")
                                                                         .arg(QString::fromUtf8(error.what()))};
            if (attempt < 2)
                failure.due = Clock::now() + (attempt ? 1500ms : 500ms);
            retry(key, failure);
        }
    }
    policy.seen = std::move(seen);
    policy.failures = std::move(failures);
    return warning;
}

QJsonObject refresh(SavedRoutePolicy &policy) {
    if (!QFileInfo::exists(settingsPath()) &&
        !(QFileInfo::exists(configPath()) && readText(configPath()).contains(DisconnectedMic))) {
        const Graph graph(dumpGraph());
        if (graph.obsoleteCaptures.isEmpty())
            return graph.snapshot();
    }
    QDir().mkpath(QFileInfo(settingsPath()).absolutePath());
    FileLock lock(settingsLock());
    const Graph graph(dumpGraph());
    try {
        auto updated = graph;
        const auto warning = reconcile(policy, updated, loadRules());
        return updated.snapshot(warning);
    } catch (const std::exception &error) {
        policy.retryAt.reset();
        return graph.snapshot(QStringLiteral("Could not restore saved connections: %1").arg(QString::fromUtf8(error.what())));
    }
}

volatile std::sig_atomic_t stopping = 0;
void requestStop(int) { stopping = 1; }

int watch() {
    stopping = 0;
    const auto previous = std::signal(SIGTERM, requestStop);
    const auto previousPipe = std::signal(SIGPIPE, requestStop);
    QEventLoop loop;
    QProcess monitor;
    monitor.setStandardInputFile(QProcess::nullDevice());
    monitor.setStandardErrorFile(QProcess::nullDevice());
    QTimer update, reconnect, termination;
    update.setSingleShot(true);
    reconnect.setSingleShot(true);
    termination.setInterval(100);
    SavedRoutePolicy policy;
    bool paused = false;
    const auto schedule = [&](int delay) {
        if (!paused && (!update.isActive() || update.remainingTime() > delay))
            update.start(delay);
    };
    QObject::connect(&update, &QTimer::timeout, &loop, [&] {
        int delay = 10000;
        try {
            printJson(refresh(policy));
            if (policy.retryAt) {
                const auto wait = std::chrono::ceil<std::chrono::milliseconds>(*policy.retryAt - Clock::now()).count();
                delay = int(std::clamp<qint64>(wait, 0, delay));
            }
        } catch (const std::exception &error) {
            printJson({{"op", "graph"}, {"nodes", QJsonArray{}}, {"links", QJsonArray{}},
                       {"warning", QStringLiteral("Graph unavailable: %1").arg(QString::fromUtf8(error.what()))}});
        }
        update.start(delay);
    });
    const auto start = [&] { monitor.start("stdbuf", {"-oL", "pw-link", "-mioIl"}); };
    const auto stop = [&] {
        if (monitor.state() == QProcess::NotRunning)
            return;
        monitor.terminate();
        if (!monitor.waitForFinished(1000)) {
            monitor.kill();
            monitor.waitForFinished(1000);
        }
    };
    QObject::connect(&reconnect, &QTimer::timeout, &loop, start);
    QObject::connect(&monitor, &QProcess::started, &loop, [&] { schedule(0); });
    QObject::connect(&monitor, &QProcess::readyReadStandardOutput, &loop, [&] {
        monitor.readAllStandardOutput();
        schedule(160);
    });
    QObject::connect(&monitor, &QProcess::finished, &loop, [&] {
        if (!paused)
            reconnect.start(1000);
    });
    QObject::connect(&monitor, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError error) {
        if (!paused && error == QProcess::FailedToStart)
            reconnect.start(1000);
    });
    QObject::connect(&termination, &QTimer::timeout, &loop, [&] {
        if (stopping)
            loop.quit();
    });
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QByteArray pending;
    QObject::connect(&input, &QSocketNotifier::activated, &loop, [&] {
        char buffer[4096];
        const auto length = ::read(STDIN_FILENO, buffer, sizeof buffer);
        if (length < 0 && (errno == EINTR || errno == EAGAIN))
            return;
        if (length <= 0) {
            input.setEnabled(false);
            loop.quit();
            return;
        }
        pending.append(buffer, length);
        qsizetype newline = 0;
        while ((newline = pending.indexOf('\n')) >= 0) {
            const auto command = pending.first(newline);
            pending.remove(0, newline + 1);
            QString error;
            try {
                const auto doc = parseJson(command);
                if (!doc.isObject())
                    throw Error(QStringLiteral("Invalid command."));
                const auto op = doc.object()["op"].toString();
                if (op == "pause") {
                    // Commands are ordered, so an edit already submitted finishes
                    // before we release the monitor. Keep the ambiguity history.
                    paused = true;
                    update.stop();
                    reconnect.stop();
                    stop();
                    printJson({{"op", "paused"}});
                    continue;
                }
                if (op == "resume") {
                    if (paused) {
                        paused = false;
                        start();
                        schedule(0);
                    }
                    continue;
                }
                edit(doc.object());
            } catch (const std::exception &problem) {
                error = QString::fromUtf8(problem.what());
            }
            printJson({{"op", "result"}, {"error", error}});
            schedule(0);
        }
    });
    start();
    schedule(0);
    termination.start();
    loop.exec();
    std::signal(SIGTERM, previous);
    std::signal(SIGPIPE, previousPipe);
    stop();
    return 0;
}
} // namespace

namespace {
// Pulse and WirePlumber remember the selected sink separately from the
// actual graph links. Moving only the links lets WirePlumber replace them
// with the default device when the previous sink is removed.
QString pulseIndex(const QJsonValue &token, const QString &sinkName) {
    int sink = -1;
    for (const auto &entry : parseJson(run("pactl", {"-f", "json", "list", "sinks"})).array()) {
        const auto value = entry.toObject();
        if (value["name"] == sinkName) sink = value["index"].toInt(-1);
    }
    if (sink < 0) return {};
    for (const auto &entry : parseJson(run("pactl", {"-f", "json", "list", "sink-inputs"})).array()) {
        const auto value = entry.toObject();
        const auto serial = value["properties"].toObject()["object.serial"].toVariant().toString();
        if (value["sink"].toInt(-1) == sink && !serial.isEmpty() && token.toString().endsWith(":" + serial))
            return QString::number(value["index"].toInteger());
    }
    return {};
}

void movePlayback(const QString &index, const QString &sink, const QJsonValue &token) {
    run("pactl", {"move-sink-input", index, sink});
    for (int tries = 0; tries < 35; ++tries) {
        if (pulseIndex(token, sink) == index) return;
        QThread::msleep(35);
    }
    throw Error("Could not verify active playback on " + sink);
}
} // namespace

std::function<void()> transferBus(const QString &oldName, const QString &newName) {
    Graph graph(dumpGraph());
    auto endpoint = [&](const QString &name) -> qint64 {
        qint64 id = 0;
        for (auto it = graph.nodes.cbegin(); it != graph.nodes.cend(); ++it)
            if (it.value()["node"] == name && it.value()["kind"] == "sink") {
                if (id) throw Error("The bus name is ambiguous.");
                id = it.key();
            }
        if (!id) throw Error("Channel disappeared. Please try again.");
        return id;
    };
    const auto old = endpoint(oldName), target = endpoint(newName);
    const auto original = loadRules();
    const auto rules = effectiveRules(original);
    const bool existed = QFileInfo::exists(settingsPath());
    QJsonArray updated;
    // A deleted monitor must never silently subscribe a recorder to a
    // different mix. Only move playback destinations to the replacement.
    const auto busKey = [](const QJsonValue &value) {
        const auto fields = QJsonDocument::fromJson(value.toString().toUtf8()).array();
        return fields.size() >= 3 && fields[1] == "sink" ? fields[2].toString() : QString{};
    };
    for (const auto &entry : rules) {
        const auto rule = entry.toObject();
        if (busKey(rule["source"]) != oldName && busKey(rule["target"]) != oldName)
            updated.append(rule);
    }
    for (const auto &entry : rules) {
        auto rule = entry.toObject();
        if (busKey(rule["source"]) == oldName || busKey(rule["target"]) != oldName ||
            !rule["connected"].toBool() || busKey(rule["source"]) == newName) continue;
        rule["target"] = graph.nodes.value(target)["key"];
        rule.remove("targetId");
        replaceRule(updated, rule);
    }

    // Remember session tokens, never numeric ids, across rollback.
    const auto replacement = graph.nodes.value(target)["id"];
    struct Move {
        QJsonValue token;
        bool alreadyConnected;
        QString pulse;
    };
    QList<Move> moved;
    const auto previousDefault = QString::fromUtf8(run("pactl", {"get-default-sink"})).trimmed();
    auto undo = [=](const auto &changes) {
        bool restored = true;
        for (const auto &[token, alreadyConnected, pulse] : changes) {
            try {
                const Graph current(dumpGraph());
                if (!pulse.isEmpty()) {
                    if (pulseIndex(token, oldName) == pulse) continue;
                    if (pulseIndex(token, newName) != pulse) throw Error("Playback stream changed.");
                    movePlayback(pulse, oldName, token);
                    continue;
                }
                qint64 oldId = 0;
                for (auto it = current.nodes.cbegin(); it != current.nodes.cend(); ++it)
                    if (it.value()["node"] == oldName && it.value()["kind"] == "sink") oldId = it.key();
                if (!oldId) throw Error("The previous bus is unavailable.");
                editLinks(current.objects, current.resolve(token), oldId,
                          alreadyConnected ? 0 : current.resolve(replacement));
            } catch (const std::exception &) {
                restored = false;
            }
        }
        if (previousDefault == oldName &&
            QString::fromUtf8(run("pactl", {"get-default-sink"})).trimmed() == newName)
            run("pactl", {"set-default-sink", oldName});
        if (updated != original) {
            if (existed) saveRules(original);
            else if (QFileInfo::exists(settingsPath()) && !QFile::remove(settingsPath())) restored = false;
        }
        if (!restored) throw Error("Some original connections could not be restored.");
    };
    try {
        const auto links = graph.links;
        for (const auto &[source, destination] : links) {
            if (destination != old || !graph.nodes.contains(source)) continue;
            const auto node = graph.nodes.value(source);
            if (node["kind"] != "app") continue;
            graph.validate(source, target, old);
            const bool connected = graph.links.contains({source, target});
            const auto index = connected ? QString{} : pulseIndex(node["id"], oldName);
            if (!index.isEmpty()) {
                moved.prepend({node["id"], false, index});
                movePlayback(index, newName, node["id"]);
                graph = Graph(dumpGraph());
            } else {
                graph = Graph(editLinks(graph.objects, source, connected ? 0 : target, old));
                moved.prepend({node["id"], connected, {}});
            }
        }
        if (previousDefault == oldName) run("pactl", {"set-default-sink", newName});
        if (updated != original) saveRules(updated);
    } catch (...) {
        undo(moved);
        throw;
    }
    return [undo, moved] { undo(moved); };
}

static void reportWarning(SavedRoutePolicy &policy, const QString &warning) {
    if (!warning.isEmpty() && warning != policy.lastWarning)
        qWarning().noquote() << warning;
    policy.lastWarning = warning;
}

void synchronizeRoutes(SavedRoutePolicy &policy, const BeforeReconcile &beforeReconcile) {
    QDir().mkpath(QFileInfo(settingsPath()).absolutePath());
    FileLock lock(settingsLock());
    Graph graph(dumpGraph());
    const auto rules = loadRules();
    if (beforeReconcile) {
        NodePairs managed;
        for (const auto &entry : liveRules(graph, rules)) {
            const auto rule = entry.toObject();
            if (graph.fluxerRoute(rule)) continue;
            const auto source = graph.match(rule, "source");
            const auto target = graph.match(rule, "target");
            if (source && target)
                managed.insert({source, target});
        }
        for (const auto source : graph.processed)
            for (auto it = graph.nodes.cbegin(); it != graph.nodes.cend(); ++it)
                managed.insert({source, it.key()});
        beforeReconcile(graph.objects, managed);
    }
    // The defaults service needs no Nodes snapshot. Unrelated graph events
    // still recheck every rule, but need not repeat an unchanged warning.
    reportWarning(policy, reconcile(policy, graph, rules));
}

void recoverVoiceRecorders(SavedRoutePolicy &policy, const QJsonArray &objects) {
    if (!QFileInfo::exists(settingsPath())) return;
    FileLock lock(settingsLock(), true);
    if (!lock.locked()) return;
    // A missed port event must not leave an open recorder detached forever.
    // Reuse the health snapshot and the normal saved-rule and ambiguity checks.
    Graph graph(objects);
    auto detached = graph.voiceRecorders;
    for (const auto &link : graph.links)
        detached.remove(link.second);
    // The defaults service may have restored the link since the health snapshot.
    if (!detached.isEmpty())
        graph = Graph(dumpGraph());
    reportWarning(policy, reconcile(policy, graph, loadRules(), true));
}

int watchNodes(const QStringList &args) {
    if (args == QStringList{"watch"})
        return watch();
    if (args == QStringList{"snapshot"}) {
        printJson(Graph(dumpGraph()).snapshot());
        return 0;
    }
    if (args == QStringList{"snapshot", "-"}) {
        QFile stream;
        if (!stream.open(stdin, QIODevice::ReadOnly))
            throw Error(stream.errorString());
        const auto doc = parseJson(stream.readAll());
        if (!doc.isArray())
            throw Error(QStringLiteral("Expected a PipeWire object list"));
        printJson(Graph(doc.array()).snapshot());
        return 0;
    }
    throw Error(QStringLiteral("Usage: audio-matrix-helper nodes watch | snapshot [-]"));
}
} // namespace Matrix
