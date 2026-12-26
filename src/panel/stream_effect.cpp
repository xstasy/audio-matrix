#include "stream_effect.h"
#include "../voice/stream_control.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QLibrary>
#include <QUuid>
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>
#include <pipewire/impl.h>

namespace {
struct Lock {
    pw_thread_loop *loop;
    explicit Lock(pw_thread_loop *loop) : loop(loop) { pw_thread_loop_lock(loop); }
    ~Lock() { pw_thread_loop_unlock(loop); }
};
} // namespace

// Share a single PipeWire connection between per-application gain stages.
// Module destruction and plugin slot reuse are serialized with the graph loop.
struct StreamEffect::Host {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    spa_hook listener{}, coreListener{};
    bool failed = false;
    struct Item {
        QString name;
        uint32_t input = PW_ID_ANY, output = PW_ID_ANY;
    };
    QHash<uint32_t, Item> graph;
    QLibrary plugin;
    StreamControl *controls = nullptr;
    std::bitset<StreamControl::Capacity> used;

    Host() {
        const auto bin = QCoreApplication::applicationDirPath();
        for (const auto &relative :
             {"/voice.so", "/../lib/audio-matrix/voice.so", "/lv2/voice.lv2/voice.so"}) {
            auto path = QFileInfo(bin + relative).canonicalFilePath();
            if (path.isEmpty())
                continue;
            plugin.setFileName(path);
            auto get =
                reinterpret_cast<StreamControl *(*)()>(plugin.resolve("audio_matrix_stream_controls_v1"));
            if (!get) {
                plugin.unload();
                continue;
            }
            controls = get();
            break;
        }
        if (!controls)
            return;
        pw_init(nullptr, nullptr);
        loop = pw_thread_loop_new("am-streams", nullptr);
        if (loop)
            context = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0);
        if (context)
            core = pw_context_connect(context, nullptr, 0);
        if (!core || !(registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0))) {
            controls = nullptr;
            return;
        }
        static const auto errors = [] {
            pw_core_events e{};
            e.version = PW_VERSION_CORE_EVENTS;
            e.error = [](void *data, uint32_t id, int, int res, const char *) {
                if (id == PW_ID_CORE && (res == -EPIPE || res == -ECONNRESET))
                    static_cast<Host *>(data)->failed = true;
            };
            return e;
        }();
        pw_core_add_listener(core, &coreListener, &errors, this);
        static const auto events = [] {
            pw_registry_events e{};
            e.version = PW_VERSION_REGISTRY_EVENTS;
            e.global = [](void *data, uint32_t id, uint32_t, const char *type, uint32_t,
                          const spa_dict *props) {
                if (!props)
                    return;
                auto text = [&](const char *key) { return QString::fromUtf8(spa_dict_lookup(props, key)); };
                Item item;
                if (!std::strcmp(type, PW_TYPE_INTERFACE_Node)) {
                    item.name = text(PW_KEY_NODE_NAME);
                } else if (!std::strcmp(type, PW_TYPE_INTERFACE_Port) &&
                           text(PW_KEY_PORT_DIRECTION) == "in") {
                    item.input = text(PW_KEY_NODE_ID).toUInt();
                } else if (!std::strcmp(type, PW_TYPE_INTERFACE_Link)) {
                    item.input = text(PW_KEY_LINK_INPUT_NODE).toUInt();
                    item.output = text(PW_KEY_LINK_OUTPUT_NODE).toUInt();
                } else {
                    return;
                }
                static_cast<Host *>(data)->graph.insert(id, item);
            };
            e.global_remove = [](void *data, uint32_t id) { static_cast<Host *>(data)->graph.remove(id); };
            return e;
        }();
        pw_registry_add_listener(registry, &listener, &events, this);
        if (pw_thread_loop_start(loop) < 0)
            controls = nullptr;
    }
    bool connected(const QString &sink, const QString &target) const {
        uint32_t input = PW_ID_ANY, output = PW_ID_ANY, bus = PW_ID_ANY;
        for (auto it = graph.cbegin(); it != graph.cend(); ++it) {
            if (it->name == sink)
                input = it.key();
            if (it->name == sink + "_out")
                output = it.key();
            if (it->name == target)
                bus = it.key();
        }
        if (input == PW_ID_ANY || output == PW_ID_ANY || bus == PW_ID_ANY)
            return false;
        int ports = 0, links = 0;
        for (const auto &item : graph) {
            if (item.input == input && item.output == PW_ID_ANY)
                ++ports;
            if (item.output == output && item.input == bus)
                ++links;
        }
        return ports == 8 && links == 8;
    }
    ~Host() {
        if (loop)
            pw_thread_loop_stop(loop);
        if (registry)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        if (core)
            pw_core_disconnect(core);
        if (context)
            pw_context_destroy(context);
        if (loop)
            pw_thread_loop_destroy(loop);
    }
};

