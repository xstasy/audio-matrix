#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <optional>

namespace Arctis {

enum class Protocol { One, Seven, Nine, Pro, Steps, Percent, Nova3, Gen2, NovaPro, Elite, Buds };

struct Model {
    const char *name;
    int commandInterface, eventInterface; // -1 if poll-only
    bool battery, mute, buds;
    Protocol protocol;
};

struct Status {
    std::optional<bool> connected, charging, muted;
    std::optional<int> level, dock, left, right;
    std::optional<bool> leftConnected, rightConnected;
};

const Model *model(int vid, int pid);
QList<QByteArray> queries(const Model &, bool battery = true, bool mute = true);

// Use one Status per physical unit. Reset it on transport loss. Replies and
// events update only their own fields and clear stale readings on disconnect.
bool reply(const Model &, const QByteArray &query, const QByteArray &packet, Status &);
bool event(const Model &, const QByteArray &packet, Status &);

// The caller must match the daemon's primary PID before passing its snapshot.
bool lamStatus(const Model &, const QJsonObject &status, Status &);

} // namespace Arctis
