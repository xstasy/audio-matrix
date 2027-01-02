#pragma once
#include <QByteArray>
#include <QHash>
#include <QSet>

namespace Matrix {
// Both the live switch and the Nodes snapshot must agree on the signal
// reaching Easy Effects Source. Never infer readiness from the sound level.
struct MicPath {
    static constexpr quint32 missing = ~quint32(0);
    struct Node {
        QByteArray name;
        quint32 client;
    };
    struct Edge {
        quint32 from, to, out, in;
        bool active = false;
    };
    struct Port {
        quint32 node;
        QByteArray name;
    };
    QHash<quint32, Port> ports;
    QHash<quint32, Node> nodes;
    QHash<quint32, Edge> edges;

    quint32 find(const QByteArray &name) const {
        quint32 result = missing;
        for (auto it = nodes.cbegin(); it != nodes.cend(); ++it) {
            if (it->name != name) continue;
            if (result != missing) return missing;
            result = it.key();
        }
        return result;
    }

    quint32 port(quint32 node, const QByteArray &name) const {
        for (auto it = ports.cbegin(); it != ports.cend(); ++it)
            if (it->node == node && it->name == name) return it.key();
        return missing;
    }

    // A second cable into a selector input would mix an unrelated source.
    enum class Connection { Absent, Blocked, Active };
    Connection connection(quint32 out, quint32 in) const {
        if (out == missing || in == missing) return Connection::Blocked;
        bool linked = false;
        for (const auto &l : edges) {
            if (l.in != in) continue;
            if (l.out != out || linked || !l.active) return Connection::Blocked;
            linked = true;
        }
        return linked ? Connection::Active : Connection::Absent;
    }

    // Follow both channels backwards. A desktop mix, a second microphone or
    // Voice Mic feeding the rack must never qualify as our processed mic.
    enum class Path { Idle, Wrong, Starting, Ready };
    Path path(quint32 mic, quint32 ee) const {
        if (ee == missing || mic == missing) return Path::Wrong;
        const auto owner = nodes.value(ee).client;
        QSet<quint32> seen;
        bool ready = true;
        for (auto node = ee; node != mic;) {
            if (seen.contains(node)) return Path::Wrong;
            seen.insert(node);
            quint32 upstream = missing;
            QSet<quint32> inputs, outputs;
            for (const auto &l : edges) {
                if (l.to != node) continue;
                if (upstream != missing && upstream != l.from) return Path::Wrong;
                upstream = l.from;
                if (inputs.contains(l.in)) return Path::Wrong;
                inputs.insert(l.in);
                outputs.insert(l.out);
                ready &= l.active;
            }
            if (upstream == missing) return Path::Idle;
            if (upstream != mic) {
                const auto previous = nodes.value(upstream);
                if (!owner || previous.client != owner || !previous.name.startsWith("ee_sie_")) return Path::Wrong;
            }
            ready &= inputs.size() == 2 && outputs.size() == (upstream == mic ? 1 : 2);
            node = upstream;
        }
        return ready ? Path::Ready : Path::Starting;
    }
};
} // namespace Matrix
