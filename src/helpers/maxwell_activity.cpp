#include "maxwell_activity.h"

#include <QHash>
#include <QJsonObject>
#include <QSet>

namespace Maxwell {
namespace {
bool internalCapture(const QJsonObject &props) {
    const auto name = props["node.name"].toString();
    if (name == "voice_in" || name == "matrix_mic_return" || name.startsWith("matrix_meter_") ||
        name.startsWith("ee_sie_") || name.startsWith("ee_soe_") || name == "easyeffects_source")
        return true;
    if (name.startsWith("bus_") && (name.endsWith("_maxwell_in") || name.endsWith("_spdif_in") ||
                                    name.endsWith("_stream_in")))
        return true;
    // Recording software can also use a monitor or passive link.
    // Exempt identifiable meters only.
    return props["media.name"] == "Peak detect" || props["media.role"].toString().toLower() == "meter";
}

bool communication(const QJsonObject &props) {
    const auto role = props["media.role"].toString().toLower();
    if (role == "communication" || role == "phone" || props["media.category"] == "Duplex")
        return true;
    for (const auto *key : {"node.name", "media.name", "application.name", "application.process.binary"}) {
        const auto value = props[key].toString().toLower();
        if (value.contains("webrtc") || value.contains("discord"))
            return true;
    }
    return false;
}
} // namespace

bool safeToReset(const QJsonArray &graph) {
    QHash<int, QJsonObject> nodes;
    QSet<int> ids, active, previews;
    QList<QPair<int, int>> links;
    bool core = false, audio = false;
    for (const auto &entry : graph) {
        const auto object = entry.toObject();
        const int id = object["id"].toInt(-1);
        const auto type = object["type"].toString();
        if (id < 0 || ids.contains(id) || !type.startsWith("PipeWire:Interface:"))
            return false;
        ids.insert(id);
        const auto info = object["info"].toObject();
        const auto state = info["state"].toString();
        if (type == "PipeWire:Interface:Core") {
            if (id != 0 || info["cookie"].toInteger(-1) < 0)
                return false;
            core = true;
        } else if (type == "PipeWire:Interface:Node") {
            const auto props = info["props"].toObject();
            const auto media = props["media.class"].toString();
            const auto name = props["node.name"].toString();
            // Clock drivers and EasyEffects DSP stages can lack a media
            // class. Recorders downstream of the DSP still appear as streams.
            const bool processing = props["node.driver"].toVariant().toBool() || props["media.role"] == "DSP";
            if (name.isEmpty() || (media.isEmpty() && !processing) ||
                (state != "running" && state != "idle" && state != "suspended" && state != "error"))
                return false;
            // Discord can be rebuilding its share links. Its always-on A2
            // clock is a separate playback node and is harmless.
            if (name == "discord_capture" || props["application.name"] == "discord_capture")
                return false;
            // A call can park both streams while the participant is deafened.
            if ((media == "Stream/Input/Audio" || media == "Stream/Output/Audio") &&
                name != "matrix_discord_clock" && communication(props))
                return false;
            audio |= media.startsWith("Audio/Source") || media.startsWith("Audio/Sink");
            nodes.insert(id, props);
            if (state == "running")
                active.insert(id);
        } else if (type == "PipeWire:Interface:Link") {
            const int from = info["output-node-id"].toInt(-1), to = info["input-node-id"].toInt(-1);
            // A paused player can retain "init" links indefinitely. Treat
            // them as busy if either end is a recorder or a call.
            if (state != "paused" && state != "active" && state != "init")
                return false;
            links.append({from, to});
            if (state != "paused") {
                active.insert(from);
                active.insert(to);
            }
        }
    }
    if (!core || !audio)
        return false;

    for (auto [from, to] : links) {
        if (!nodes.contains(from) || !nodes.contains(to))
            return false;
        const auto target = nodes.value(to);
        if (target["media.class"] == "Stream/Input/Video" && active.contains(to)) {
            if (nodes.value(from)["node.name"] != "kwin_wayland" ||
                (target["node.name"] != "plasmashell" && target["application.name"] != "plasmashell"))
                return false;
            previews.insert(to);
        }
    }
    // Check every real consumer regardless of source, including recorders
    // downstream of EasyEffects and calls with a locally muted microphone.
    for (int id : active) {
        const auto props = nodes.value(id);
        const auto media = props["media.class"].toString();
        if (media == "Stream/Input/Video" && !previews.contains(id))
            return false;
        if (media == "Stream/Input/Audio" && !internalCapture(props))
            return false;
    }
    return true;
}
} // namespace Maxwell
