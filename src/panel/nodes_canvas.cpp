#include "nodes_canvas.h"

#include "audio_session.h"
#include "mixer_theme.h"
#include "nodes_paint.h"
#include "nodes_meter.h"
#include "nodes_summary.h"
#include "nodes_visibility.h"
#include "participant_status.h"
#include <QApplication>
#include <QHelpEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QToolTip>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Nodes {
namespace {
const QString positions = "Positions/";
const QString graphPositions = positions + "Graph/";
const QString laneOffsets = positions + "Lane/";
constexpr int compactHeight = 56;
constexpr int wideWidth = 1320;

std::array<int, 2> litMeterBars(const AudioSession::Endpoint &state) {
    if (state.muted || state.offline)
        return {};
    return {meterBars(state.peaks.level[0]), meterBars(state.peaks.level[1])};
}

QRectF callerSwitch(QRectF row) {
    return Card::switchRect(row).translated(0, -11);
}

QRectF callerBadge(QRectF row, bool second) {
    return {callerSwitch(row).right() - 25 - (second ? 29 : 0), row.center().y() + 2, 25, 18};
}

QStringList voiceEffects(const QJsonObject &settings) {
    QStringList effects;
    if (settings["vocalCues"]["enabled"].toBool()) effects << "Vocal Cues";
    else if (settings["denoise"] == "rnnoise") effects << "RNNoise";
    else if (settings["denoise"] == "deep") effects << "DeepFilterNet";
    if (settings["gate"].toBool()) effects << "Gate";
    if (settings["compressor"].toBool()) effects << "Compressor";
    if (settings["normalize"].toBool()) effects << "Normalize";
    if (settings["limiter"].toBool()) effects << "Limiter";
    return effects;
}

QStringList pluginEffects(const QJsonObject &settings) {
    QStringList effects;
    int plugins = 0;
    for (const auto &item : settings["plugins"].toArray()) {
        const auto plugin = item.toObject();
        if (!plugin["enabled"].toBool())
            continue;
        if (++plugins <= 3)
            effects << plugin["name"].toString(plugin["id"].toString()).simplified().left(64);
    }
    if (plugins > 3)
        effects << QString("+%1 more").arg(plugins - 3);
    return effects;
}

QString enabledEffects(const QJsonObject &settings) {
    auto effects = voiceEffects(settings) + pluginEffects(settings);
    if (settings["eq"].toBool()) effects.prepend("EQ");
    return effects.isEmpty() ? "Effects off" : "Enabled effects  ·  " + effects.join(", ");
}

// Read the latest details on hover, including changes during a call. Use the
// current cable destinations so a renamed Chat bus or manual route is clear.
QString participantTip(const Node &n, const Layout &layout) {
    QStringList lines{n.name + "  ·  Fluxer", "User ID " + n.participantId};
    if (!n.participantStream.isEmpty())
        lines << n.participantStream;
    QStringList targets;
    for (const auto &cable : layout.cables)
        if (cable.source == n.id)
            targets << layout.nodes.value(cable.target).caption();
    const QString source = n.participantManaged ? "Fluxer voices" : "Standalone";
    lines << (targets.isEmpty() ? source + "  ·  No connection" : source + " → " + targets.join(", "));
    if (n.participantManaged) {
        const auto profile = ParticipantProfile::load(n.participantId);
        if (profile) {
            const auto gain = profile->value("volume").toDouble();
            const QString state = profile->value("muted").toBool() ? "Muted" : "Unmuted";
            lines << state + "  ·  " + QString::number(gain, 'f', 1) + " dB" << enabledEffects(*profile);
        } else {
            lines << "Saved voice settings unavailable";
        }
        if (!ParticipantProfile::path(n.participantId).isEmpty()) {
            const auto path = ParticipantStatus::directory().filePath(n.participantId + ".json");
            const auto peer = ParticipantStatus::read(QFileInfo(path));
            const auto warning = peer["warning"].toString().simplified();
            if (!warning.isEmpty())
                lines << warning.left(256);
            else if (peer["status"] == "waiting")
                lines << "Waiting for Chat";
        }
    }
    return lines.join('\n');
}

QPainterPath roundedPath(const QList<QPointF> &points) {
    QPainterPath path(points.first());
    for (int i = 1; i + 1 < points.size(); ++i) {
        auto here = points[i];
        QLineF prev(here, points[i - 1]), next(here, points[i + 1]);
        auto r = std::min({38., prev.length() / 2, next.length() / 2});
        if (r < .2) {
            path.lineTo(here);
            continue;
        }
        prev.setLength(r);
        next.setLength(r);
        path.lineTo(prev.p2());
        path.quadTo(here, next.p2());
    }
    path.lineTo(points.last());
    return path;
}
QPainterPath simplePath(QPointF from, QPointF to) {
    double dx = std::max(20., std::abs(to.x() - from.x()) * .48);
    QPainterPath path(from);
    path.cubicTo(from + QPointF(dx, 0), to - QPointF(dx, 0), to);
    return path;
}

int crossings(const QPainterPath &path, const Layout &layout) {
    QPainterPathStroker stroker;
    stroker.setWidth(2);
    const auto stroke = stroker.createStroke(path);
    int count = stroke.intersects(layout.summary) ? 1 : 0;
    for (const auto &other : layout.cards)
        if (stroke.intersects(other.rect.adjusted(2, 2, -2, -2)))
            ++count;
    return count;
}

// Leave the output going right, go around the cards, then enter the input
// from the left. Reversing a forward cubic here used to create two sharp
// tips and put the middle of the cable behind the rack.
QPainterPath returnPath(QPointF a, QPointF b, QRectF from, QRectF to, const Layout &layout) {
    const auto top = std::min(from.top(), to.top()) - gridPitch;
    const auto bottom = std::max(from.bottom(), to.bottom()) + gridPitch;
    QList<double> levels;
    if (to.bottom() + 2 * gridPitch <= from.top())
        levels << from.top() - 2 * gridPitch << to.bottom() + gridPitch;
    if (from.bottom() + 2 * gridPitch <= to.top())
        levels << from.bottom() + 2 * gridPitch << to.top() - gridPitch;
    if (a.y() + b.y() < top + bottom)
        levels << top << bottom;
    else
        levels << bottom << top;
    QPainterPath best;
    int collisions = std::numeric_limits<int>::max();
    for (double y : levels) {
        const double right = a.x() + 3 * gridUnit, left = b.x() - 3 * gridUnit;
        const auto path = roundedPath({a, {right, a.y()}, {right, y}, {left, y}, {left, b.y()}, b});
        const int count = crossings(path, layout);
        if (count < collisions) {
            collisions = count;
            best = path;
        }
        if (!count)
            break;
    }
    return best;
}

// Section zero is playback. Mic and Video are optional and follow in order.
int sectionAt(const Layout &layout, qreal y) {
    int section = 0;
    for (const auto &lane : layout.lanes)
        if (y >= lane.first)
            ++section;
    return section;
}

qreal laneOffset(const Layout &layout, int section, const QRectF &rect) {
    const auto top = layout.lanes[section - 1].first;
    const auto bottom = section < layout.lanes.size() ? layout.lanes[section].first
                                                      : layout.size.height() - 4;
    // A deliberate drop outside the card's own lane stays at its graph position.
    return rect.top() >= top && rect.bottom() <= bottom ? rect.top() - top : -1.;
}

void restorePositions(Layout &layout, const Layout &original, const QMap<QString, QPointF> &origins) {
    struct Placement {
        Card *card;
        QPointF point;
        qreal distance;
        int home;
    };
    struct Section {
        QList<Placement> manual;
        QList<Card *> automatic;
    };
    QSettings settings("LocalAudio", "Nodes");
    QList<Section> sections(layout.lanes.size() + 1);
    for (auto &card : layout.cards) {
        const auto &key = card.key;
        const auto origin = origins.value(key);
        const int home = sectionAt(original, origin.y());
        auto value = settings.value(graphPositions + key);
        if (!value.isValid()) {
            auto offset = settings.value(positions + key);
            // Previously all devices in a column shared one offset.
            if (!offset.isValid() && key.contains('/') && !key.startsWith("app/"))
                offset = settings.value(positions + key.section('/', 0, 0));
            if (offset.canConvert<QPointF>()) {
                value = origin + offset.toPointF();
                settings.setValue(graphPositions + key, value);
            }
        }
        auto point = value.toPointF();
        if (!value.canConvert<QPointF>() || !std::isfinite(point.x()) || !std::isfinite(point.y())) {
            sections[home].automatic << &card;
            continue;
        }
        int section = 0;
        if (home) {
            auto offset = settings.value(laneOffsets + key);
            if (!offset.isValid()) {
                // Recover the old in-lane position even if a channel was added
                // while closed. Old offsets used the graph before reserveSummary().
                const auto legacy = settings.value(positions + key);
                const auto prior = legacy.canConvert<QPointF>() ? origin + legacy.toPointF() : point;
                offset = laneOffset(original, home, QRectF(prior, card.rect.size()));
                settings.setValue(laneOffsets + key, offset);
            }
            bool valid;
            const auto dy = offset.toDouble(&valid);
            if (valid && dy >= 0 && std::isfinite(dy)) {
                section = home;
                point.setY(layout.lanes[home - 1].first + dy);
            }
        }
        sections[section].manual.append({&card, point, (point - origin).manhattanLength(), home});
    }
    if (std::all_of(sections.cbegin(), sections.cend(),
                    [](const Section &s) { return s.manual.isEmpty(); }))
        return;
    QMultiMap<qreal, QRectF> taken;
    // Moving titles are placed after the cards. Only fixed headings reserve space.
    if (!layout.hasColumns())
        for (const auto &header : std::as_const(layout.headers))
            taken.insert(header.top(), header);
    auto reserve = [&](const QRectF &rect) {
        const auto area = rect.adjusted(-5, -4, 5, 4);
        for (const auto &other : std::as_const(taken))
            if (area.intersects(other))
                return false;
        taken.insert(rect.top(), rect);
        return true;
    };
    // Place each section before its successors. An automatic bus displaced
    // by a saved card must grow playback, never jump past Mic or Video.
    qreal shift = 0;
    for (int i = 0; i < sections.size(); ++i) {
        auto &s = sections[i];
        qreal bottom = 0;
        // Absolute placements, including swaps and cross-lane drops, go first.
        std::sort(s.manual.begin(), s.manual.end(), [](const Placement &a, const Placement &b) {
            return a.distance == b.distance ? a.card->key < b.card->key : a.distance < b.distance;
        });
        for (const auto &p : std::as_const(s.manual)) {
            auto rect = p.card->rect;
            rect.moveTopLeft(p.point + QPointF(0, shift));
            if (reserve(rect)) {
                p.card->rect = rect;
                if (i)
                    bottom = std::max(bottom, rect.bottom());
            } else
                sections[p.home].automatic << p.card;
        }
        // Keep unaffected defaults in place. Walk obstacles from top to bottom
        // to find temporary space without rewriting anyone's saved coordinates.
        QList<Card *> displaced;
        for (auto *card : std::as_const(s.automatic)) {
            card->rect.translate(0, shift);
            if (!reserve(card->rect))
                displaced << card;
        }
        for (auto *card : std::as_const(displaced)) {
            for (const auto &other : std::as_const(taken))
                if (card->rect.adjusted(-5, -4, 5, 4).intersects(other))
                    card->rect.moveTop(other.bottom() + gridPitch);
            taken.insert(card->rect.top(), card->rect);
            bottom = std::max(bottom, card->rect.bottom());
        }
        if (i < layout.lanes.size()) {
            auto &divider = layout.lanes[i].first;
            shift = std::max(shift, bottom + gridPitch - divider);
            divider += shift;
        } else if (i)
            layout.size.setHeight(std::max(layout.size.height() + shift, bottom + gridPitch + 4));
    }
}
} // namespace

