#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

namespace Matrix::Fluxer {
// Keep the stock and participant-enabled clients independent. A title, PID
// or PipeWire serial can change even within a single call.
inline QString playbackKey(const QString &node, const QString &app, const QString &binary) {
    if ((node != "Fluxer (Audio Matrix)" && node != "Fluxer") || app != node || binary != "fluxer")
        return {};
    return "fluxer-playback:" + node;
}

inline bool isSinkName(const QString &name) {
    static const QRegularExpression pattern(QStringLiteral(R"(\Afluxer-direct-capture-[0-9]+-[0-9]+\z)"));
    return pattern.match(name).hasMatch();
}

inline bool isSink(const QJsonObject &props) {
    return props["media.class"] == "Audio/Sink/Internal" && isSinkName(props["node.name"].toString());
}

inline bool isReader(const QJsonObject &props) {
    if (props["media.class"] != "Stream/Input/Audio") return false;
    const auto capture = props["stream.capture.sink"];
    if (!capture.toBool() && capture != "true") return false;
    const auto target = props["target.object"].toString();
    return isSinkName(target) && props["node.name"] == target + "-stream";
}

// Nodes keys predate the policy and store the kind and name, but not the
// capture properties. An old share can still be listed long after it ends.
inline bool isCaptureKey(const QJsonArray &fields) {
    if (fields.size() < 3 || fields[0] != "audio") return false;
    const auto name = fields[2].toString();
    return (fields[1] == "sink" && isSinkName(name)) ||
           (fields[1] == "consumer" && name.endsWith("-stream") && isSinkName(name.chopped(7)));
}
} // namespace Matrix::Fluxer
