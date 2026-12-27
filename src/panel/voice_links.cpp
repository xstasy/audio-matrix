#include "voice_links.h"

#include <QByteArray>
#include <QHash>
#include <cerrno>
#include <cstring>
#include <pipewire/pipewire.h>
#include <utility>

struct VoiceLinks::Graph {
    pw_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    spa_hook listener{}, coreListener{};
    bool failed = false, dirty = true;
    struct Node {
        bool voice;
        quint64 serial;
    };
    QHash<uint32_t, Node> nodes;
    QHash<uint32_t, QPair<uint32_t, uint32_t>> links;
    QSet<quint64> downstream;

    bool open() {
        if (!(loop = pw_loop_new(nullptr))) return false;
        pw_loop_enter(loop);
        if (!(context = pw_context_new(loop, nullptr, 0))) return false;
        if (!(core = pw_context_connect(context, nullptr, 0))) return false;
        static const auto errors = [] {
            pw_core_events e{};
            e.version = PW_VERSION_CORE_EVENTS;
            e.error = [](void *data, uint32_t id, int, int error, const char *) {
                if (id == PW_ID_CORE && error < 0) static_cast<Graph *>(data)->failed = true;
            };
            return e;
        }();
        if (pw_core_add_listener(core, &coreListener, &errors, this) < 0) return false;
        if (!(registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0))) return false;
        static const auto events = [] {
            pw_registry_events e{};
            e.version = PW_VERSION_REGISTRY_EVENTS;
            e.global = [](void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props) {
                if (!props) return;
                auto &g = *static_cast<Graph *>(data);
                auto get = [&](const char *key) { return QByteArray(spa_dict_lookup(props, key)); };
                if (!std::strcmp(type, PW_TYPE_INTERFACE_Node)) {
                    const auto serial = get(PW_KEY_OBJECT_SERIAL).toULongLong();
                    g.nodes.insert(id, {get(PW_KEY_NODE_NAME) == "voice_out", serial});
                } else if (!std::strcmp(type, PW_TYPE_INTERFACE_Link)) {
                    bool out, in;
                    const auto from = get(PW_KEY_LINK_OUTPUT_NODE).toUInt(&out);
                    const auto to = get(PW_KEY_LINK_INPUT_NODE).toUInt(&in);
                    if (!out || !in) return;
                    g.links.insert(id, {from, to});
                } else return;
                g.dirty = true;
            };
            e.global_remove = [](void *data, uint32_t id) {
                auto &g = *static_cast<Graph *>(data);
                if (g.nodes.remove(id) || g.links.remove(id)) g.dirty = true;
            };
            return e;
        }();
        return pw_registry_add_listener(registry, &listener, &events, this) >= 0;
    }

    ~Graph() {
        if (registry) pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        if (core) pw_core_disconnect(core);
        if (context) pw_context_destroy(context);
        if (loop) {
            pw_loop_leave(loop);
            pw_loop_destroy(loop);
        }
    }

    void rebuild() {
        dirty = false;
        downstream.clear();
        QList<uint32_t> work;
        for (auto it = nodes.cbegin(); it != nodes.cend(); ++it)
            if (it->voice) work.append(it.key());
        if (work.size() != 1) return;
        // Follow output → input through any number of DSP stages. Parallel
        // channel links and feedback paths must visit each node just once.
        QMultiHash<uint32_t, uint32_t> edges;
        for (const auto &link : std::as_const(links)) edges.insert(link.first, link.second);
        QSet<uint32_t> seen{work.first()};
        while (!work.isEmpty()) {
            const auto from = work.takeLast();
            for (auto it = edges.constFind(from); it != edges.cend() && it.key() == from; ++it) {
                const auto to = it.value();
                if (seen.contains(to) || !nodes.contains(to)) continue;
                seen.insert(to);
                work.append(to);
                downstream.insert(nodes.value(to).serial);
            }
        }
    }
};

VoiceLinks::VoiceLinks() = default;
VoiceLinks::~VoiceLinks() = default;

void VoiceLinks::setRecorders(const QSet<quint64> &serials) {
    recorders = serials;
    if (recorders.isEmpty()) {
        graph.reset();
    } else if (!graph && (!retry.isValid() || retry.elapsed() >= 2000)) {
        static const bool initialized = [] { pw_init(nullptr, nullptr); return true; }();
        (void)initialized;
        graph = std::make_unique<Graph>();
        if (!graph->open()) {
            graph.reset();
            retry.start();
        }
    }
}

bool VoiceLinks::poll() {
    if (!graph) return false;
    const int result = pw_loop_iterate(graph->loop, 0);
    if (graph->failed || (result < 0 && result != -EINTR && result != -EAGAIN)) {
        graph.reset();
        retry.start();
        return false;
    }
    if (graph->dirty) graph->rebuild();
    return graph->downstream.intersects(recorders);
}