Canvas::Canvas(AudioSession *session, QWidget *parent)
    : QWidget(parent), session(session), summary(new Summary(session, this)) {
    connect(summary, &Summary::pinChanged, this, [this](bool pinned) {
        pinnedBus = pinned ? activeBus : -1;
        updateHint();
        setFocus();
    });
    connect(summary, &Summary::destinationClicked, this, [this](int slot) {
        const int bus = pinnedBus >= 0 ? pinnedBus : activeBus;
        auto edge = layout.connection(layout.sendId(bus, slot), layout.slotsById.value(slot));
        if (!busy && layout.cables.contains(edge)) {
            select(edge);
            setFocus();
        }
    });
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 200);
    setAccessibleName("Node graph");
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(&voiceFiles, &QFileSystemWatcher::directoryChanged, this, &Canvas::refreshVoices);
    auto repaintMeters = [this] {
        if (!isVisible() || window()->isMinimized()) {
            lastMeterBars.clear();
            return;
        }
        for (const auto &n : std::as_const(layout.nodes)) {
            if ((n.meter < 0 && !n.participantManaged) || !n.online || !rows.contains(n.id))
                continue;
            const auto bars = barsFor(n);
            const auto previous = lastMeterBars.constFind(n.id);
            if (previous != lastMeterBars.cend() && bars == previous.value())
                continue;
            lastMeterBars.insert(n.id, bars);
            const auto row = rows.value(n.id);
            const auto area = n.participantManaged ? row.adjusted(37, 25, -72, -2)
                : row.adjusted(row.width() - (n.isBus() ? 150 : 110), 1, -6, -1);
            update(QRectF(offset + area.topLeft() * scale, area.size() * scale).toAlignedRect());
        }
    };
    if (session) {
        connect(session, &AudioSession::metersUpdated, this, repaintMeters);
        connect(session, &AudioSession::meterReset, this, repaintMeters);
    }
}
void Canvas::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    refreshVoices();
}

void Canvas::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    refreshVoices();
}

// Profiles and worker status are atomically replaced. Watch their directories
// while the caller rows are visible, keeping file IO out of meter repaints.
void Canvas::refreshVoices() {
    voices.clear();
    QStringList watch;
    if (isVisible()) {
        const auto dir = ParticipantStatus::directory();
        for (const auto &n : std::as_const(layout.nodes)) {
            const auto &id = n.participantId;
            if (!n.participantManaged || !rows.contains(n.id) || voices.contains(id))
                continue;
            const auto path = ParticipantProfile::path(id);
            if (path.isEmpty())
                continue;
            if (watch.isEmpty())
                watch << QFileInfo(path).absolutePath() << dir.absolutePath();
            auto &voice = voices[id];
            if (const auto profile = ParticipantProfile::load(id)) {
                voice.valid = true;
                voice.eq = profile->value("eq").toBool();
                if (!voiceEffects(*profile).isEmpty())
                    voice.fx = CallerSection::Voice;
                else if (!pluginEffects(*profile).isEmpty())
                    voice.fx = CallerSection::Plugins;
                voice.muted = profile->value("muted").toBool();
            }
            const auto peer = ParticipantStatus::read(QFileInfo(dir.filePath(id + ".json")));
            voice.warning = !voice.valid || !peer["warning"].toString().isEmpty() || peer["status"] == "waiting";
        }
    }
    if (session) {
        QSet<QString> requested;
        for (auto it = voices.cbegin(); it != voices.cend(); ++it)
            if (it->valid && !it->muted)
                requested.insert(it.key());
        session->setParticipantMeters(requested);
    }
    const auto previous = voiceFiles.directories();
    for (const auto &path : previous)
        if (!watch.contains(path))
            voiceFiles.removePath(path);
    for (const auto &path : std::as_const(watch))
        if (!previous.contains(path) && QDir(path).exists())
            voiceFiles.addPath(path);
    update();
}

bool Canvas::voiceSwitchAt(const Node &n, QPointF point) const {
    return n.participantManaged && voices.value(n.participantId).valid &&
           callerSwitch(rows.value(n.id)).adjusted(-4, -4, 4, 4).contains(point);
}

std::optional<CallerSection> Canvas::voiceBadgeAt(const Node &n, QPointF point) const {
    if (!n.participantManaged)
        return {};
    const auto voice = voices.value(n.participantId);
    const auto row = rows.value(n.id);
    if (voice.fx && callerBadge(row, false).contains(point))
        return voice.fx;
    if (voice.eq && callerBadge(row, voice.fx.has_value()).contains(point))
        return CallerSection::Equalizer;
    return {};
}

std::array<int, 2> Canvas::barsFor(const Node &n) const {
    if (!session || !n.online)
        return {};
    if (!n.participantManaged)
        return litMeterBars(session->endpoint(n.meter));
    const auto voice = voices.value(n.participantId);
    if (!voice.valid || voice.muted)
        return {};
    return litMeterBars(session->participantMeter(n.participantId));
}

void Canvas::setLayoutData(Layout data) {
    if (drag != Drag::None)
        cancel();
    // A saved send ID is synthetic. Also compare its endpoints so replacing
    // a device cannot transfer an armed Delete action to the replacement.
    const auto changed = [&](QString id) {
        return layout.nodes.value(id).raw != data.nodes.value(id).raw;
    };
    if (!data.cables.contains(selected) || changed(selected.source) || changed(selected.target) ||
        (selected.type == Link::Send &&
         data.buses.value(selected.bus) != layout.buses.value(selected.bus)))
        selected = {};
    auto remap = [&](int index) {
        if (index < 0 || layout.buses.isEmpty()) return index;
        const auto raw = layout.nodes.value(layout.buses.value(index)).raw;
        for (int i = 0; i < data.buses.size(); ++i)
            if (data.nodes.value(data.buses[i]).raw == raw) return i;
        return -1;
    };
    activeBus = remap(activeBus);
    pinnedBus = remap(pinnedBus);
    original = std::move(data);
    arrangeCards();
    if (!rows.contains(layout.buses.value(activeBus)))
        activeBus = -1;
    if (!rows.contains(layout.buses.value(pinnedBus)))
        pinnedBus = -1;
    lastMeterBars.clear();
    refreshVoices();
    icons.clear();
    for (const auto &n : std::as_const(original.nodes)) {
        if (!rows.contains(n.id) ||
            (n.glyph != Glyph::App && n.glyph != Glyph::Capture && n.glyph != Glyph::Effect && !n.video))
            continue;
        QStringList keys{n.icon};
        if (n.participantId.isEmpty())
            keys << n.raw.toLower() << n.name.toLower().section(' ', 0, 0);
        if (n.raw == "spotify")
            keys << "spotify-launcher" << "com.spotify.Client";
        keys.removeDuplicates();
        for (const auto &key : keys) {
            if (key.isEmpty() || key.contains('/'))
                continue;
            auto icon = QIcon::fromTheme(key);
            if (icon.isNull()) {
                for (const auto &dir :
                     {"pixmaps/", "icons/hicolor/256x256/apps/", "icons/hicolor/128x128/apps/"}) {
                    auto file =
                        QStandardPaths::locate(QStandardPaths::GenericDataLocation, dir + key + ".png");
                    if (!file.isEmpty()) {
                        icon = QIcon(file);
                        break;
                    }
                }
            }
            if (!icon.isNull()) {
                icons[n.id] = icon;
                break;
            }
        }
    }
    hover.clear();
    hoverCable = -1;

    updateSearch();
    if (autoFit)
        fit();
    updateHint();
    update();
}
bool Canvas::occupied(const Card &card) const {
    const auto area = card.rect.adjusted(-5, -4, 5, 4);
    for (const auto &other : layout.cards)
        if (other.key != card.key && !dragStarts.contains(other.key) && area.intersects(other.rect))
            return true;
    if (!layout.hasColumns())
        for (const auto &header : layout.headers)
            if (area.intersects(header))
                return true;
    return false;
}
bool Canvas::canMoveTo(QPointF position) const {
    const auto delta = position - start;
    for (const auto &card : layout.cards) {
        const auto origin = dragStarts.constFind(card.key);
        if (origin == dragStarts.cend())
            continue;
        auto candidate = card;
        candidate.rect.moveTopLeft(origin.value() + delta);
        if (occupied(candidate))
            return false;
    }
    return true;
}
void Canvas::applyNames() {
    QSettings settings("LocalAudio", "Nodes");
    for (auto &node : layout.nodes) {
        if (node.nameKey.isEmpty()) continue;
        node.name = settings.value(node.nameKey, original.nodes.value(node.id).name).toString();
    }
}

