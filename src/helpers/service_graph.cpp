#include "common.h"
#include "devices.h"
#include "live_graph.h"
#include "../layout.h"

#include <QRegularExpression>
#include <QSet>

namespace Matrix {
QSet<QString> nodeNames() {
    QSet<QString> names;
    for (const auto item : dumpGraph()) {
        const auto node = item.toObject();
        if (node.value(QStringLiteral("type")) == QStringLiteral("PipeWire:Interface:Node"))
            names.insert(node.value(QStringLiteral("info")).toObject().value(QStringLiteral("props"))
                             .toObject().value(QStringLiteral("node.name")).toString());
    }
    return names;
}

QJsonObject streamBus() {
    return {
        {QStringLiteral("factory.name"), QStringLiteral("support.null-audio-sink")},
        {QStringLiteral("node.name"), QStringLiteral("bus_stream")},
        {QStringLiteral("node.description"), QStringLiteral("A2 Stream")},
        {QStringLiteral("media.class"), QStringLiteral("Audio/Sink")},
        {QStringLiteral("audio.channels"), 2},
        {QStringLiteral("audio.position"), QJsonArray{QStringLiteral("FL"), QStringLiteral("FR")}},
        {QStringLiteral("monitor.channel-volumes"), true},
        {QStringLiteral("priority.session"), 1},
    };
}

void createBus(QJsonObject bus) {
    bus.insert(QStringLiteral("object.linger"), true);
    bus.insert(QStringLiteral("audio.matrix.owner"), "audio-matrix");
    const auto properties = QString::fromUtf8(QJsonDocument(bus).toJson(QJsonDocument::Compact));
    run(QStringLiteral("pw-cli"), {QStringLiteral("create-node"), QStringLiteral("adapter"), properties}, 5000);
}

void ensureBuses(const QString &definitions) {
    const auto source = readText(definitions);
    const auto objects = parseJson(source.mid(source.indexOf(u'=') + 1).toUtf8());
    if (!objects.isArray())
        throw Error(QStringLiteral("Invalid Audio Matrix bus definitions"));
    QList<QJsonObject> buses;
    for (const auto node : objects.array())
        buses.append(node.toObject().value(QStringLiteral("args")).toObject());
    if (MatrixLayout::load().a2) buses.append(streamBus());
    const auto existing = nodeNames();
    QSet<QString> required;
    for (auto &bus : buses) {
        const auto name = bus.value(QStringLiteral("node.name")).toString();
        if (name.isEmpty())
            throw Error(QStringLiteral("Audio Matrix bus is missing a node name"));
        required.insert(name);
        if (!existing.contains(name)) {
            createBus(bus);
        }
    }
    auto missing = (required - nodeNames()).values();
    if (!missing.isEmpty()) {
        missing.sort();
        throw Error(QStringLiteral("Could not create PipeWire buses %1").arg(missing.join(QStringLiteral(", "))));
    }
}

QString filterConfig(QString source) {
    // The source tree also supports LV2. The packaged plugin exposes the same ports through LADSPA.
    static const QRegularExpression plugin(QStringLiteral(
        R"regex("type"\s*:\s*"lv2"\s*,\s*"name"\s*:\s*"([^"]+)"\s*,\s*"plugin"\s*:\s*"urn:local:(matrixeq|routevoice)")regex"));
    // Installed AppImages retain matrix.conf across upgrades. Let each playback
    // filter follow its driver, but keep the voice denoiser at its native 48 kHz.
    static const QRegularExpression playbackRate(QStringLiteral(
        R"regex("audio\.rate"\s*:\s*48000\s*,\s*(?="filter\.graph"[^}]*"(?:urn:local:matrixeq|audio_matrix_eq)"))regex"));
    source.remove(playbackRate);
    // WirePlumber 0.4 can fall back to a sink monitor for a missing target,
    // even with node.dont-fallback. Prevent links before the watcher starts.
    const auto mic = microphoneTarget(source);
    if (mic.captured(1) == DisconnectedMic)
        source.insert(mic.capturedStart(), QStringLiteral(R"("node.autoconnect": false, )"));
    auto matches = plugin.globalMatch(source);
    QList<QRegularExpressionMatch> replacements;
    while (matches.hasNext())
        replacements.append(matches.next());
    for (auto match = replacements.crbegin(); match != replacements.crend(); ++match) {
        const auto label = match->captured(2) == QStringLiteral("matrixeq")
                           ? QStringLiteral("audio_matrix_eq") : QStringLiteral("audio_matrix_voice");
        source.replace(match->capturedStart(), match->capturedLength(), QStringLiteral(
            "\"type\": \"ladspa\", \"name\": \"%1\", \"plugin\": \"voice\", \"label\": \"%2\"")
            .arg(match->captured(1), label));
        // Older installed matrix.conf files persist across AppImage upgrades.
        // Map the Voice Mic fader in the runtime copy only.
        if (match->captured(2) == QStringLiteral("routevoice")) {
            const auto graph = source.lastIndexOf(QStringLiteral("\"filter.graph\""), match->capturedStart());
            const auto end = source.indexOf(QStringLiteral("\"capture.props\""), match->capturedEnd());
            if (graph >= 0 && end > graph &&
                !source.mid(graph, end - graph).contains(QStringLiteral("\"playback.volumes\""))) {
                const auto start = source.indexOf(u'{', graph);
                source.insert(start + 1, QStringLiteral(
                    "\"playback.volumes\": [{ \"control\": \"%1:volume\" }],").arg(match->captured(1)));
            }
        }
    }
    return source;
}

void restoreStreamBus() {
    // Re-check after the watchdog snapshot in case the graph just started.
    if (MatrixLayout::load().a2 && !nodeNames().contains("bus_stream"))
        createBus(streamBus());
}

int prepareGraphCommand(const QStringList &args) {
    if (args.size() != 3)
        throw Error(QStringLiteral("Usage: prepare-graph BUSES CONFIG RUNTIME-CONFIG"));
    ensureBuses(args[0]);
    writeText(args[2], filterConfig(readText(args[1])));
    return 0;
}
}
