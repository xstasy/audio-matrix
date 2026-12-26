#pragma once

#include <QColor>
#include <QJsonObject>
#include <QMap>
#include <QRectF>
#include <array>

namespace Nodes {
enum class Glyph {
    App,
    Bus,
    Send,
    Speaker,
    Capture,
    Game,
    Chat,
    Media,
    Aux,
    Headset,
    Stream,
    Mic,
    Filter,
    Video,
    Camera
};
struct MixerState {
    std::array<QString, 3> devices, labels;
    std::array<bool, 2> speakers{};
    std::array<std::array<bool, 3>, 4> enabled{};
};
struct Node {
    QString id, key, name, raw, icon;
    Glyph glyph = Glyph::App;
    bool input = false, output = false, video = false, online = true;
    int bus = -1, slot = -1, meter = -1;
    bool send() const { return bus >= 0 && slot >= 0; }
    bool isBus() const { return bus >= 0 && slot < 0; }
    bool isSlot() const { return bus < 0 && slot >= 0; }
    QColor color() const;
    QString caption() const;
};
struct Card {
    QString key;
    QRectF rect;
    QStringList rows;
    QRectF row(int index) const;
};
enum class Link { External, Send, Internal };
struct Cable {
    QString source, target;
    Link type = Link::External;
    int bus = -1, slot = -1;
    bool operator==(const Cable &other) const {
        return source == other.source && target == other.target && type == other.type;
    }
};
struct Layout {
    QList<Card> cards;
    QMap<QString, Node> nodes;
    QList<Cable> cables;
    QList<QRectF> headers;
    QList<QPair<double, Glyph>> lanes;
    QSizeF size;
    QStringList slotsById;
    QString describe(const Cable &) const;
    QString sendId(int bus, int slot) const;
    // Map an output drag to either a saved mixer switch or an actual port bundle.
    Cable connection(const QString &from, const QString &to) const;
    bool allowed(const QString &from, const QString &to) const;
};
Layout arrange(const QJsonObject &graph, const MixerState &mixer);
} // namespace Nodes
