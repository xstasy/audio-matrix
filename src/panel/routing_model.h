#pragma once

#include "audio_session.h"
#include "../fluxer.h"

namespace AppRouting {
using Application = AudioSession::Application;

inline bool namedStream(const QString &title) {
    const auto value = title.trimmed().toLower();
    return !value.isEmpty() && value != "playback" && value != "audio stream";
}

inline QString describe(const QJsonObject &rule) {
    QStringList parts;
    for (const auto &key : {"app", "binary", "title"})
        if (!rule[key].toString().isEmpty())
            parts << rule[key].toString();
    return parts.join("  /  ");
}

// Match the initial WirePlumber fallback for streams already playing when the
// panel starts. A playback rule or an explicit application output wins.
inline QString playbackBus(const QJsonObject &rule, const Application &stream) {
    if (rule.isEmpty() && !stream.explicitTarget &&
        (stream.binary.compare("fluxer", Qt::CaseInsensitive) == 0 ||
         (stream.binary.isEmpty() && stream.name.compare("Fluxer", Qt::CaseInsensitive) == 0)))
        return QStringLiteral("chat");
    return rule["bus"].toString();
}

// Same precedence as the initial WirePlumber policy. Keeping the first
// equal score makes list order an explicit, deterministic tiebreaker.
inline int winner(const QJsonArray &rules, const Application &stream) {
    int best = -1;
    QPair<int, int> score{0, 0};
    for (int i = 0; i < rules.size(); ++i) {
        const auto r = rules[i].toObject();
        const auto app = r["app"].toString(), binary = r["binary"].toString(), title = r["title"].toString();
        if ((!app.isEmpty() && app.compare(stream.name, Qt::CaseInsensitive)) ||
            (!binary.isEmpty() && binary.compare(stream.binary, Qt::CaseInsensitive)) ||
            (!title.isEmpty() &&
             (!namedStream(stream.title) || !stream.title.contains(title, Qt::CaseInsensitive))))
            continue;
        const QPair<int, int> weight{!app.isEmpty() + !binary.isEmpty() + !title.isEmpty(),
                                     int(title.toUcs4().size())};
        if (weight > score) {
            score = weight;
            best = i;
        }
    }
    return best;
}

inline bool savedOverride(const QJsonArray &cables, const Application &stream) {
    const auto playback = Matrix::Fluxer::playbackKey(stream.node, stream.name, stream.binary);
    for (const auto &entry : cables) {
        const auto rule = entry.toObject();
        if (!playback.isEmpty() && rule["source"] == playback && rule["connected"].toBool())
            return true;
        const auto key = QJsonDocument::fromJson(rule["source"].toString().toUtf8()).array();
        if (key.size() < 4 || key[1] != "app" || key[2].toString() != stream.node)
            continue;
        // An old Fluxer share cable does not select the app's playback bus.
        if (Matrix::Fluxer::isCaptureKey(QJsonDocument::fromJson(rule["target"].toString().toUtf8()).array()))
            continue;
        const auto token = rule["sourceId"].toString();
        if (token.isEmpty() || token.endsWith(":" + stream.serial))
            return true;
    }
    return false;
}
inline bool needsConsent(const MatrixLayout::Layout &config, const QSet<QString> &shared, const QString &from,
                         const QString &to) {
    return config.a2 && from != to && shared.contains(to) && !shared.contains(from);
}
} // namespace AppRouting