void Canvas::renameNode(const Node &node, bool reset) {
    const auto current = [&] {
        return rows.contains(node.id) && layout.nodes.value(node.id).nameKey == node.nameKey;
    };
    if (!current()) return;
    QString name;
    if (!reset) {
        QInputDialog dialog(this);
        dialog.setWindowTitle("Rename node");
        dialog.setLabelText("Display name in Nodes");
        dialog.setTextValue(node.name);
        dialog.setOkButtonText("Save");
        if (dialog.exec() != QDialog::Accepted || !current()) return;
        name = dialog.textValue().simplified();
    }
    QSettings settings("LocalAudio", "Nodes");
    if (name.isEmpty() || name == original.nodes.value(node.id).name)
        settings.remove(node.nameKey);
    else
        settings.setValue(node.nameKey, name);
    applyNames();
    updateSearch();
    updateHint();
    update();
}

void Canvas::arrangeCards() {
    compact = width() < wideWidth;
    layout = original;
    applyNames();
    if (!compact && !layout.cards.isEmpty())
        layout.reserveSummary();
    if (compact && layout.headers.size() == 4) {
        if (std::none_of(layout.cards.cbegin(), layout.cards.cend(),
                         [](const Card &c) { return c.column == 3; })) {
            layout.headers.removeLast();
            layout.size.setWidth(layout.headers.last().right() + gridPitch);
        }
    }
    origins.clear();
    // Older layouts stored offsets against the graph before the wide inspector
    // was added. Convert each card on first sight, including returning devices.
    for (const auto &c : std::as_const(original.cards))
        origins.insert(c.key, c.rect.topLeft());
    selectedCards.removeIf([&](const QString &key) { return !origins.contains(key); });
    restorePositions(layout, original, origins);
    updatePaths();
    revealHeaders();
    placeSummary();
}
void Canvas::revealHeaders() {
    // Stacking can add a row above y=0. Keep it in view if the user hasn't
    // panned past the headings. Never change the zoom or jump during a drag.
    if (offset.y() >= 0)
        for (const auto &header : std::as_const(layout.headers))
            offset.setY(std::max(offset.y(), (6 - header.top()) * scale));
}
QRectF Canvas::summaryRect() const {
    if (compact)
        return {};
    const int bus = pinnedBus >= 0 ? pinnedBus : activeBus;
    const auto count =
        std::count_if(layout.cables.cbegin(), layout.cables.cend(),
                      [bus](const Cable &c) { return c.type == Link::Send && c.bus == bus; });
    auto area = layout.summary;
    area.setHeight(105 + count * 34);
    // The inspector yields to manual placements. Its invisible reservation
    // must never reject a drop or evict a saved card during a graph refresh.
    for (const auto &card : layout.cards)
        if (card.rect.adjusted(-5, -4, 5, 4).intersects(area))
            return {};
    return area;
}
void Canvas::placeSummary() {
    if (layout.cards.isEmpty())
        return;
    const auto area = summaryRect();
    if (area.isEmpty())
        summary->place({0, height() - compactHeight, width(), compactHeight}, true);
    else
        summary->place(QRectF(offset + area.topLeft() * scale, area.size() * scale).toRect(), false);
}
void Canvas::updatePaths() {
    rows.clear();
    paths.clear();
    stageLinks.clear();
    layout.alignHeaders();
    graphBounds = QRectF(QPointF(), layout.size);
    for (const auto &header : std::as_const(layout.headers))
        graphBounds |= header.adjusted(-gridPitch, -6, gridPitch, 0);
    QHash<QString, QRectF> boxes;
    for (const auto &c : std::as_const(layout.cards)) {
        graphBounds |= c.rect.adjusted(-14, -12, 14, 12);
        for (int i = 0; i < c.rows.size(); ++i) {
            rows.insert(c.rows[i], c.row(i));
            boxes.insert(c.rows[i], c.rect);
        }
    }
    for (const auto &e : std::as_const(layout.cables)) {
        auto a = anchor(e.source, false), b = anchor(e.target, true);
        const auto &source = layout.nodes[e.source];
        if (source.rack != Rack::None && source.rack == layout.nodes[e.target].rack &&
            qFuzzyCompare(b.y(), a.y() + rackRow)) {
            stageLinks.insert(paths.size());
            QPainterPath path(Card::stage(rows.value(e.source)) + QPointF(0, 4));
            path.lineTo(Card::stage(rows.value(e.target)) - QPointF(0, 4));
            paths << path;
        } else if (e.type == Link::External && !source.isBus() && b.x() < a.x()) {
            paths << returnPath(a, b, boxes.value(e.source), boxes.value(e.target), layout);
        } else if (e.type == Link::External && !source.video &&
                   (source.isBus() || b.x() - a.x() >= 12 * gridPitch)) {
            // Direct connections go around intervening cards. The bus monitor
            // exits along its divider, independently of the three send sockets.
            const double bottom =
                (layout.lanes.isEmpty() ? layout.size.height() - 4 : layout.lanes.first().first) - 17;
            const double y = a.y() + b.y() < bottom ? 43. : bottom;
            if (source.isBus()) {
                const auto row = rows.value(e.source);
                const double gap = row.bottom() + gridUnit;
                const double right = boxes.value(e.source).right() + gridPitch;
                paths << roundedPath({a,
                                      {a.x(), gap},
                                      {right, gap},
                                      {right, y},
                                      {b.x() - 20, y},
                                      {b.x() - 20, b.y()},
                                      b});
            } else {
                const auto direct = simplePath(a, b);
                if (!crossings(direct, layout)) {
                    paths << direct;
                    continue;
                }
                // Separate a bypass from the adjacent bus cable near the shared socket.
                QPainterPath bypass(a);
                bypass.cubicTo(a + QPointF(24, 0), QPointF(a.x() + 20, y), QPointF(a.x() + 84, y));
                bypass.lineTo(b.x() - 72, y);
                bypass.cubicTo(QPointF(b.x() - 20, y), b - QPointF(18, 0), b);
                paths << bypass;
            }
        } else
            paths << simplePath(a, b);
    }
    for (const auto &path : std::as_const(paths))
        graphBounds |= path.boundingRect().adjusted(-5, -5, 5, 5);
}
QPointF Canvas::anchor(const QString &id, bool input) const {
    auto r = rows.value(id);
    return {input ? r.left() : r.right(), r.center().y()};
}
void Canvas::setScale(double value) {
    scale = qBound(.05, value, 3.);
    emit zoomChanged(qRound(scale * 100));
}
void Canvas::fit() {
    const auto r = graphBounds;
    if (r.isEmpty())
        return;
    autoFit = true;
    fittedWithFooter = !summary->isHidden() && summaryRect().isEmpty();
    const int availableHeight = height() - (fittedWithFooter ? compactHeight : 0);
    setScale(std::min(width() / r.width(), availableHeight / r.height()));
    offset = QPointF((width() - r.width() * scale) / 2, 0) - r.topLeft() * scale;
    placeSummary();
    update();
}
void Canvas::zoom(double ratio, QPointF center) {
    auto focus = world(center);
    autoFit = false;
    setScale(scale * ratio);
    offset = center - focus * scale;
    placeSummary();
    update();
}
void Canvas::resizeEvent(QResizeEvent *) {
    if (compact != (width() < wideWidth)) {
        if (drag == Drag::Card)
            cancel();
        arrangeCards();
    }
    if (autoFit)
        fit();
    else
        placeSummary();
}
void Canvas::resetLayout() {
    if (arrangingCards()) {
        selectedCards.clear();
        cancel();
    }
    QSettings("LocalAudio", "Nodes").remove("Positions");
    arrangeCards();
    fit();
}
bool Canvas::connected(const Node &n) const {
    return std::any_of(layout.cables.begin(), layout.cables.end(), [&](const Cable &e) {
        return e.type != Link::Internal && (e.source == n.id || e.target == n.id);
    });
}
bool Canvas::highlighted(const Cable &c) const {
    if (!selected.source.isEmpty())
        return selected == c;
    return activeBus >= 0 &&
           ((c.type == Link::Send && c.bus == activeBus) || c.target == layout.buses.value(activeBus));
}

