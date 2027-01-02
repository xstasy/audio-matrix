#pragma once

#include "../layout.h"
#include <QColor>
#include <QJsonObject>
#include <QMap>
#include <QRectF>
#include <array>

namespace Nodes {
// All card sizes span an even number of steps, so both edges and the centre
// land on the same grid. Large background dots mark every second step.
inline constexpr int gridUnit = 7;
inline constexpr int gridPitch = 2 * gridUnit;
inline constexpr int titleWidth = 14 * gridPitch;
inline constexpr int rackHeader = 3 * gridPitch;
inline constexpr int rackRow = 2 * gridPitch;
enum class Rack { None, Input, Output };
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
    Cpu,
    Filter,
    Effect,
    Video,
    Camera,
    Consumers,
    Search,
    Fit,
    Chain,
    Pin,
    Mouse
};
struct MixerState {
    std::array<QString, 3> devices, labels;
    std::array<QString, 3> outputIcons{"Headphones", "Speakers", "Stream"};
    std::array<std::array<bool, 3>, MatrixLayout::MaxBuses> enabled{};
    MatrixLayout::Layout config;
};
struct Node {
    QString id, key, name, raw, icon;
    QString hideKey; // Empty for connected nodes and individual send controls.
    Glyph glyph = Glyph::App;
    Rack rack = Rack::None;
    bool input = false, output = false, video = false, online = true;
    int bus = -1, slot = -1, meter = -1;
    QColor busColor;
    int dspSlot = -1;
    bool readOnly = false;
    int memberCount = 1;
    QString participantId, participantStream;
    bool participantManaged = false;
    QString applicationKey; // Independent of the destination bus and display name.
    QString nameKey; // Local display name, independent of cable endpoints.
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
    bool combined = false;
    Rack rack = Rack::None;
    QList<int> rowOffsets; // Boundaries of mixed-height application rows, relative to the card.
    int column = -1; // Playback column, independent of the card's saved position.
    QRectF row(int index) const;
    QRectF heading() const;
    static QPointF stage(QRectF row) { return {row.left() + 3 * gridUnit, row.center().y()}; }
    static QRectF switchRect(QRectF row);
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
    QStringList slotsById, buses;
    QRectF summary;
    void reserveSummary();
    bool hasColumns() const;
    void alignHeaders();
    QString describe(const Cable &) const;
    QString sendId(int bus, int slot) const;
    // Map an output drag to either a saved mixer switch or an actual port bundle.
    Cable connection(const QString &from, const QString &to) const;
    bool allowed(const QString &from, const QString &to) const;
};
Layout arrange(const QJsonObject &graph, const MixerState &mixer, const QStringList &hidden = {});
} // namespace Nodes
