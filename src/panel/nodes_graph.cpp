#include "nodes_graph.h"
#include "mixer_theme.h"
#include "nodes_visibility.h"

#include <QJsonArray>
#include <QSet>
#include <QUrl>
#include <algorithm>

namespace Nodes {
namespace {
constexpr Glyph symbols[] = {Glyph::Game, Glyph::Chat, Glyph::Media, Glyph::Aux};
constexpr int left[] = {2 * gridPitch, 23 * gridPitch, 61 * gridPitch, 82 * gridPitch};
constexpr int widths[] = {15 * gridPitch, 31 * gridPitch, 18 * gridPitch, 18 * gridPitch};
constexpr int graphWidth = 102 * gridPitch;
constexpr int rowHeight = 3 * gridPitch;
constexpr int sendHeight = 2 * gridPitch;
constexpr int firstRow = 4 * gridPitch;

bool hardwareInput(const QString &raw) {
    return raw.startsWith("alsa_input.") || raw.startsWith("bluez_input.");
}

Node parse(const QJsonObject &o) {
    Node n;
    n.id = o["id"].toString();
    n.key = o["key"].toString(n.id);
    n.raw = o["node"].toString();
    n.name = o["name"].toString(n.raw).simplified();
    n.icon = o["icon"].toString();
    n.input = o["input"].toBool();
    n.readOnly = o["readOnly"].toBool();
    n.output = o["output"].toBool();
    n.video = o["media"].toString() == "video";
    n.participantId = o["participantId"].toString();
    if (!n.participantId.isEmpty()) {
        n.participantStream = o["participantStream"].toString().simplified();
        n.participantManaged = o["participantManaged"].toBool();
        if (n.name.isEmpty()) n.name = n.participantId;
        n.icon = "fluxer";
        return n;
    }
    const auto kind = o["kind"].toString();
    if (kind == "app" && !n.video && o["memberCount"].toInt() > 1) {
        n.memberCount = o["memberCount"].toInt();
        n.name = "Fluxer audio";
        n.icon = "fluxer";
    }
    if (n.video)
        n.glyph = n.output ? Glyph::Camera : Glyph::Video;
    else if (kind == "source") {
        // A virtual source can receive a processed signal and feed recording apps.
        // Keep EasyEffects in the same column even when its ports aren't present.
        const bool effect = n.raw == "easyeffects_source" || (n.input && !hardwareInput(n.raw));
        n.glyph = effect ? Glyph::Effect : Glyph::Mic;
        if (n.raw == "easyeffects_source")
            n.icon = "com.github.wwmm.easyeffects";
    } else if (kind == "sink")
        n.glyph = Glyph::Speaker;
    else if (kind == "consumer")
        n.glyph = Glyph::Capture;
    else if (kind == "filter")
        n.glyph = Glyph::Filter;
    if (n.glyph == Glyph::Filter && (n.raw.startsWith("ee_sie_") || n.raw.startsWith("ee_soe_"))) {
        n.rack = n.raw.startsWith("ee_sie_") ? Rack::Input : Rack::Output;
        if (n.name == n.raw || n.name == "Easy Effects Filter")
            n.name = n.raw.mid(7);
        n.name.replace('_', ' ');
        if (!n.name.isEmpty())
            n.name[0] = n.name[0].toUpper();
    } else if (n.raw == "ee_test_signals") {
        n.name = "Test signal";
    } else if (n.raw == "voice_out") {
        n.name = "Voice Mic";
        n.meter = 0;
        n.glyph = Glyph::Mic;
    } else if (n.raw == "voice_in") {
        n.name = "Mic";
        n.glyph = Glyph::Cpu;
    } else if (n.raw == "kwin_wayland") {
        n.name = "KWin";
        n.glyph = Glyph::Video;
    } else if (n.raw == "discord_capture") {
        n.name = "Discord capture";
        n.icon = "discord";
    }
    return n;
}
} // namespace

QColor Node::color() const {
    static const QColor palette[] = {"#5792ff", "#c593f6", "#46d4a5", "#ffc04a"};
    if (busColor.isValid()) return busColor;
    return bus >= 0 ? palette[(dspSlot < 0 ? bus : dspSlot) % 4] : video ? QColor("#78c7f6") : mixerTheme().icon;
}
QString Node::caption() const {
    if (rack != Rack::None)
        return (rack == Rack::Input ? "Mic · " : "Playback · ") + name;
    return (slot >= 0 ? QString("A%1  ").arg(slot) : QString()) + name;
}
QRectF Card::heading() const {
    return rack == Rack::None ? QRectF{} : QRectF{rect.x(), rect.y(), rect.width(), rackHeader};
}
QRectF Card::row(int index) const {
    if (rack != Rack::None)
        return {rect.left(), rect.top() + rackHeader + index * rackRow, rect.width(), rackRow};
    if (combined) {
        const double split = rect.left() + 16 * gridPitch;
        if (!index)
            return {rect.left(), rect.top(), split - rect.left(), rect.height()};
        return {split, rect.center().y() - (rows.size()-1) * sendHeight / 2. + (index - 1) * sendHeight, rect.right() - split, sendHeight};
    }
    if (!rowOffsets.isEmpty())
        return {rect.x(), rect.y() + rowOffsets[index], rect.width(),
                double(rowOffsets[index + 1] - rowOffsets[index])};
    const auto h = rect.height() / rows.size();
    return {rect.x(), rect.y() + index * h, rect.width(), h};
}
QRectF Card::switchRect(QRectF row) {
    return {row.right() - 49, row.center().y() - 8, 29, 16};
}

// Only the wide layout has an inspector in the graph. Preserve alignment with
// the output wherever possible and make room below it for real consumers.
void Layout::reserveSummary() {
    summary = {left[3], firstRow, widths[3], 15 * gridPitch};
    double next = summary.bottom() + gridPitch;
    for (auto &card : cards) {
        if (card.column != 3)
            continue;
        card.rect.moveTop(std::max(card.rect.top(), next));
        next = card.rect.bottom() + gridPitch;
    }
    const double bottom = lanes.isEmpty() ? size.height() - 4 : lanes.first().first;
    if (next <= bottom)
        return;
    for (auto &card : cards)
        if (card.column != 3 && card.rect.top() >= bottom)
            card.rect.translate(0, next - bottom);
    for (auto &lane : lanes)
        lane.first += next - bottom;
    size.rheight() += next - bottom;
}
bool Layout::hasColumns() const {
    return std::any_of(cards.cbegin(), cards.cend(), [](const Card &c) { return c.column >= 0; });
}

void Layout::alignHeaders() {
    if (!hasColumns())
        return;
    for (int i = 0; i < headers.size(); ++i) {
        // Prefer mixer slots over extra devices, and buses over the effects rack.
        // An offset card shouldn't pull the title away from an aligned group.
        struct Group {
            int count = 0;
            qreal top = 0;
        };
        QMap<qreal, Group> groups;
        bool primary = false;
        for (const auto &card : std::as_const(cards)) {
            if (card.column != i)
                continue;
            const bool main = card.combined || slotsById.contains(card.rows.first());
            if (primary && !main)
                continue;
            if (main && !primary) {
                groups.clear();
                primary = true;
            }
            auto &group = groups[card.rect.left()];
            if (group.count == 0 || card.rect.top() < group.top)
                group.top = card.rect.top();
            ++group.count;
        }
        auto &header = headers[i];
        if (!groups.isEmpty()) {
            const auto best = std::max_element(groups.cbegin(), groups.cend(),
                [](const Group &a, const Group &b) {
                    return a.count == b.count ? a.top > b.top : a.count < b.count;
                });
            header.moveLeft(best.key());
        } else if (i == 3) {
            // Without captures, the wide inspector still belongs beside Outputs.
            header.moveLeft(headers.at(2).left() + (left[3] - left[2]));
        }
        if (i == 3 && !summary.isEmpty())
            summary.moveLeft(header.left());
        // A saved card may now occupy the title row. Stack titles above
        // their cards and each other without displacing any saved positions.
        header.moveTop(6);
        const auto clear = [&](const QRectF &other) {
            if (header.left() < other.right() && header.left() + titleWidth > other.left())
                header.moveTop(std::min(header.top(), other.top() - gridUnit - header.height()));
        };
        for (const auto &card : std::as_const(cards))
            clear(card.rect);
        for (int j = 0; j < i; ++j) {
            auto earlier = headers.at(j);
            earlier.setWidth(titleWidth);
            clear(earlier);
        }
    }
}
QString Layout::sendId(int bus, int slot) const {
    return QString("@send-%1-%2").arg(bus).arg(slot);
}
QString Layout::describe(const Cable &link) const {
    const auto &from = nodes[link.source];
    const auto &to = nodes[link.target];
    QString name = from.send() ? nodes.value(buses.value(from.bus)).name : from.caption();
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
    if (a.id.isEmpty() || b.id.isEmpty() || from == to || a.video != b.video || a.readOnly || b.readOnly)
        return false;
    if (a.bus >= 0 && b.isSlot())
        return true;
    if (a.send() || !a.output || !b.input || !a.online || !b.online)
        return false;
    // A monitor routed back into its own mix is an instantaneous feedback loop.
    if (a.isSlot() && b.isBus())
        return false;
    if (b.raw == "voice_in")
        return hardwareInput(a.raw);
    return true;
}

Layout arrange(const QJsonObject &graph, const MixerState &mixer, const QStringList &hidden) {
    Layout g;
    for (int i = 0; i < 4; ++i)
        g.headers.append({double(left[i]), 6, double(widths[i]), 34});
    QMap<QString, QString> byName;
    for (auto item : graph["nodes"].toArray()) {
        auto n = parse(item.toObject());
        if (n.id.isEmpty())
            continue;
        g.nodes.insert(n.id, n);
        byName.insert(n.raw, n.id);
    }
    QMultiMap<QString, QString> destinations, sources;
    QSet<QString> previewEndpoints;
    for (auto item : graph["links"].toArray()) {
        auto o = item.toObject();
        auto a = o["source"].toString(), b = o["target"].toString();
        if (!g.nodes.contains(a) || !g.nodes.contains(b) || destinations.contains(a, b))
            continue;
        // Plasma's window previews are desktop plumbing. Filter only the
        // displayed link, since KWin can also feed a real screen share.
        const auto &from = g.nodes[a];
        const auto &to = g.nodes[b];
        if (from.video && to.video && from.raw == "kwin_wayland" &&
            (to.raw == "plasmashell" || to.name == "plasmashell")) {
            previewEndpoints.insert(a);
            previewEndpoints.insert(b);
            continue;
        }
        g.cables.append({a, b, o["readOnly"].toBool() ? Link::Internal : Link::External});
        destinations.insert(a, b);
        sources.insert(b, a);
    }
    // Stable placeholders keep the enabled send switches usable when a device goes away.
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
    auto &buses = g.buses;
    QList<int> busOrder;
    for (int b = 0; b < mixer.config.buses.size(); ++b) {
        const auto &bus = mixer.config.buses[b];
        const auto raw = bus.endpoint();
        const int icon = MatrixLayout::icons().indexOf(bus.icon);
        auto &n = endpoint(raw, "@" + raw, bus.name, icon >= 0 && icon < 4 ? symbols[icon] : Glyph::Bus, b + 1);
        n.bus = b;
        n.dspSlot = bus.slot;
        n.icon = bus.icon;
        n.busColor = QColor(bus.color);
        buses << n.id;
        busOrder << (b < 2 ? 1-b : b);
    }
    for (int s = 0; s < 3; ++s) {
        if (!mixer.config.enabled(s)) {
            g.slotsById << QString{};
            continue;
        }
        const auto &icon = mixer.outputIcons[s];
        const auto glyph = icon == "Stream" ? Glyph::Stream
                                            : icon == "Headphones" ? Glyph::Headset : Glyph::Speaker;
        auto &n = endpoint(mixer.devices[s], QString("@slot%1").arg(s), mixer.labels[s], glyph,
                           s + 1 + int(buses.size()));
        n.icon = icon;
        n.slot = s;
        if (!n.online)
            n.input = true;
        g.slotsById << n.id;
    }

    // Resolve the complete signal path before deciding which rows can be hidden.
    // A send lives on its bus card, so an enabled switch protects both endpoints.
    QList<QStringList> busRows(buses.size());
    for (int b : busOrder) {
        busRows[b] << buses[b];
        for (int s = 0; s < 3; ++s) {
            if (!mixer.config.enabled(s)) continue;
            Node n;
            n.busColor = g.nodes.value(buses[b]).color();
            n.dspSlot = mixer.config.buses[b].slot;
            n.key = n.id = g.sendId(b, s);
            n.bus = b;
            n.slot = s;
            n.name = mixer.labels[s];
            n.glyph = Glyph::Send;
            n.output = true;
            g.nodes.insert(n.id, n);
            busRows[b] << n.id;
            if (mixer.enabled[b][s])
                g.cables.append({n.id, g.slotsById[s], Link::Send, b, s});
        }
    }
    auto vin = byName.value("voice_in"), vout = byName.value("voice_out");
    const bool inserted = !vout.isEmpty() && sources.contains(vout, byName.value("ee_sie_output_level"));
    if (!vin.isEmpty() && !vout.isEmpty() && !inserted)
        g.cables.append({vin, vout, Link::Internal});
    QSet<QString> connected;
    for (const auto &c : std::as_const(g.cables)) {
        connected.insert(c.source);
        connected.insert(c.target);
        if (c.type == Link::Send)
            connected.insert(buses[c.bus]);
    }
    QHash<QString, int> counts;
    for (const auto &n : std::as_const(g.nodes))
        ++counts[n.key];
    QSet<QString> hiddenIds = previewEndpoints - connected;
    for (auto &n : g.nodes) {
        if (n.send() || connected.contains(n.id) || hiddenIds.contains(n.id))
            continue;
        // Distinguish identical live streams and never transfer a hidden slot
        // to a different output. Unique devices survive PipeWire ID changes.
        n.hideKey = n.isSlot() ? n.key + "/" + n.raw : n.key;
        const auto instance = n.hideKey + "/" + n.id;
        if (counts[n.key] > 1 || hidden.contains(instance))
            n.hideKey = instance;
        if (hidden.contains(n.hideKey))
            hiddenIds.insert(n.id);
    }
    if (hiddenIds.contains(vin))
        vin.clear();
    if (hiddenIds.contains(vout))
        vout.clear();

    // Keep the full endpoint model for the switch labels, but lay out only
    // visible rows so empty stacks and lanes take up no space.
    QList<QStringList> appRows(buses.size());
    QHash<QString, int> instances;
    QStringList captures[3], unassigned, monitors, mics, effects, micApps, videoSources,
        videoInputs, other, inputFilters, outputFilters, generators;
    for (auto &n : g.nodes) {
        // Number otherwise identical streams globally in node-ID order, before
        // filtering or sorting. Moving a stream to another bus keeps its card.
        const auto identity = n.participantId.isEmpty() ? n.key : "fluxer-" + n.participantId;
        const int instance = ++instances[identity];
        // A caller can reconnect with a different stream name. Sends mirror
        // the output label, including when that output is currently offline.
        if (!n.participantId.isEmpty())
            n.nameKey = "Names/Caller/" + n.participantId;
        else if (n.slot >= 0)
            n.nameKey = QString("Names/Output/%1").arg(n.slot);
        else if (!n.key.isEmpty())
            n.nameKey = "Names/Node/" + QUrl::toPercentEncoding(n.key) + "/" + QString::number(instance);
        if (n.bus >= 0 || n.slot >= 0 || n.id == vin || n.id == vout || hiddenIds.contains(n.id))
            continue;
        if (n.rack != Rack::None) {
            (n.rack == Rack::Input ? inputFilters : outputFilters) << n.id;
        } else if (n.raw == "ee_test_signals") {
            generators << n.id;
        } else if (n.video) {
            (n.output ? videoSources : videoInputs) << n.id;
        } else if (n.glyph == Glyph::Mic) {
            mics << n.id;
        } else if (n.glyph == Glyph::Effect) {
            effects << n.id;
        } else if (n.glyph == Glyph::Speaker) {
            monitors << n.id;
        } else if (n.output && n.glyph != Glyph::Capture) {
            n.applicationKey = "app/" + QUrl::toPercentEncoding(identity);
            if (instance > 1)
                n.applicationKey += "/" + QString::number(instance);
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
    // A recorder may tap a filter directly instead of the final virtual source.
    const auto micSources = mics + effects + inputFilters;
    for (const auto &id : QStringList(other))
        for (const auto &mic : micSources)
            if (sources.contains(id, mic)) {
                other.removeOne(id);
                micApps << id;
                break;
            }

    auto sortRows = [&](QStringList &rows) {
        std::stable_sort(rows.begin(), rows.end(), [&](const auto &a, const auto &b) {
            return g.nodes[a].caption().localeAwareCompare(g.nodes[b].caption()) < 0;
        });
    };
    auto rackHeight = [](const QStringList &list) -> int {
        return list.isEmpty() ? 0 : rackHeader + int(list.size()) * rackRow;
    };
    // Follow the live links from each head. Disconnected stages stay visible,
    // and a branch or cycle can never cause a stage to be placed twice.
    auto rack = [&](Rack type, QStringList pending, int x, int top, int width) {
        if (pending.isEmpty())
            return;
        sortRows(pending);
        QStringList order;
        while (!pending.isEmpty()) {
            auto next = pending.cend();
            if (!order.isEmpty())
                next = std::find_if(pending.cbegin(), pending.cend(), [&](const auto &id) {
                    return destinations.contains(order.last(), id);
                });
            if (next == pending.cend())
                next = std::find_if(pending.cbegin(), pending.cend(), [&](const auto &id) {
                    return std::none_of(pending.cbegin(), pending.cend(), [&](const auto &from) {
                        return destinations.contains(from, id);
                    });
                });
            order << pending.takeAt(next == pending.cend() ? 0 : next - pending.cbegin());
        }
        const auto key = type == Rack::Input ? "easyeffects-input" : "easyeffects-output";
        g.cards.append({key, QRectF(x, top, width, rackHeight(order)), order, false, type});
    };
    auto stack = [&](const QString &key, QStringList rows, double x, double w, double y, double h) {
        if (rows.isEmpty())
            return;
        sortRows(rows);
        g.cards.append({key, {x, y - h / 2, w, h}, rows});
    };
    // Each individually outlined device gets its own draggable card. Preserve
    // positions across reconnects with the same stable identity used by routing.
    auto devices = [&](const QString &group, QStringList ids, double x, double w, double cy) {
        sortRows(ids);
        double y = cy - (ids.size() - 1) * (rowHeight + gridPitch) / 2.;
        for (const auto &id : ids) {
            const auto &identity = g.nodes[id].key;
            auto key = group + "/" + QUrl::toPercentEncoding(identity);
            if (counts[identity] > 1)
                key += "/" + QUrl::toPercentEncoding(id);
            g.cards.append({key, {x, y - rowHeight / 2, w, rowHeight}, {id}});
            y += rowHeight + gridPitch;
        }
    };
    auto column = [&](int i, const QString &key, const QStringList &ids, double y, int h = 0) {
        stack(key, ids, left[i], widths[i], y, h ? h : ids.size() * rowHeight);
    };
    auto countHeight = [](const QStringList &list) -> int { return int(list.size()) * rowHeight; };
    auto deviceHeight = [&](const QStringList &list) -> int {
        return list.isEmpty() ? 0 : countHeight(list) + int(list.size() - 1) * gridPitch;
    };
    const bool groupApps = applicationsGrouped(), groupPeople = participantsGrouped();
    auto applications = [&](const QString &key, const QStringList &ids, int top, int minimum) {
        QStringList people, apps;
        for (const auto &id : ids)
            (g.nodes[id].participantId.isEmpty() ? apps : people) << id;
        const auto first = g.cards.size();
        int height = 0;
        auto section = [&](QStringList &rows, const QString &groupKey, bool grouped) {
            sortRows(rows);
            for (const auto &id : rows) {
                const auto &node = g.nodes[id];
                const bool tall = node.participantManaged || (minimum && ids.size() == 1);
                const int h = tall ? 4 * gridPitch : rowHeight;
                if (!grouped || id == rows.first()) {
                    if (height) height += gridPitch;
                    g.cards.append({grouped ? groupKey : node.applicationKey,
                                    QRectF(left[0], top + height, widths[0], 0), {}, false, Rack::None, {0}});
                }
                auto &card = g.cards.last();
                card.rows << id;
                card.rowOffsets << card.rowOffsets.last() + h;
                card.rect.setHeight(card.rowOffsets.last());
                height += h;
            }
        };
        // Keep ordinary Fluxer playback with applications, even on the same bus.
        section(people, key + "-participants", groupPeople);
        section(apps, key, groupApps);
        const int space = std::max(height, minimum);
        for (auto i = first; i < g.cards.size(); ++i)
            g.cards[i].rect.translate(0, (space - height) / 2);
        return space;
    };
    int y = firstRow;
    for (int b : busOrder) {
        if (hiddenIds.contains(buses[b]))
            continue;
        const auto key = g.nodes[buses[b]].key;
        const int height = applications(key + "-apps", appRows[b], y, 3 * sendHeight);
        double cy = y + height / 2.;
        g.cards.append(
            {key, {left[1], cy - 1.5 * sendHeight, widths[1], 3 * sendHeight}, busRows[b], true});
        y += height + gridPitch;
    }
    // Share the bus rows' height with the destination column. Extra
    // devices only grow the graph when they no longer fit below A2.
    const auto tail = std::max(deviceHeight(monitors), countHeight(other));
    int outSpace = tail;
    QList<int> visibleSlots;
    for (int s = 0; s < 3; ++s) {
        if (!mixer.config.enabled(s) || hiddenIds.contains(g.slotsById[s]))
            continue;
        visibleSlots << s;
        outSpace += std::max(4 * gridPitch, countHeight(captures[s])) + gridPitch;
    }
    const int pad =
        visibleSlots.isEmpty()
            ? 0
            : int(std::max(0, y - firstRow - outSpace) / (visibleSlots.size() * gridPitch)) * gridPitch;
    double oy = firstRow;
    for (int s : std::as_const(visibleSlots)) {
        const auto key = g.nodes[g.slotsById[s]].key;
        const auto h = std::max(4 * gridPitch, countHeight(captures[s]));
        const double cy = oy + (pad + h) / 2.;
        column(2, key, {g.slotsById[s]}, cy, 4 * gridPitch);
        column(3, key + "-capture", captures[s], cy);
        oy += pad + h + gridPitch;
    }
    rack(Rack::Output, outputFilters, left[1], y, widths[2]);
    const int playbackBottom = y + rackHeight(outputFilters);
    if (!unassigned.isEmpty())
        y += applications("playback", unassigned, y, 0) + gridPitch;
    devices("generators", generators, left[0], widths[0], y + deviceHeight(generators) / 2.);
    y = std::max(playbackBottom, y + deviceHeight(generators));
    devices("devices", monitors, left[2], widths[2], oy + deviceHeight(monitors) / 2.);
    column(3, "captures", other, oy + tail - countHeight(other) / 2.);
    // Record membership before restoring saved positions. Mic and video cards
    // below have their own lanes, even where their left edges line up.
    for (auto &card : g.cards)
        for (int i = 0; i < g.headers.size(); ++i)
            if (card.rect.left() == left[i])
                card.column = i;
    y = std::max(y, qRound(oy) + tail) + 2 * gridPitch;
    if (!micSources.isEmpty() || !vin.isEmpty() || !vout.isEmpty() || !micApps.isEmpty()) {
        g.lanes.append({double(y), Glyph::Mic});
        const int top = y + gridPitch;
        const int filters = rackHeight(inputFilters);
        const int fxHeight =
            filters + (filters && !effects.isEmpty() ? gridPitch : 0) + deviceHeight(effects);
        const int inputs = std::max(rowHeight, deviceHeight(mics));
        const int outputs = countHeight(micApps);
        const int h = std::max({inputs, fxHeight, outputs});
        const bool fx = fxHeight > 0;
        const int cy =
            top + (filters ? std::clamp(rackHeader + rackRow / 2, inputs / 2, h - inputs / 2) : h / 2);
        const int recorderY =
            top + (filters ? std::clamp(filters - rackRow / 2, outputs / 2, h - outputs / 2) : h / 2);
        devices("microphones", mics, 5 * gridPitch, (fx ? 18 : 20) * gridPitch, cy);
        if (!vin.isEmpty())
            stack("processing", {vin}, (fx ? 60 : 75) * gridUnit, 8 * gridPitch, cy, rowHeight);
        const bool beforeVoice = inserted || (!vout.isEmpty() && !vin.isEmpty() && fx && destinations.contains(vin));
        const int effectsX = (beforeVoice ? 43 : 64) * gridPitch;
        if (beforeVoice)
            stack("voice", {vout}, 64 * gridPitch, 16 * gridPitch, recorderY, rowHeight);
        else if (!vout.isEmpty())
            stack("voice", {vout}, (fx ? 89 : 114) * gridUnit, (fx ? 16 : 17) * gridPitch, cy,
                  rowHeight);
        rack(Rack::Input, inputFilters, effectsX, top, 17 * gridPitch);
        devices("effects", effects, effectsX, 17 * gridPitch,
                filters ? top + fxHeight - deviceHeight(effects) / 2 : cy);
        stack("recorders", micApps, (fx ? 85 : 80) * gridPitch, (fx ? 15 : 20) * gridPitch, recorderY,
              outputs);
        y += h + 2 * gridPitch;
    }
    if (!videoSources.isEmpty() || !videoInputs.isEmpty()) {
        g.lanes.append({double(y), Glyph::Video});
        const int h = std::max(deviceHeight(videoSources), deviceHeight(videoInputs));
        devices("video-out", videoSources, 5 * gridPitch, 20 * gridPitch, y + gridPitch + h / 2.);
        devices("video-in", videoInputs, 80 * gridPitch, 20 * gridPitch, y + gridPitch + h / 2.);
        y += h + 2 * gridPitch;
    }
    g.size = {graphWidth, double(y + 4)};
    return g;
}
} // namespace Nodes