void Canvas::drawRow(QPainter &p, const Node &n, QRectF r) {
    const auto &theme = mixerTheme();
    const QColor color = n.color();
    const bool hot = hover == n.id || selected.source == n.id || selected.target == n.id;
    const bool drop = drag == Drag::Patch && layout.allowed(held, n.id);
    auto x = r.left() + 16, y = r.center().y(), end = r.right() - 15;
    if (hot || (drop && r.contains(pointer)) || matches.contains(n.id)) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(color.red(), color.green(), color.blue(), hot && !n.send() ? 20 : 42));
        p.drawRoundedRect(r.adjusted(2, 2, -2, -2), 6, 6);
    }
    auto label = [&](QRectF box, int size, QFont::Weight weight = QFont::Medium) {
        fontSize(p, size, weight);
        p.setPen(text);
        p.drawText(box, Qt::AlignVCenter,
                   p.fontMetrics().elidedText(n.name, Qt::ElideRight, int(box.width())));
    };
    auto stereo = [&](QRectF area, QColor ink) {
        auto bars = barsFor(n);
        fontSize(p, 12);
        for (int channel = 0; channel < 2; ++channel) {
            const double cy = area.top() + (channel + .5) * area.height() / 2;
            p.setPen(text);
            p.drawText(QRectF(area.x(), cy - 10, 13, 20), Qt::AlignVCenter, channel ? "R" : "L");
            segments(p, {area.left() + 17, cy - 5, area.width() - 17, 10}, ink, bars[channel]);
        }
    };
    auto drawSwitch = [&](QRectF track, bool on, QColor ink) {
        p.setPen(Qt::NoPen);
        p.setBrush(on ? ink : blend(theme.window.field, subtle, .33));
        p.drawRoundedRect(track, 8, 8);
        p.setBrush(on ? text : subtle);
        p.drawEllipse(QPointF(on ? track.right() - 8 : track.left() + 8, track.center().y()), 6.2, 6.2);
    };
    if (n.send()) {
        const auto track = Card::switchRect(r);
        slotTag(p, {x + 16, y}, n.slot);
        label({x + 44, y - 12, track.left() - x - 51, 24}, 14);
        drawSwitch(track, connected(n), color);
    } else if (n.isBus()) {
        badge(p, n, {x + 2, y - 21, 42, 42});
        x += 63;
        label({x, y - 34, end - x, 24}, 18, QFont::Bold);
        if (n.online)
            stereo({x, y - 5, 115, 38}, color);
        else
            offline(p, {x + 34, y + 13});
    } else if (n.isSlot()) {
        outputGlyph(p, n, {x + 16, y}, 27);
        x += 47;
        fontSize(p, 14);
        p.setPen(subtle);
        p.drawText(QRectF(x, y - 21, 48, 20), Qt::AlignVCenter, QString("A%1").arg(n.slot));
        label({x, y - 2, end - x - 94, 22}, 16, QFont::DemiBold);
        if (n.online) {
            const auto bus = layout.buses.value(activeBus);
            const bool receives = !bus.isEmpty() && layout.cables.contains(layout.connection(bus, n.id));
            stereo({end - 88, y - 19, 88, 38}, receives ? layout.nodes[bus].color() : theme.icon);
        } else
            offline(p, {end - 38, y});
    } else if (n.participantManaged) {
        const auto voice = voices.value(n.participantId);
        const auto track = callerSwitch(r);
        const QColor violet("#a889fa");
        if (icons.contains(n.id))
            icons[n.id].paint(&p, QRectF(x - 3, y - 12, 24, 24).toRect());
        else
            glyph(p, Glyph::Chat, {x + 9, y}, violet, 22);
        x += 30;
        label({x, y - 23, track.left() - x - (voice.warning ? 21 : 6), 24}, 15, QFont::DemiBold);
        if (voice.valid)
            drawSwitch(track, !voice.muted, violet);
        if (voice.warning) {
            fontSize(p, 15, QFont::Bold);
            p.setPen(amber);
            p.drawText(QRectF(track.left() - 20, y - 22, 15, 22), Qt::AlignCenter, "!");
        }
        const auto bars = barsFor(n);
        for (int i = 0; i < 2; ++i)
            segments(p, {x, y + 3 + i * 9, 78, 7}, violet, bars[i]);
        auto tag = [&](QRectF box, const QString &name, QColor ink) {
            p.setPen(Qt::NoPen);
            p.setBrush(blend(theme.window.field, ink, .17));
            p.drawRoundedRect(box, 4, 4);
            p.setPen(ink);
            fontSize(p, 11, QFont::Bold);
            p.drawText(box, Qt::AlignCenter, name);
        };
        if (voice.fx) tag(callerBadge(r, false), "FX", QColor("#70e5c3"));
        if (voice.eq) tag(callerBadge(r, voice.fx.has_value()), "EQ", QColor("#d2afff"));
    } else {
        const int size = r.height() > 3 * gridPitch ? 31 : 23;
        if (n.rack != Rack::None) {
            const auto dot = Card::stage(r);
            p.setPen(QPen(hot ? text : blend(subtle, theme.accent, .5), 1.6));
            p.setBrush(hot ? theme.accent : theme.window.field);
            p.drawEllipse(dot, 3.5, 3.5);
        } else if (icons.contains(n.id))
            icons[n.id].paint(&p, QRectF(x, y - size / 2., size, size).toRect());
        else
            glyph(p, n.glyph, {x + size / 2., y}, n.video ? color : text, size - 2);
        x = n.rack == Rack::None ? x + size + 15 : r.left() + 5 * gridUnit;
        if (n.glyph == Glyph::Mic && n.raw != "voice_out" &&
            std::any_of(layout.cables.cbegin(), layout.cables.cend(), [&](const Cable &c) {
                return c.source == n.id && layout.nodes[c.target].raw != "voice_in";
            })) {
            end -= 40;
            fontSize(p, 12, QFont::DemiBold);
            p.setPen(amber);
            p.drawText(QRectF(end, y - 10, 40, 20), Qt::AlignCenter, "RAW");
        }
        if (n.memberCount > 1) {
            fontSize(p, 13, QFont::DemiBold);
            const auto count = QString("×%1").arg(n.memberCount);
            const auto width = p.fontMetrics().horizontalAdvance(count) + 4;
            p.setPen(subtle);
            p.drawText(QRectF(end - width, y - 10, width, 20), Qt::AlignRight | Qt::AlignVCenter, count);
            end -= width + 4;
        }
        if (n.meter >= 0) {
            end -= 73;
            stereo({end, y - 14, 74, 28}, theme.icon);
        }
        label({x, y - 13, end - x, 26}, r.height() > 3 * gridPitch ? 16 : 15);
    }
    for (bool input : {true, false}) {
        if (input ? !n.input : !n.output)
            continue;
        const auto a = anchor(n.id, input);
        const bool active = input ? drop : held == n.id && drag == Drag::Patch;
        QColor ink = hot ? text : subtle;
        bool internal = false, external = false;
        for (int i = 0; i < layout.cables.size(); ++i) {
            const auto &c = layout.cables.at(i);
            if ((input ? c.target : c.source) != n.id)
                continue;
            if (stageLinks.contains(i)) {
                internal = true;
                continue;
            }
            external = true;
            ink = text;
            if (highlighted(c)) {
                ink = activeBus >= 0 ? layout.nodes[layout.buses[activeBus]].color().lighter(134) : text;
                break;
            }
        }
        // Internal ports are represented by the flow line. Reveal the side
        // sockets when patching or hovering so every stage remains editable.
        if (internal && !external && !hot && !active)
            continue;
        p.setPen(QPen(active ? text : ink, active ? 2.3 : 1.8));
        p.setBrush(active ? color : theme.window.field);
        const double radius = active ? 6. : 4.4;
        p.drawEllipse(a, radius, radius);
    }
}

void Canvas::drawCard(QPainter &p, const Card &card) {
    const auto &n = layout.nodes[card.rows.first()];
    const auto &t = mixerTheme();
    const bool hot = card.rows.contains(hover) || (drag == Drag::Card && card.key == held);
    const bool current = n.isBus() && n.bus == activeBus;
    auto ink = current ? n.color() : hot ? subtle : blend(t.edge, subtle, .40);
    if (!current && activeBus >= 0)
        for (const auto &c : std::as_const(layout.cables))
            if (highlighted(c) && (card.rows.contains(c.source) || card.rows.contains(c.target))) {
                ink = blend(ink, layout.nodes[layout.buses[activeBus]].color(), .65);
                break;
            }
    if (snapTarget == card.key)
        ink = blend(t.accent, text, .55);
    const bool member = selectedCards.contains(card.key);
    if (member)
        ink = t.accent;
    const bool blocked = dropBlocked && dragStarts.contains(card.key) && occupied(card);
    surface(p, card.rect, blocked ? amber : ink, current || member || blocked);
    if (card.rack != Rack::None) {
        const auto header = card.heading();
        const bool input = card.rack == Rack::Input;
        const auto accent = blend(t.accent, text, .38);
        glyph(p, Glyph::Filter, {header.left() + 3 * gridUnit, header.center().y()}, accent, 20);
        p.setPen(text);
        fontSize(p, 15, QFont::DemiBold);
        p.drawText(header.adjusted(6 * gridUnit, 0, 0, 0), Qt::AlignVCenter, "EasyEffects");
        p.setPen(accent);
        fontSize(p, 13, QFont::DemiBold);
        p.drawText(header.adjusted(0, 0, -gridPitch, 0), Qt::AlignRight | Qt::AlignVCenter,
                   input ? "Mic" : "Playback");
        p.setPen(QPen(blend(t.window.field, subtle, .3), 1));
        p.drawLine(header.bottomLeft() + QPointF(1, 0), header.bottomRight() - QPointF(1, 0));
    }
    for (int i = 0; i < card.rows.size(); ++i) {
        auto r = card.row(i);
        p.setPen(QPen(blend(t.window.field, subtle, .23), 1));
        if (i == 1 && card.combined) {
            p.drawLine(r.topLeft() + QPointF(0, 8), QPointF(r.left(), card.rect.bottom() - 8));
            for (const auto &link : std::as_const(layout.cables))
                if (link.source == n.id) {
                    p.setPen(QPen(highlighted(link) ? n.color() : subtle, 2));
                    p.drawLine(anchor(n.id, false), QPointF(r.left(), card.rect.bottom()));
                    break;
                }
        } else if (i && card.rack == Rack::None)
            p.drawLine(r.topLeft() + QPointF(card.combined ? 8 : 1, 0), r.topRight() - QPointF(8, 0));
    }
    for (int i = 0; i < card.rows.size(); ++i)
        drawRow(p, layout.nodes[card.rows[i]], card.row(i));
}

