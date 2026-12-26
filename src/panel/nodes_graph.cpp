#include "nodes_graph.h"
#include "mixer_theme.h"

#include <QJsonArray>
#include <algorithm>

namespace Nodes {
namespace {
constexpr int busOrder[] = {1, 0, 2, 3};
const QStringList busNames{"Game", "Chat", "Media", "Aux"};
constexpr Glyph symbols[] = {Glyph::Game, Glyph::Chat, Glyph::Media, Glyph::Aux};
constexpr int left[] = {18, 293, 500, 871, 1138};
constexpr int widths[] = {232, 164, 246, 224, 206};
constexpr int graphWidth = 1362;
constexpr int rowHeight = 32;
constexpr int sendHeight = 27;

Node parse(const QJsonObject &o) {
    Node n;
    n.id = o["id"].toString();
    n.key = o["key"].toString(n.id);
    n.raw = o["node"].toString();
    n.name = o["name"].toString(n.raw).simplified();
    n.icon = o["icon"].toString();
    n.input = o["input"].toBool();
    n.output = o["output"].toBool();
    n.video = o["media"].toString() == "video";
    const auto kind = o["kind"].toString();
    if (n.video)
        n.glyph = n.output ? Glyph::Camera : Glyph::Video;
    else if (kind == "source")
        n.glyph = Glyph::Mic;
    else if (kind == "sink")
        n.glyph = Glyph::Speaker;
    else if (kind == "consumer")
        n.glyph = Glyph::Capture;
    else if (kind == "filter")
        n.glyph = Glyph::Filter;
    if (n.raw == "voice_out") {
        n.name = "Voice Mic";
        n.meter = 0;
        n.glyph = Glyph::Mic;
    } else if (n.raw == "voice_in") {
        n.name = "Mic processing";
        n.glyph = Glyph::Filter;
    } else if (n.raw == "kwin_wayland") {
        n.name = "KWin";
        n.glyph = Glyph::Video;
    } else if (n.raw == "discord_capture") {
        n.name = "Discord capture";
        n.icon = "discord";
    } else if (n.raw.startsWith("alsa_input.") && n.raw.contains("Audeze_Maxwell")) {
        n.name = "Maxwell mic";
    }
    return n;
}
} // namespace

QColor Node::color() const {
    if (mixerTheme().highContrast) {
        static const QColor oledPalette[] = {"#7799be", "#a287b7", "#a8a8a8", "#b99761"};
        return bus >= 0 ? oledPalette[bus] : QColor(video ? "#779cb7" : "#9a9a9a");
    }
    static const QColor palette[] = {"#61aaff", "#bb90ff", "#50dcd5", "#ffbd42"};
    return bus >= 0 ? palette[bus] : QColor(video ? "#78c7f6" : "#62ddcc");
}
QString Node::caption() const {
    return (slot >= 0 ? QString("A%1  ").arg(slot) : QString()) + name;
}
QRectF Card::row(int index) const {
    const auto h = rect.height() / rows.size();
    return {rect.x(), rect.y() + index * h, rect.width(), h};
}
QString Layout::sendId(int bus, int slot) const {
    return QString("@send-%1-%2").arg(bus).arg(slot);
}
QString Layout::describe(const Cable &link) const {
    const auto &from = nodes[link.source];
    const auto &to = nodes[link.target];
    QString name = from.send() ? busNames[from.bus] : from.caption();
    return name + "  →  " + to.caption();
}
Cable Layout::connection(const QString &from, const QString &to) const {
    const auto a = nodes.value(from), b = nodes.value(to);
    if (a.bus >= 0 && b.isSlot())
        return {sendId(a.bus, b.slot), to, Link::Send, a.bus, b.slot};
    return {from, to};
}
bool Layout::allowed(const QString &from, const QString &to) const {
    const auto a = nodes.value(from), b = nodes.value(to);
    if (a.id.isEmpty() || b.id.isEmpty() || from == to || a.video != b.video)
        return false;
    if (a.bus >= 0 && b.isSlot())
        return true;
    if (a.send() || !a.output || !b.input || !a.online || !b.online)
        return false;
    // A monitor routed back into its own mix is an instantaneous feedback loop.
    if (a.isSlot() && b.isBus())
        return false;
    if (b.raw == "voice_in")
        return a.raw.startsWith("alsa_input.") || a.raw.startsWith("bluez_input.");
    return true;
}

Layout arrange(const QJsonObject &graph, const MixerState &mixer) {
    Layout g;
    for (int i = 0; i < 5; ++i)
        g.headers.append({double(left[i]), 12, double(widths[i]), 34});
    QMap<QString, QString> byName;
    for (auto item : graph["nodes"].toArray()) {
        auto n = parse(item.toObject());
        if (n.id.isEmpty())
            continue;
        g.nodes.insert(n.id, n);
        byName.insert(n.raw, n.id);
    }
    QMultiMap<QString, QString> destinations, sources;
    for (auto item : graph["links"].toArray()) {
        auto o = item.toObject();
        auto a = o["source"].toString(), b = o["target"].toString();
        if (!g.nodes.contains(a) || !g.nodes.contains(b) || destinations.contains(a, b))
            continue;
        g.cables.append({a, b});
        destinations.insert(a, b);
        sources.insert(b, a);
    }
    // Stable placeholders keep the mixer's twelve switches usable when a device goes away.
    auto endpoint = [&](const QString &raw, const QString &key, const QString &name, Glyph glyph,
                        int meter) -> Node & {
        auto id = byName.value(raw, key);
        Node &n = g.nodes[id];
        n.online = !n.id.isEmpty();
        n.id = id;
        n.key = key;
        n.raw = raw;
        n.name = name;
        n.glyph = glyph;
        n.meter = meter;
        return n;
    };
    QStringList buses;
    for (int b = 0; b < 4; ++b) {
        const auto raw = "bus_" + busNames[b].toLower();
        auto &n = endpoint(raw, "@" + raw, busNames[b], symbols[b], b + 1);
        n.bus = b;
        buses << n.id;
    }
    for (int s = 0; s < 3; ++s) {
        const auto glyph = s == 2 ? Glyph::Stream : mixer.speakers[s] ? Glyph::Speaker : Glyph::Headset;
        auto &n = endpoint(mixer.devices[s], QString("@slot%1").arg(s), mixer.labels[s], glyph, s + 5);
        n.slot = s;
        if (!n.online)
            n.input = true;
        g.slotsById << n.id;
    }

    QStringList appRows[4], captures[3], unassigned, monitors, mics, micApps, videoSources, videoInputs,
        other;
    auto vin = byName.value("voice_in"), vout = byName.value("voice_out");
    for (auto &n : g.nodes) {
        if (n.bus >= 0 || n.slot >= 0 || n.id == vin || n.id == vout)
            continue;
        if (n.video) {
            (n.output ? videoSources : videoInputs) << n.id;
        } else if (n.glyph == Glyph::Mic) {
            mics << n.id;
        } else if (n.glyph == Glyph::Speaker) {
            monitors << n.id;
        } else if (n.output && n.glyph != Glyph::Capture) {
            int group = -1;
            for (int b : busOrder)
                if (destinations.contains(n.id, buses[b])) {
                    group = b;
                    break;
                }
            (group < 0 ? unassigned : appRows[group]) << n.id;
        } else {
            int slot = -1;
            for (int s = 0; s < 3; ++s)
                if (sources.contains(n.id, g.slotsById[s])) {
                    slot = s;
                    break;
                }
            if (slot >= 0)
                captures[slot] << n.id;
            else if (sources.contains(n.id, vout) || (sources.values(n.id).isEmpty() && !vout.isEmpty()))
                micApps << n.id;
            else
                other << n.id;
        }
    }
    // A raw microphone feed also belongs on the microphone lane.
    for (const auto &id : QStringList(other))
        for (const auto &mic : mics)
            if (sources.contains(id, mic)) {
                other.removeOne(id);
                micApps << id;
                break;
            }

    auto stack = [&](const QString &key, QStringList rows, double x, double w, double y, double h) {
        if (rows.isEmpty())
            return;
        std::stable_sort(rows.begin(), rows.end(), [&](const auto &a, const auto &b) {
            return g.nodes[a].caption().localeAwareCompare(g.nodes[b].caption()) < 0;
        });
        g.cards.append({key, {x, y - h / 2, w, h}, rows});
    };
    auto column = [&](int i, const QString &key, const QStringList &ids, double y, int h = 0) {
        stack(key, ids, left[i], widths[i], y, h ? h : ids.size() * rowHeight);
    };
    auto countHeight = [](const QStringList &list) -> int { return int(list.size()) * rowHeight; };
    int y = 62;
    for (int b : busOrder) {
        const int height = std::max(3 * sendHeight, countHeight(appRows[b]));
        double cy = y + height / 2.;
        const auto key = g.nodes[buses[b]].key;
        column(0, key + "-apps", appRows[b], cy, appRows[b].size() == 1 ? 43 : 0);
        column(1, key, {buses[b]}, cy, 46);
        QStringList sends;
        for (int s = 0; s < 3; ++s) {
            Node n;
            n.key = n.id = g.sendId(b, s);
            n.bus = b;
            n.slot = s;
            n.name = mixer.labels[s];
            n.glyph = Glyph::Send;
            n.output = true;
            g.nodes.insert(n.id, n);
            sends << n.id;
            if (mixer.enabled[b][s])
                g.cables.append({n.id, g.slotsById[s], Link::Send, b, s});
        }
        column(2, key + "-sends", sends, cy, 3 * sendHeight);
        g.cables.append({buses[b], sends[1], Link::Internal});
        y += height + 14;
    }
    // Share the four bus rows' height with the destination column. Extra
    // devices only grow the graph when they no longer fit below A2.
    const auto tail = std::max(countHeight(monitors), countHeight(other));
    int outSpace = tail;
    for (auto &list : captures)
        outSpace += std::max(64, countHeight(list)) + 12;
    const double pad = std::max(0, y - 62 - outSpace) / 3.;
    double oy = 62;
    for (int s = 0; s < 3; ++s) {
        const auto key = g.nodes[g.slotsById[s]].key;
        const auto h = std::max(64, countHeight(captures[s]));
        const double cy = oy + (pad + h) / 2.;
        column(3, key, {g.slotsById[s]}, cy, 58);
        column(4, key + "-capture", captures[s], cy, captures[s].size() == 1 ? 43 : 0);
        oy += pad + h + 12;
    }
    if (!unassigned.isEmpty()) {
        column(0, "playback", unassigned, y + countHeight(unassigned) / 2.);
        y += countHeight(unassigned) + 12;
    }
    column(3, "devices", monitors, oy + countHeight(monitors) / 2.);
    column(4, "captures", other, oy + countHeight(other) / 2.);
    y = std::max(y, qRound(oy) + tail + (tail ? 12 : 0));
    if (!mics.isEmpty() || !vin.isEmpty() || !vout.isEmpty() || !micApps.isEmpty()) {
        g.lanes.append({double(y), Glyph::Mic});
        int h = std::max({40, countHeight(mics), countHeight(micApps)});
        auto cy = y + 12 + h / 2.;
        stack("microphones", mics, 58, 280, cy, countHeight(mics));
        if (!vin.isEmpty())
            stack("processing", {vin}, 440, 212, cy, 40);
        if (!vout.isEmpty())
            stack("voice", {vout}, 750, 222, cy, 40);
        if (!vin.isEmpty() && !vout.isEmpty())
            g.cables.append({vin, vout, Link::Internal});
        stack("recorders", micApps, 1070, 274, cy, countHeight(micApps));
        y += h + 24;
    }
    if (!videoSources.isEmpty() || !videoInputs.isEmpty()) {
        g.lanes.append({double(y), Glyph::Video});
        const int h = std::max(countHeight(videoSources), countHeight(videoInputs));
        stack("video-out", videoSources, 58, 280, y + 12 + h / 2., countHeight(videoSources));
        stack("video-in", videoInputs, 1070, 274, y + 12 + h / 2., countHeight(videoInputs));
        y += h + 24;
    }
    g.size = {graphWidth, double(y + 4)};
    return g;
}
} // namespace Nodes
