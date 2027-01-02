#include "mic_insert.h"
#include "mic_path.h"
#include "common.h"
#include "../voice/mic_route.h"
#include <QLibrary>
#include <QDebug>
#include <QFileInfo>
#include <pipewire/pipewire.h>
#include <spa/param/props.h>
#include <spa/pod/iter.h>
#include <cstring>

namespace Matrix {
// Derive both halves in memory, including for existing installed matrix.conf
// files. The physical input and all mic:* controls stay on voice_in.
QJsonObject MicInsert::processed(QJsonObject voice) {
    auto graph = voice["filter.graph"].toObject();
    graph.remove("playback.volumes");
    voice["filter.graph"] = graph;
    voice["node.description"] = "Audio Matrix Processed Mic";
    voice["media.name"] = "Audio Matrix Processed Mic";
    voice["playback.props"] = QJsonObject{
        {"node.name", "matrix_mic_processed"}, {"node.link-group", "voice"},
        {"node.description", "Audio Matrix Processed Mic"}, {"media.class", "Audio/Source/Virtual"},
        {"node.virtual", true}, {"node.autoconnect", false}, {"node.linger", true},
        {"priority.session", -1000}, {"wireplumber.is-virtual", true},
        {"adapter.auto-port-config", QJsonObject{{"mode", "dsp"}, {"position", "preserve"}}}};
    return voice;
}

QJsonObject MicInsert::output(const QJsonObject &voice) {
    auto playback = voice["playback.props"].toObject();
    playback["node.link-group"] = "matrix_mic_output";
    playback["audio.position"] = QJsonArray{"MONO"};
    playback["audio.channels"] = 1;
    QJsonObject capture{{"node.name", "matrix_mic_return"}, {"node.link-group", "matrix_mic_output"},
                        {"audio.position", QJsonArray{"AUX0", "AUX1", "AUX2"}}, {"audio.channels", 3},
                        {"node.passive", true}, {"node.autoconnect", false}, {"node.linger", true},
                        {"stream.dont-remix", true}, {"adapter.auto-port-config",
                            QJsonObject{{"mode", "dsp"}, {"position", "preserve"}}}};
    const QJsonObject filter{{"type", "ladspa"}, {"name", "final"}, {"plugin", "voice"},
                             {"label", "audio_matrix_mic_output"}};
    const QJsonObject graph{{"nodes", QJsonArray{filter}},
                            {"inputs", QJsonArray{"final:direct", "final:left", "final:right"}},
                            {"outputs", QJsonArray{"final:out"}},
                            {"playback.volumes", QJsonArray{QJsonObject{{"control", "final:volume"}}}}};
    return {{"node.description", "Voice Mic"}, {"media.name", "Voice Mic"}, {"audio.rate", 48000},
            {"filter.graph", graph}, {"capture.props", capture}, {"playback.props", playback}};
}

// All graph state lives on the PipeWire loop. Only the selected route crosses
// into the audio callback. No link churn or polling on a normal mic block.
struct MicInsert::Impl : MicPath {
    struct Link {
        pw_link *proxy = nullptr;
        spa_hook hook{};
        ~Link() {
            if (proxy) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy));
        }
    };
    struct Cable {
        uint32_t out = PW_ID_ANY, in = PW_ID_ANY;
        pw_proxy *proxy = nullptr;
        void clear() {
            if (proxy) pw_proxy_destroy(proxy);
            proxy = nullptr;
        }
        ~Cable() { clear(); }
    };
    // Virtual source monitor ports can carry samples even when the source is
    // muted. Observe the actual source controls, including while it is idle.
    struct Mute {
        pw_node *proxy = nullptr;
        spa_hook listener{};
        uint32_t id = PW_ID_ANY;
        void watch(pw_registry *registry, uint32_t node, std::atomic<bool> &flag) {
            if (node == id) return;
            if (proxy) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy));
            proxy = nullptr;
            id = node;
            flag = false;
            if (id == PW_ID_ANY) return;
            proxy = static_cast<pw_node *>(pw_registry_bind(registry, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
            if (!proxy) return;
            static const auto events = [] {
                pw_node_events e{};
                e.version = PW_VERSION_NODE_EVENTS;
                e.param = [](void *data, int, uint32_t type, uint32_t, uint32_t, const spa_pod *param) {
                    if (!param || type != SPA_PARAM_Props) return;
                    bool mute;
                    const auto *p = spa_pod_find_prop(param, nullptr, SPA_PROP_mute);
                    if (p && spa_pod_get_bool(&p->value, &mute) >= 0)
                        *static_cast<std::atomic<bool> *>(data) = mute;
                };
                return e;
            }();
            pw_node_add_listener(proxy, &listener, &events, &flag);
            uint32_t params[] = {SPA_PARAM_Props};
            pw_node_subscribe_params(proxy, params, 1);
        }
        ~Mute() {
            if (proxy) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy));
        }
    };
    Mute micMute, effectsMute;
    pw_core *core;
    pw_registry *registry = nullptr;
    spa_hook listener{};
    QLibrary library;
    voice::MicRoute *route = nullptr;
    QHash<uint32_t, std::shared_ptr<Link>> links;
    Cable direct, left, right;

    explicit Impl(pw_core *c) : core(c) {
        for (const auto &dir : qEnvironmentVariable("LADSPA_PATH").split(':', Qt::SkipEmptyParts)) {
            const auto path = QFileInfo(dir + "/voice.so").canonicalFilePath();
            if (path.isEmpty()) continue;
            library.setFileName(path);
            auto get = reinterpret_cast<voice::GetMicRoute>(library.resolve("audio_matrix_mic_v1"));
            if (get) route = get();
            break;
        }
        if (!route) throw Error("Cannot load the Voice Mic output plugin.");
        route->split = true;
        registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
        static const pw_registry_events events{
            PW_VERSION_REGISTRY_EVENTS,
            [](void *self, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props) {
                if (props) static_cast<Impl *>(self)->add(id, type, props);
            },
            [](void *self, uint32_t id) { static_cast<Impl *>(self)->remove(id); }};
        if (!registry || pw_registry_add_listener(registry, &listener, &events, this) < 0)
            throw Error("Cannot watch Voice Mic links.");
    }
    ~Impl() {
        route->effects = false;
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
    }

    void add(uint32_t id, const char *type, const spa_dict *props) {
        const auto get = [&](const char *k) { return QByteArray(spa_dict_lookup(props, k)); };
        if (!std::strcmp(type, PW_TYPE_INTERFACE_Node)) {
            const auto name = get(PW_KEY_NODE_NAME);
            if (name != "matrix_mic_processed" && name != "matrix_mic_return" && name != "voice_out" &&
                name != "easyeffects_source" && !name.startsWith("ee_sie_")) return;
            nodes[id] = {name, get(PW_KEY_CLIENT_ID).toUInt()};
        } else if (!std::strcmp(type, PW_TYPE_INTERFACE_Port)) {
            auto node = get(PW_KEY_NODE_ID).toUInt();
            if (!nodes.contains(node)) return;
            ports[id] = {node, get(PW_KEY_PORT_NAME)};
        } else if (!std::strcmp(type, PW_TYPE_INTERFACE_Link)) {
            auto to = get(PW_KEY_LINK_INPUT_NODE).toUInt();
            if (!nodes.contains(to)) return;
            auto l = std::make_shared<Link>();
            edges[id] = {get(PW_KEY_LINK_OUTPUT_NODE).toUInt(), to,
                         get(PW_KEY_LINK_OUTPUT_PORT).toUInt(), get(PW_KEY_LINK_INPUT_PORT).toUInt()};
            links.insert(id, l);
            static const pw_link_events events{
                PW_VERSION_LINK_EVENTS, [](void *self, const pw_link_info *info) {
                    auto &g = *static_cast<Impl *>(self);
                    if (auto it = g.edges.find(info->id); it != g.edges.end()) {
                        it->active = info->state == PW_LINK_STATE_ACTIVE;
                        g.update();
                    }
                }};
            l->proxy = static_cast<pw_link *>(pw_registry_bind(registry, id, type, PW_VERSION_LINK, 0));
            if (l->proxy) pw_link_add_listener(l->proxy, &l->hook, &events, this);
        } else return;
        update();
    }

    void remove(uint32_t id) {
        if (!nodes.remove(id) && !ports.remove(id) && !links.remove(id)) return;
        const auto removed = edges.take(id);
        for (auto *c : {&direct, &left, &right})
            if (c->proxy && (id == c->out || id == c->in ||
                             (removed.out == c->out && removed.in == c->in)))
                c->clear();
        update();
    }

    bool patch(Cable &c, uint32_t out, uint32_t in) {
        if (c.out != out || c.in != in) c.clear();
        const auto state = connection(out, in);
        if (state != Connection::Absent) return state == Connection::Active;
        if (!c.proxy) {
            c.out = out;
            c.in = in;
            auto *props = pw_properties_new(
                PW_KEY_LINK_OUTPUT_NODE, QByteArray::number(ports.value(out).node).constData(),
                PW_KEY_LINK_OUTPUT_PORT, QByteArray::number(out).constData(),
                PW_KEY_LINK_INPUT_NODE, QByteArray::number(ports.value(in).node).constData(),
                PW_KEY_LINK_INPUT_PORT, QByteArray::number(in).constData(),
                PW_KEY_LINK_PASSIVE, "true", "audio.matrix.mic", "true", nullptr);
            c.proxy = static_cast<pw_proxy *>(pw_core_create_object(
                core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));
            pw_properties_free(props);
        }
        return false;
    }

    void update() {
        const auto mic = find("matrix_mic_processed"), input = find("matrix_mic_return");
        route->direct = patch(direct, port(mic, "capture_MONO"), port(input, "input_AUX0"));
        const auto ee = find("easyeffects_source");
        micMute.watch(registry, find("voice_out"), route->muted);
        effectsMute.watch(registry, ee, route->effectsMuted);
        const auto state = path(mic, ee);
        if (state == Path::Wrong) {
            select(false);
            left.clear();
            right.clear();
            return;
        }
        // EasyEffects can remove its idle filters. Passive return links let
        // an actual Voice Mic consumer wake them before we select the return.
        const bool l = patch(left, port(ee, "capture_FL"), port(input, "input_AUX1"));
        const bool r = patch(right, port(ee, "capture_FR"), port(input, "input_AUX2"));
        select(state == Path::Ready && l && r);
    }
    void select(bool effects) {
        if (route->effects.exchange(effects) != effects)
            qInfo() << "Voice Mic input:" << (effects ? "EasyEffects" : "processed mic");
    }
};

MicInsert::MicInsert(pw_core *core) : impl(std::make_unique<Impl>(core)) {}
MicInsert::~MicInsert() = default;
} // namespace Matrix