void Canvas::paintEvent(QPaintEvent *event) {
    QPainter p(this);
    const auto &t = mixerTheme();
    auto background =
        t.highContrast ? t.window.background : blend(t.window.background, t.window.field, .3);
    p.fillRect(event->rect(), background);
    p.translate(offset);
    p.scale(scale, scale);
    auto visible = QRectF(world(event->rect().topLeft()), world(event->rect().bottomRight()))
                       .adjusted(-8, -8, 8, 8);
    p.setPen(QPen(blend(background, subtle, drag == Drag::Card ? .44 : .23), 0));
    const int grid = drag == Drag::Card && gridSpacing() == gridPitch ? gridUnit : gridSpacing();
    QVector<QPointF> dots;
    for (double y = std::floor(visible.top() / grid) * grid; y <= visible.bottom(); y += grid)
        for (double x = std::floor(visible.left() / grid) * grid; x <= visible.right(); x += grid)
            dots.append({x, y});
    p.drawPoints(dots.constData(), dots.size());
    p.setRenderHint(QPainter::Antialiasing);
    constexpr Glyph symbols[] = {Glyph::App, Glyph::Bus, Glyph::Headset, Glyph::Consumers};
    static const QStringList names{"Applications", "Buses & sends", "Outputs", "Consumers"};
    for (int i = 0; i < layout.headers.size(); ++i) {
        auto r = layout.headers[i];
        glyph(p, symbols[i], {r.left() + 17, r.center().y()}, text, 23);
        p.setPen(text);
        fontSize(p, 16, QFont::DemiBold);
        p.drawText(r.adjusted(47, 0, 0, 0), Qt::AlignVCenter, names[i]);
    }
    for (int i = 0; i < layout.lanes.size(); ++i) {
        auto [y, symbol] = layout.lanes[i];
        double bottom =
            i + 1 < layout.lanes.size() ? layout.lanes[i + 1].first : layout.size.height() - 4;
        p.setPen(QPen(blend(background, subtle, .43), 1));
        p.drawLine(QPointF(17, y), QPointF(graphBounds.right() - 17, y));
        glyph(p, symbol == Glyph::Video ? Glyph::Camera : symbol, {42, (bottom + y) / 2}, text, 23);
    }
    auto drawCable = [&](int i, bool bright) {
        const auto &link = layout.cables[i];
        const auto &a = layout.nodes[link.source], &b = layout.nodes[link.target];
        auto c = (b.isBus() ? b : a).color();
        if (link == moving)
            p.setOpacity(.2);
        p.setBrush(Qt::NoBrush);
        auto stroke = [&](QColor color, double width) {
            p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(paths[i]);
        };
        stroke(background, bright ? 7 : 4.5);
        if (bright) {
            QColor glow = c;
            glow.setAlpha(56);
            stroke(glow, 8);
            stroke(c, 3.8);
            stroke(blend(c, Qt::white, .62), 1.6);
        } else {
            stroke(blend(background, subtle, activeBus >= 0 || !query.isEmpty() ? .59 : .75), 2.1);
        }
        p.setOpacity(1);
    };
    auto bright = [&](int i) {
        const auto &e = layout.cables.at(i);
        return i == hoverCable || highlighted(e) || hover == e.source || hover == e.target ||
               matches.contains(e.source) || matches.contains(e.target);
    };
    QList<int> top;
    for (int i = 0; i < paths.size(); ++i) {
        if (stageLinks.contains(i))
            continue;
        if (!paths[i].boundingRect().adjusted(-5, -5, 5, 5).intersects(visible))
            continue;
        if (bright(i))
            top << i;
        else
            drawCable(i, false);
    }
    for (auto i : top)
        drawCable(i, true);
    if (!socketGuide.isNull()) {
        p.setPen(QPen(t.accent, 1.5, Qt::DashLine));
        p.drawLine(socketGuide);
    }
    // Keep the dragged cards and their rack arrows above any obstruction.
    auto drawLayer = [&](bool dragging) {
        for (const auto &c : std::as_const(layout.cards))
            if (dragStarts.contains(c.key) == dragging && c.rect.intersects(visible))
                drawCard(p, c);
        for (int i : std::as_const(stageLinks)) {
            const auto &edge = layout.cables.at(i);
            if (movingRows.contains(edge.source) != dragging)
                continue;
            const bool hot = bright(i);
            const auto mid = paths[i].pointAtPercent(.5);
            p.setPen(QPen(hot ? text : blend(subtle, t.accent, .5), hot ? 2.6 : 1.6, Qt::SolidLine,
                          Qt::RoundCap));
            p.setOpacity(edge == moving ? .2 : 1);
            p.drawPath(paths[i]);
            for (double dx : {-3.5, 3.5})
                p.drawLine(mid + QPointF(dx, -2), mid + QPointF(0, 1.5));
            p.setOpacity(1);
        }
    };
    drawLayer(false);
    if (drag == Drag::Card)
        drawLayer(true);
    if (!socketGuide.isNull()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(blend(t.accent, text, .3), 2));
        for (auto point : {socketGuide.p1(), socketGuide.p2()})
            p.drawEllipse(point, 7, 7);
    }
    if (drag == Drag::Patch && rows.contains(held)) {
        auto target = rowAt(pointer, true);
        bool valid = layout.allowed(held, target);
        auto color = layout.nodes[held].color();
        auto end = valid ? anchor(target, true) : pointer;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(color, 2.6, valid ? Qt::SolidLine : Qt::DashLine, Qt::RoundCap));
        p.drawPath(simplePath(anchor(held, false), end));
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawEllipse(end, 5, 5);
    }
}
QString Canvas::rowAt(QPointF point, bool inputOnly) const {
    for (auto c = layout.cards.crbegin(); c != layout.cards.crend(); ++c) {
        if (c->rack != Rack::None && !inputOnly) {
            if (c->rect.contains(point) && std::abs(point.x() - Card::stage(c->rect).x()) < 10 &&
                stageLinks.contains(cableAt(point)))
                return {};
        }
        for (int i = 0; i < c->rows.size(); ++i) {
            auto id = c->rows[i];
            if (c->row(i).adjusted(-9, -1, 9, 1).contains(point) &&
                (!inputOnly || layout.nodes[id].input))
                return id;
        }
    }
    return {};
}
int Canvas::cableAt(QPointF point) const {
    QPainterPathStroker stroker;
    stroker.setWidth(std::clamp(11. / scale, 7., 19.));
    int hit = -1;
    // Prefer the closest cable even if the generous hit areas overlap.
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = paths.size() - 1; i >= 0; --i) {
            if (layout.cables[i].type == Link::Internal ||
                !paths[i].boundingRect().adjusted(-10, -10, 10, 10).contains(point))
                continue;
            if (stroker.createStroke(paths[i]).contains(point)) {
                if (pass || layout.cables[i] == selected)
                    return i;
                if (hit < 0)
                    hit = i;
            }
        }
        if (hit < 0)
            break;
        stroker.setWidth(4.);
    }
    return hit;
}
void Canvas::updateHint() {
    const QString from = selected.source, to = selected.target;
    QString label;
    if (busy)
        label = "Applying route…";
    else if (drag == Drag::Patch)
        label = "Drop on an input to " + QString(moving.source.isEmpty() ? "connect" : "move") +
                "   ·   Esc to cancel";
    else if (dropBlocked)
        label = "No room here    ·    Move clear of other nodes    ·    Esc to cancel";
    else if (draggingColumn)
        label = "Move column    ·    Hold Shift for free placement    ·    Esc to cancel";
    else if (exchangeIndex >= 0)
        label = "Release to exchange bus positions    ·    Esc to cancel";
    else if (!selectedCards.isEmpty()) {
        label = selectedCards.size() == 1 ? "1 node selected"
                                          : QString("%1 nodes selected").arg(selectedCards.size());
        label += drag == Drag::Card
                     ? "    ·    Shift for free placement    ·    Esc to cancel"
                     : "    ·    Drag to move    ·    Ctrl+click to toggle    ·    Esc to clear";
    } else if (drag == Drag::Card)
        label = "Move node    ·    Hold Shift for free placement    ·    Esc to cancel";
    else if (!from.isEmpty()) {
        auto a = layout.nodes.value(from);
        label = layout.describe(selected);
        if (a.glyph == Glyph::Mic && a.raw != "voice_out" && layout.nodes.value(to).raw != "voice_in")
            label += "    ·    Raw microphone bypasses Voice Mic mute";
    } else if (activeBus >= 0 && activeBus < layout.buses.size()) {
        const auto name = layout.nodes.value(layout.buses[activeBus]).name;
        QStringList labels;
        for (const auto &c : std::as_const(layout.cables))
            if (c.type == Link::Send && c.bus == activeBus)
                labels << layout.nodes.value(c.target).name;
        label = name + "   →   " + (labels.isEmpty() ? "No active sends" : labels.join(" + "));
    } else if (!query.isEmpty())
        label = matches.isEmpty() ? "No matching nodes"
                                  : QString("%1 matches    ·    Enter to locate").arg(matches.size());
    else
        label = "Select a bus or connection";
    const int displayed = pinnedBus >= 0 ? pinnedBus : activeBus;
    summary->sync(layout, displayed, pinnedBus >= 0, selected, busy);
    // Selecting a send can reveal the footer on mouse-down. Keep the switch
    // under the pointer until release, then make room for the route details.
    if (autoFit && drag == Drag::None && !QApplication::mouseButtons() &&
        fittedWithFooter != (!summary->isHidden() && summaryRect().isEmpty()))
        fit();
    else
        placeSummary();
    const auto accent = dropBlocked                ? amber
                        : !selectedCards.isEmpty() ? mixerTheme().accent
                        : activeBus >= 0 ? layout.nodes.value(layout.buses.value(activeBus)).color()
                                         : QColor{};
    emit hintChanged(label, !from.isEmpty() && !busy && drag == Drag::None, accent);
}
void Canvas::select(Cable cable, int bus) {
    selectedCards.clear();
    selected = cable;
    activeBus = bus;
    if (!cable.source.isEmpty()) {
        const auto a = layout.nodes.value(cable.source);
        activeBus = a.bus >= 0 ? a.bus : layout.nodes.value(cable.target).bus;
    }
    updateHint();
    update();
}
void Canvas::cancel() {
    const bool keepSelection = drag == Drag::Card && !selectedCards.isEmpty();
    if (drag == Drag::Card)
        finishCardDrag(false);
    drag = Drag::None;
    snapTarget.clear();
    socketGuide = {};
    held.clear();
    moving = {};
    unsetCursor();
    if (keepSelection) {
        updateHint();
        update();
    } else
        select({});
}
void Canvas::setBusy(bool v) {
    busy = v;
    if (v)
        cancel();
    updateHint();
}
void Canvas::disconnectSelection() {
    if (busy || drag != Drag::None || selected.type == Link::Internal ||
        !layout.cables.contains(selected))
        return;
    auto old = selected;
    select({}, activeBus);
    emit edit({}, old);
}
void Canvas::savePosition(const Card &card, QSettings &settings) const {
    settings.setValue(graphPositions + card.key, card.rect.topLeft());
    const int home = sectionAt(original, origins.value(card.key).y());
    if (home)
        settings.setValue(laneOffsets + card.key, laneOffset(layout, home, card.rect));
    // Preserve offsets for older panels reading the same settings.
    settings.setValue(positions + card.key, card.rect.topLeft() - origins.value(card.key));
}