struct StreamEffect::Impl {
    std::shared_ptr<Host> host;
    pw_impl_module *module = nullptr;
    spa_hook listener{};
    QString sink, target;
    int slot = -1;
    StreamControl *control = nullptr;
    static void destroyed(void *data) {
        auto *impl = static_cast<Impl *>(data);
        impl->module = nullptr;
        spa_hook_remove(&impl->listener);
    }
    ~Impl() {
        if (slot < 0)
            return;
        Lock lock(host->loop);
        if (module)
            pw_impl_module_destroy(module);
        host->used.reset(slot);
    }
};

StreamEffect::StreamEffect() : impl(std::make_unique<Impl>()) {}
StreamEffect::~StreamEffect() = default;
QString StreamEffect::sink() const {
    return impl->sink;
}
QString StreamEffect::target() const {
    return impl->target;
}
// The graph service has already transferred and verified the output link.
void StreamEffect::transferredTo(const QString &endpoint) {
    impl->target = endpoint;
}
bool StreamEffect::alive() const {
    if (!impl->control)
        return false;
    Lock lock(impl->host->loop);
    return impl->module && !impl->host->failed;
}
bool StreamEffect::ready() const {
    if (!impl->control)
        return false;
    Lock lock(impl->host->loop);
    return impl->module && !impl->host->failed && impl->host->connected(impl->sink, impl->target);
}
void StreamEffect::adjust(float trim, bool muted) {
    if (!impl->control)
        return;
    impl->control->trim = std::isfinite(trim) ? std::clamp(trim, -120.f, 12.f) : 0;
    impl->control->muted = muted;
}
float StreamEffect::correction() const {
    return impl->control ? impl->control->correction.load() : 0.f;
}
bool StreamEffect::limited() const {
    return impl->control && impl->control->limited.load();
}

bool StreamEffect::open(const QString &endpoint, const QString &label, bool normalize, float target,
                        float trim, quint64 ownerSerial) {
    if (impl->slot >= 0 || !endpoint.startsWith("bus_") || !ownerSerial || !std::isfinite(target))
        return false;
    static std::weak_ptr<Host> existing;
    auto &host = impl->host;
    host = existing.lock();
    if (!host) {
        host = std::make_shared<Host>();
        existing = host;
    }
    if (!host->controls)
        return false;
    Lock lock(host->loop);
    if (host->failed)
        return false;
    int i = 0;
    while (i < StreamControl::Capacity && (host->used[i] || host->controls[i].instances))
        ++i;
    if (i == StreamControl::Capacity)
        return false;
    host->used.set(i);
    impl->slot = i;
    impl->control = &host->controls[i];
    impl->control->normalized = normalize;
    impl->control->target = target;
    impl->control->limited = false;
    impl->control->correction = 0;
    adjust(trim, false);
    impl->target = endpoint;
    impl->sink = "matrix_gain_" + QUuid::createUuid().toString(QUuid::Id128);
    const auto &id = impl->sink;
    const QJsonArray positions{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};
    QJsonObject capture{{"node.name", id},
                        {"node.description", "Audio Matrix · " + label.left(80)},
                        {"media.class", "Audio/Sink"},
                        {"node.virtual", true},
                        {"priority.session", -1000},
                        {"audio.matrix.owner", QString::number(ownerSerial)},
                        {"node.link-group", id},
                        {"audio.channels", 8},
                        {"audio.position", positions},
                        {"channelmix.upmix", false},
                        {"node.pause-on-idle", true}};
    QJsonObject output{{"node.name", id + "_out"}, {"target.object", endpoint}, {"node.dont-fallback", true},
                       {"node.passive", true},     {"node.link-group", id},     {"audio.position", positions},
                       {"audio.channels", 8},      {"stream.dont-remix", true}, {"node.linger", true},
                       {"node.dont-move", false}};
    QJsonObject node{{"type", "ladspa"},
                     {"name", "level"},
                     {"plugin", host->plugin.fileName()},
                     {"label", "audio_matrix_gain"},
                     {"control", QJsonObject{{"slot", i}}}};
    QJsonObject args{{"filter.graph", QJsonObject{{"nodes", QJsonArray{node}}}},
                     {"capture.props", capture},
                     {"playback.props", output}};
    const auto data = QJsonDocument(args).toJson(QJsonDocument::Compact);
    impl->module =
        pw_context_load_module(host->context, "libpipewire-module-filter-chain", data.constData(), nullptr);
    if (!impl->module)
        return false;
    static const pw_impl_module_events events{PW_VERSION_IMPL_MODULE_EVENTS, Impl::destroyed, nullptr,
                                              nullptr, nullptr};
    pw_impl_module_add_listener(impl->module, &impl->listener, &events, impl.get());
    return true;
}