std::optional<Card> Canvas::alignedInput(const Cable &edge) const {
    if (busy || !layout.cables.contains(edge) || edge.type == Link::Internal)
        return {};
    const auto out = anchor(edge.source, false), in = anchor(edge.target, true);
    if (in.x() <= out.x() || qFuzzyCompare(in.y(), out.y()))
        return {};
    for (const auto &card : layout.cards) {
        if (!card.rows.contains(edge.target) || card.rows.contains(edge.source))
            continue;
        auto aligned = card;
        aligned.rect.translate(0, out.y() - in.y());
        if (!occupied(aligned))
            return aligned;
    }
    return {};
}

void Canvas::mousePressEvent(QMouseEvent *e) {
    setFocus();
    if (drag != Drag::None)
        return;
    pressedBadge.reset();
    pointer = world(e->position());
    press = e->position();
    const bool toggle = e->button() == Qt::LeftButton && e->modifiers().testFlag(Qt::ControlModifier);
    // Ctrl selects whole cards, including send switches and rack rows, without
    // arming a cable edit or toggling a mixer control.
    if (toggle && !busy) {
        for (const auto &card : std::as_const(layout.cards))
            if (card.rect.adjusted(-5, 0, 5, 0).contains(pointer)) {
                beginCardDrag(card, true);
                return;
            }
    }
    if (!busy && !toggle && e->button() == Qt::LeftButton) {
        if (const auto *card = columnAt(pointer)) {
            selectedCards.clear();
            beginCardDrag(*card, false, true);
            return;
        }
    }
    // The rack title is a drag handle, never a shortcut to edit the first stage.
    for (const auto &card : std::as_const(layout.cards))
        if (card.heading().contains(pointer) && e->button() != Qt::MiddleButton) {
            if (!busy && e->button() == Qt::LeftButton) {
                if (!selectedCards.contains(card.key))
                    select({});
                beginCardDrag(card, false);
            }
            return;
        }
    auto id = rowAt(pointer);
    int hit = id.isEmpty() ? cableAt(pointer) : -1;
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && id.isEmpty() && hit < 0)) {
        drag = Drag::Pan;
        start = offset;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (busy)
        return;
    if (e->button() == Qt::RightButton) {
        QMenu menu(this);
        const auto node = layout.nodes.value(id);
        auto *rename = node.nameKey.isEmpty() ? nullptr : menu.addAction("Rename…");
        auto *reset = rename && QSettings("LocalAudio", "Nodes").contains(node.nameKey)
                          ? menu.addAction("Reset name") : nullptr;
        const bool participant = !node.participantId.isEmpty();
        const bool grouped = participant ? participantsGrouped() : applicationsGrouped();
        auto *group = node.applicationKey.isEmpty() ? nullptr : menu.addAction(
            participant ? (grouped ? "Ungroup participants" : "Group participants")
                        : (grouped ? "Ungroup applications" : "Group applications"));
        auto *hide = node.hideKey.isEmpty() ? nullptr : menu.addAction("Hide");
        // Show every cable of a shared socket, including overlapping paths.
        QMap<QAction *, Cable> choices;
        for (int i = 0; i < layout.cables.size(); ++i) {
            const auto &c = layout.cables[i];
            if (c.type == Link::Internal || (i != hit && c.target != id && c.source != id))
                continue;
            auto label = layout.describe(c);
            choices.insert(menu.addAction("Disconnect  " + label.replace("&", "&&")), c);
        }
        if (menu.isEmpty())
            return;
        // A specific cable or a single incoming connection identifies the
        // output to match, even when the input row also has outgoing cables.
        QList<Cable> inputs;
        for (const auto &edge : std::as_const(choices))
            if (hit >= 0 || edge.target == id)
                inputs << edge;
        QAction *align = nullptr;
        if (inputs.size() == 1 && alignedInput(inputs.first())) {
            auto *first = menu.actions().first();
            align = new QAction("Align input to output", &menu);
            menu.insertAction(first, align);
            menu.insertSeparator(first);
        }
        if (choices.size() == 1)
            select(choices.first());
        connect(&menu, &QMenu::hovered, this, [&](QAction *action) {
            if (layout.cables.contains(choices.value(action)))
                select(choices.value(action));
        });
        auto choice = menu.exec(e->globalPosition().toPoint());
        if (rename && choice == rename) {
            renameNode(node, false);
        } else if (reset && choice == reset) {
            renameNode(node, true);
        } else if (group && choice == group) {
            // The graph may have changed while the menu was open. A layout
            // preference must never be interpreted as a cable operation.
            if (!busy && rows.contains(id) && layout.nodes.value(id).applicationKey == node.applicationKey) {
                select({});
                if (participant) setParticipantsGrouped(!grouped);
                else setApplicationsGrouped(!grouped);
                emit visibilityChanged();
            }
        } else if (hide && choice == hide) {
            if (!busy && rows.contains(id) && layout.nodes.value(id).hideKey == node.hideKey) {
                hideNode(node.hideKey);
                emit visibilityChanged();
            }
        } else if (align && choice == align) {
            // Re-evaluate against the current graph after the menu's event loop.
            if (const auto aligned = alignedInput(inputs.first())) {
                for (auto &card : layout.cards)
                    if (card.key == aligned->key) {
                        card.rect = aligned->rect;
                        QSettings settings("LocalAudio", "Nodes");
                        savePosition(card, settings);
                        updatePaths();
                        select({});
                        break;
                    }
            }
        } else if (choice && layout.cables.contains(choices.value(choice))) {
            select(choices.value(choice));
            disconnectSelection();
        }
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    if (hit >= 0) {
        moving = layout.cables[hit];
        select(moving);
        held = moving.source;
        drag = Drag::Patch;
    } else if (!id.isEmpty()) {
        auto n = layout.nodes[id];
        if (n.output && QLineF(pointer, anchor(id, false)).length() <= 13) {
            select({}, n.bus);
            held = id;
            drag = Drag::Patch;
        } else if (n.input && QLineF(pointer, anchor(id, true)).length() <= 12) {
            select({}, n.bus);
            for (const auto &edge : std::as_const(layout.cables))
                if (edge.target == id && edge.type != Link::Internal) {
                    if (!moving.source.isEmpty()) {
                        moving = {};
                        return;
                    }
                    moving = edge;
                }
            if (moving.source.isEmpty())
                return;
            select(moving);
            held = moving.source;
            drag = Drag::Patch;
        } else if (voiceSwitchAt(n, pointer) ||
                   (n.send() && Card::switchRect(rows[id]).adjusted(-4, -4, 4, 4).contains(pointer))) {
            select({}, n.bus);
            drag = Drag::Switch;
            held = id;
        } else {
            for (const auto &card : std::as_const(layout.cards)) {
                if (!card.rows.contains(id))
                    continue;
                if (!selectedCards.contains(card.key)) {
                    select({}, n.bus);
                    if (n.send()) {
                        const auto edge = layout.connection(id, layout.slotsById[n.slot]);
                        if (layout.cables.contains(edge))
                            select(edge);
                    }
                }
                if (!e->modifiers()) {
                    pressedBadge = voiceBadgeAt(n, pointer);
                    badgeCaller = n.participantId;
                }
                beginCardDrag(card, false);
                return;
            }
        }
    }
    if (drag != Drag::None && drag != Drag::Switch)
        setCursor(Qt::ClosedHandCursor);
    updateHint();
}

const Card *Canvas::columnAt(QPointF point) const {
    for (int i = 0; i < layout.headers.size(); ++i) {
        auto title = layout.headers.at(i);
        title.setWidth(titleWidth);
        if (title.contains(point))
            for (const auto &card : layout.cards)
                if (card.column == i)
                    return &card;
    }
    return nullptr;
}

void Canvas::beginCardDrag(const Card &card, bool toggle, bool column) {
    draggingColumn = column;
    // Defer deselection until release so a drag with Ctrl still held moves
    // the whole selection, including the card under the pointer.
    removeOnClick = toggle && selectedCards.contains(card.key);
    if (toggle) {
        selectedCards.insert(card.key);
        selected = {};
        activeBus = -1;
    }
    held = card.key;
    start = card.rect.topLeft();
    for (const auto &member : std::as_const(layout.cards)) {
        if (column ? member.column != card.column
                   : member.key != held && !selectedCards.contains(member.key))
            continue;
        dragStarts.insert(member.key, member.rect.topLeft());
        for (const auto &row : member.rows)
            movingRows.insert(row);
    }
    drag = Drag::Card;
    setCursor(Qt::ClosedHandCursor);
    updateHint();
    update();
}

void Canvas::finishCardDrag(bool commit) {
    // Commit every position together or return the whole group to its start.
    if (exchangeIndex >= 0) {
        dragStarts.insert(layout.cards.at(exchangeIndex).key, exchangeStart);
        exchangeIndex = -1;
    }
    QSettings settings("LocalAudio", "Nodes");
    bool restored = false;
    for (auto &card : layout.cards) {
        const auto origin = dragStarts.constFind(card.key);
        if (origin == dragStarts.cend() || card.rect.topLeft() == origin.value())
            continue;
        if (commit)
            savePosition(card, settings);
        else {
            card.rect.moveTopLeft(origin.value());
            restored = true;
        }
    }
    if (restored)
        updatePaths();
    else if (commit)
        revealHeaders();
    draggingColumn = false;
    dragStarts.clear();
    movingRows.clear();
    removeOnClick = false;
    dropBlocked = false;
}

int Canvas::gridSpacing() const {
    return gridPitch * std::max(1, int(.85 / scale));
}

QPointF Canvas::snapPosition(const Card &card, QPointF desired) {
    const double grid = gridUnit;
    const QPointF onGrid(std::round(desired.x() / grid) * grid, std::round(desired.y() / grid) * grid);
    auto result = onGrid;
    auto freeRect = card.rect;
    freeRect.moveTopLeft(desired);
    const auto previous = snapTarget;
    snapTarget.clear();
    const double tolerance = std::min(22., 10. / scale);
    double best = std::numeric_limits<double>::infinity();
    const bool singleBus = dragStarts.size() == 1 && layout.nodes.value(card.rows.value(0)).isBus();
    for (qsizetype i = 0; i < layout.cards.size(); ++i) {
        auto &other = layout.cards[i];
        if (dragStarts.contains(other.key))
            continue;
        // Only exchange equal bus footprints on a deliberate centre drop.
        // The send controls and all cable endpoints stay on their own cards.
        const auto &r = other.rect;
        const auto d = freeRect.center() - r.center();
        if (singleBus && r.size() == freeRect.size() && std::abs(d.x()) <= r.width() / 4 &&
            std::abs(d.y()) <= r.height() / 4 && layout.nodes.value(other.rows.value(0)).isBus()) {
            exchangeIndex = i;
            exchangeStart = r.topLeft();
            other.rect.moveTopLeft(start);
            snapTarget.clear();
            return exchangeStart;
        }
        // Measure from the unsnapped pointer every time. A slightly wider
        // release threshold keeps a locked edge steady against small movements.
        const bool locked = previous == other.key;
        const double radius = locked ? std::min(28., 17. / scale) : tolerance;
        const double dx = std::abs(d.x()) - (freeRect.width() + r.width()) / 2;
        const double dy = std::abs(d.y()) - (freeRect.height() + r.height()) / 2;
        const bool beside = dx > dy;
        const double gap = std::max(dx, dy);
        // Leave a second grid interval for sockets on facing left/right edges.
        const double padding = beside ? 2 * gridPitch : gridPitch;
        if (std::min(dx, dy) > -8 || gap < -radius || gap > padding + radius)
            continue;

        // Align the nearest matching edges or centres.
        // Sliding farther along an edge still follows the visible grid.
        auto candidate = card;
        auto &box = candidate.rect;
        box.moveTopLeft(onGrid);
        const double center = beside ? d.y() : d.x();
        const double halfDiff = beside ? (box.height() - r.height()) / 2 : (box.width() - r.width()) / 2;
        double delta = center;
        for (double adjustment : {center - halfDiff, center + halfDiff})
            if (std::abs(adjustment) < std::abs(delta))
                delta = adjustment;
        if (beside) {
            if (d.x() < 0)
                box.moveRight(r.left() - padding);
            else
                box.moveLeft(r.right() + padding);
            if (std::abs(delta) <= tolerance)
                box.moveTop(desired.y() - delta);
        } else {
            if (d.y() < 0)
                box.moveBottom(r.top() - padding);
            else
                box.moveTop(r.bottom() + padding);
            if (std::abs(delta) <= tolerance)
                box.moveLeft(desired.x() - delta);
        }
        const double score =
            std::abs(gap - padding) + std::min(std::abs(delta), tolerance) - (locked ? radius : 0.);
        if (score < best && canMoveTo(box.topLeft())) {
            best = score;
            snapTarget = other.key;
            result = box.topLeft();
        }
    }
    return snapSockets(card, desired, result);
}

QPointF Canvas::snapSockets(const Card &card, QPointF desired, QPointF placement) {
    // Port height is independent of horizontal padding. Measure from the
    // pointer, not from a grid-rounded point or a previous drag frame.
    const double x = std::abs(desired.x() - start.x()) * scale < 3 ? start.x() : placement.x();
    const auto translation = QPointF(x, desired.y()) - card.rect.topLeft();
    const double tolerance = std::min(12., 8. / scale);
    double best = std::numeric_limits<double>::infinity();
    QPointF result = placement;
    auto consider = [&](const QString &from, const QString &to, bool movingOutput, bool connected) {
        auto a = anchor(from, false), b = anchor(to, true);
        auto &movingPort = movingOutput ? a : b;
        movingPort += translation;
        const double gap = b.x() - a.x();
        const double dy = (movingOutput ? b.y() : a.y()) - movingPort.y();
        if (gap < 0 || (!connected && gap > 8 * gridPitch) || std::abs(dy) > tolerance)
            return;
        // Prefer the closest height, then the nearer of two competing ports.
        const double score = std::abs(dy) + std::min(1., gap / 500.);
        if (score >= best)
            return;
        const QPointF candidate(x, desired.y() + dy);
        if (!canMoveTo(candidate))
            return;
        best = score;
        result = candidate;
        movingPort.ry() += dy;
        socketGuide = {a, b};
    };
    for (const auto &edge : std::as_const(layout.cables)) {
        const bool output = card.rows.contains(edge.source);
        if (edge.type != Link::Internal && output != card.rows.contains(edge.target) &&
            !movingRows.contains(output ? edge.target : edge.source))
            consider(edge.source, edge.target, output, true);
    }
    if (!socketGuide.isNull())
        return result;

    // Before patching, also allow nearby compatible sockets to line up.
    for (const auto &other : std::as_const(layout.cards)) {
        if (dragStarts.contains(other.key))
            continue;
        const bool output = x + card.rect.width() <= other.rect.left();
        const double gap = output ? other.rect.left() - x - card.rect.width() : x - other.rect.right();
        if (gap < 0 || gap > 8 * gridPitch)
            continue;
        const auto &left = output ? card : other;
        const auto &right = output ? other : card;
        for (const auto &from : left.rows)
            for (const auto &to : right.rows)
                if (layout.nodes.value(from).output && layout.nodes.value(to).input &&
                    layout.allowed(from, to))
                    consider(from, to, output, false);
    }
    return result;
}

void Canvas::moveCard(const QMouseEvent *event) {
    const auto delta = event->position() - press;
    const bool tap = delta.manhattanLength() < 4;
    if (!tap)
        pressedBadge.reset();
    // Re-evaluate against the real positions on every move and release, even
    // when the user only changed Shift while hovering over a bus.
    const auto previousExchange = exchangeIndex;
    if (exchangeIndex >= 0) {
        layout.cards[exchangeIndex].rect.moveTopLeft(exchangeStart);
        exchangeIndex = -1;
    }
    for (auto &card : layout.cards) {
        if (card.key != held)
            continue;
        socketGuide = {};
        const bool free = event->modifiers().testFlag(Qt::ShiftModifier);
        auto desired = start + delta / scale;
        if (tap || free)
            snapTarget.clear();
        if (draggingColumn) {
            auto dx = tap ? 0. : delta.x() / scale;
            if (!free)
                dx = std::round(dx / gridUnit) * gridUnit;
            desired = start + QPointF(dx, 0);
        } else if (tap) {
            // A one-pixel nudge toward an almost straight cable is enough.
            // A click or horizontal jitter still leaves the card untouched.
            auto nudge = start;
            if (!free && selectedCards.isEmpty() && !qFuzzyIsNull(delta.y()))
                nudge = snapSockets(card, desired, start);
            const auto distance = (nudge.y() - start.y()) * scale;
            if (distance * delta.y() > 0 && std::abs(distance) < 4)
                desired = nudge;
            else {
                desired = start;
                socketGuide = {};
            }
        } else if (!free)
            desired = snapPosition(card, desired);
        if (card.rect.topLeft() != desired || previousExchange != exchangeIndex) {
            const auto translation = desired - start;
            for (auto &member : layout.cards) {
                const auto origin = dragStarts.constFind(member.key);
                if (origin != dragStarts.cend())
                    member.rect.moveTopLeft(origin.value() + translation);
            }
            updatePaths();
            const bool blocked = !canMoveTo(desired);
            if (dropBlocked != blocked || previousExchange != exchangeIndex) {
                dropBlocked = blocked;
                updateHint();
            } else if (!compact && !summary->isHidden())
                placeSummary();
        }
        break;
    }
    update();
}

void Canvas::mouseMoveEvent(QMouseEvent *e) {
    auto point = e->position();
    pointer = world(point);
    auto delta = point - press;
    if (drag == Drag::Pan) {
        autoFit = false;
        offset = start + delta;
        placeSummary();
        update();
        return;
    }
    if (drag == Drag::Card) {
        moveCard(e);
        return;
    }
    auto id = rowAt(pointer);
    auto link = id.isEmpty() ? cableAt(pointer) : -1;
    if (drag == Drag::Patch) {
        hover = id;
        hoverCable = -1;
        setCursor(id.isEmpty()               ? Qt::CrossCursor
                  : layout.allowed(held, id) ? Qt::DragCopyCursor
                                             : Qt::ForbiddenCursor);
        update();
        return;
    }
    if (id != hover || link != hoverCable) {
        hover = id;
        hoverCable = link;
        update();
    }
    if (!busy && columnAt(pointer))
        setCursor(Qt::SizeHorCursor);
    else if (link >= 0)
        setCursor(Qt::PointingHandCursor);
    else if (id.isEmpty())
        unsetCursor();
    else if (layout.nodes[id].output && QLineF(pointer, anchor(id, false)).length() <= 13)
        setCursor(Qt::CrossCursor);
    else
        setCursor(layout.nodes[id].send() || voiceSwitchAt(layout.nodes[id], pointer) ||
                          voiceBadgeAt(layout.nodes[id], pointer)
                      ? Qt::PointingHandCursor : Qt::OpenHandCursor);
}
void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    const auto previous = drag;
    if (previous == Drag::Card && e->button() != Qt::LeftButton)
        return;
    const auto source = held;
    auto old = moving;
    if (previous == Drag::Card)
        moveCard(e);
    snapTarget.clear();
    socketGuide = {};
    held.clear();
    moving = {};
    drag = Drag::None;
    unsetCursor();
    pointer = world(e->position());
    const bool tap = (press - e->position()).manhattanLength() < 4;
    if (previous == Drag::Pan && tap && e->button() == Qt::LeftButton)
        select({});
    if (previous == Drag::Card) {
        if (removeOnClick && tap)
            selectedCards.remove(source);
        finishCardDrag(!dropBlocked && !pressedBadge);
        if (pressedBadge) {
            const auto row = layout.nodes.value(rowAt(pointer));
            if (row.participantId == badgeCaller && voiceBadgeAt(row, pointer) == pressedBadge)
                emit openCaller(row.participantId, *pressedBadge);
        }
    } else if (previous == Drag::Switch && tap && source == rowAt(pointer)) {
        const auto row = layout.nodes.value(source);
        if (voiceSwitchAt(row, pointer)) {
            emit muteCaller(row.participantId, !voices.value(row.participantId).muted);
            refreshVoices();
        } else if (row.send()) {
            auto edge = layout.connection(source, layout.slotsById[row.slot]);
            if (layout.cables.contains(edge))
                emit edit({}, edge);
            else
                emit edit(edge, {});
        }
    } else if (previous == Drag::Patch && !tap) {
        auto target = rowAt(pointer, true);
        if (layout.allowed(source, target)) {
            auto edge = layout.connection(source, target);
            if (!(edge == old) && (old.source.isEmpty() || edge.type == old.type)) {
                select({}, edge.bus);
                if (!layout.cables.contains(edge))
                    emit edit(edge, old);
            }
        }
    }
    updateHint();
    update();
}
void Canvas::wheelEvent(QWheelEvent *e) {
    if (e->modifiers() & Qt::ControlModifier)
        zoom(std::pow(1.12, e->angleDelta().y() / 120.), e->position());
    else {
        autoFit = false;
        auto delta = e->pixelDelta().isNull() ? e->angleDelta() / 2 : e->pixelDelta();
        offset += e->modifiers() & Qt::ShiftModifier ? QPoint(delta.y(), delta.x()) : delta;
        placeSummary();
        update();
    }
    e->accept();
}
void Canvas::leaveEvent(QEvent *) {
    hover.clear();
    hoverCable = -1;
    update();
}
void Canvas::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape)
        cancel();
    else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace)
        disconnectSelection();
    else if (e->key() == Qt::Key_F || e->key() == Qt::Key_0)
        fit();
    else if (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal)
        zoom(1.15, rect().center());
    else if (e->key() == Qt::Key_Minus)
        zoom(1 / 1.15, rect().center());
    else
        QWidget::keyPressEvent(e);
}
bool Canvas::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        auto event = static_cast<QHelpEvent *>(e);
        auto point = world(event->pos());
        auto id = rowAt(point);
        QString label;
        if (!id.isEmpty()) {
            auto &n = layout.nodes[id];
            label = n.caption();
            if (!n.participantId.isEmpty()) {
                label = participantTip(n, layout);
                if (voiceSwitchAt(n, point))
                    label += voices.value(n.participantId).muted ? "\nUnmute in Audio Matrix" : "\nMute in Audio Matrix";
                else if (const auto section = voiceBadgeAt(n, point))
                    label += *section == CallerSection::Equalizer ? "\nOpen equalizer"
                             : *section == CallerSection::Plugins ? "\nOpen plugins" : "\nOpen voice effects";
                else if (n.participantManaged)
                    label += "\nStereo input before effects";
            } else if (n.memberCount > 1) {
                label += "\n" + n.raw + QString("\n%1 playback streams share this output."
                                        "\nCable changes apply to all %1 streams.").arg(n.memberCount);
            } else if (n.raw == "voice_out") {
                const bool effects = std::any_of(layout.cables.cbegin(), layout.cables.cend(), [&](const Cable &c) {
                    return c.target == id && c.type == Link::Internal && layout.nodes.value(c.source).rack == Rack::Input;
                });
                label += effects ? "\nAutomatic input from EasyEffects Output level"
                                 : "\nAutomatic input from Mic processing";
                label += "\nThe input cable switches automatically and is read-only.";
            } else if (n.isBus() && QLineF(point, anchor(id, false)).length() <= 13)
                label += "  ·  Drag the monitor to a recorder";
            else if (n.send()) {
                if (QLineF(point, anchor(id, false)).length() <= 13)
                    label += "  ·  Drag to an output";
                else if (Card::switchRect(rows[id]).adjusted(-4, -4, 4, 4).contains(point))
                    label += connected(n) ? "  ·  Disable send" : "  ·  Enable send";
                else if (connected(n))
                    label += "  ·  Select connection";
            } else if (n.glyph == Glyph::Mic)
                label += "  ·  Raw input bypasses Voice Mic processing and mute";
            else if (n.raw != n.name && !n.raw.isEmpty())
                label += "\n" + n.raw;
            const auto source = original.nodes.value(id).name;
            if (source != n.name && (!n.participantId.isEmpty() || source != n.raw))
                label += "\nOriginal name  ·  " + source;
        } else if (!busy && columnAt(point)) {
            label = "Drag to move this column horizontally";
        } else if (int i = cableAt(point); i >= 0) {
            label = layout.describe(layout.cables[i]);
        }
        if (label.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(event->globalPos(),
                               "<qt>" + label.toHtmlEscaped().replace("\n", "<br>") + "</qt>", this);
        return true;
    }
    return QWidget::event(e);
}
void Canvas::search(const QString &value) {
    query = value.trimmed();
    match = -1;
    updateSearch();
    select({});
}
void Canvas::updateSearch() {
    matches.clear();
    if (query.isEmpty())
        return;
    for (const auto &card : std::as_const(layout.cards))
        for (const auto &id : card.rows) {
            const auto &n = layout.nodes[id];
            auto label = n.send() ? layout.describe({id, layout.slotsById[n.slot]}) : n.caption();
            if (!n.participantId.isEmpty())
                label += " Fluxer " + n.participantId + " " + n.participantStream;
            if (label.replace("→", " ").simplified().contains(query, Qt::CaseInsensitive) ||
                original.nodes.value(id).name.contains(query, Qt::CaseInsensitive) ||
                n.raw.contains(query, Qt::CaseInsensitive))
                matches << id;
        }
}
void Canvas::nextMatch() {
    if (matches.isEmpty())
        return;
    match = (match + 1) % matches.size();
    autoFit = false;
    setScale(std::max(1., scale));
    offset = QPointF(rect().center()) - rows[matches[match]].center() * scale;
    placeSummary();
    update();
}
} // namespace Nodes
