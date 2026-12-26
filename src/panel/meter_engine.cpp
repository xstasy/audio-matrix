#include "meter_engine.h"
#include "../eq.h"

#include <QDateTime>
#include <QSet>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include <ebur128.h>
#include <pipewire/pipewire.h>
#include <pipewire/filter.h>
#include <spa/param/audio/raw-types.h>
#include <spa/param/latency-utils.h>
#include <spa/param/props.h>
#include <spa/pod/iter.h>

namespace MatrixMeters {
namespace {
float db(double x) {
    return x > 0 ? float(20 * std::log10(x)) : -std::numeric_limits<float>::infinity();
}
int ebuChannel(const QString &port) {
    if (port == "LFE" || port == "LFE2")
        return EBUR128_UNUSED;
    if (port == "SL")
        return EBUR128_Mp090;
    if (port == "SR")
        return EBUR128_Mm090;
    if (port == "RL")
        return EBUR128_LEFT_SURROUND;
    if (port == "RR")
        return EBUR128_RIGHT_SURROUND;
    if (port == "FL")
        return EBUR128_LEFT;
    if (port == "FR")
        return EBUR128_RIGHT;
    return EBUR128_CENTER;
}
// EBU Tech 3342 takes short-term values at >= 10 Hz. Use fixed storage
// across long sessions, accumulating a weighted mean and gated percentiles.
struct Range {
    std::array<uint64_t, 1401> buckets{};
    double energy = 0;
    uint64_t n = 0;
    void add(double lu) {
        if (!std::isfinite(lu) || lu < -70)
            return;
        ++buckets[std::clamp(int(std::lround(10 * (lu + 70))), 0, int(buckets.size()) - 1)];
        energy += std::pow(10., lu / 10);
        ++n;
    }
    float value() const {
        if (n < 2)
            return Missing;
        int begin =
            std::clamp(int(std::ceil(10 * (10 * std::log10(energy / n) + 50))), 0, int(buckets.size()) - 1);
        uint64_t gated = 0;
        for (int k = begin; k < int(buckets.size()); ++k)
            gated += buckets[k];
        if (!gated)
            return Missing;
        auto percentile = [&](double percent) {
            uint64_t rank = uint64_t(std::llround((gated - 1) * percent));
            for (int k = begin; k < int(buckets.size()); ++k) {
                if (rank < buckets[k])
                    return k;
                rank -= buckets[k];
            }
            return int(buckets.size()) - 1;
        };
        return .1f * (percentile(.95) - percentile(.1));
    }
};
} // namespace

void History::expire(qint64 now) {
    while (!readings.empty() && readings.front().at <= now - HourMs)
        readings.pop_front();
    while (!events.empty() && events.front().at <= now - HourMs)
        events.pop_front();
}
void History::add(const Reading &point, const QList<Event> &overloads) {
    if (current.at > point.at) {
        readings.clear();
        events.clear();
    }
    current = point;
    expire(point.at);
    // Keep one reading per second with the highest peaks during that second.
    if (readings.empty() || readings.back().at / 1000 != point.at / 1000) {
        readings.push_back(point);
    } else {
        auto &last = readings.back();
        auto peak = std::fmax(last.truePeak, point.truePeak);
        auto sample = std::fmax(last.samplePeak, point.samplePeak);
        last = point;
        last.truePeak = peak;
        last.samplePeak = sample;
    }
    for (const auto &alarm : overloads) {
        auto p = events.rbegin();
        for (; p != events.rend() && p->at / 1000 == alarm.at / 1000; ++p) {
            if (p->channel == alarm.channel && p->kind == alarm.kind) {
                p->peak = std::max(p->peak, alarm.peak);
                break;
            }
        }
        if (p == events.rend() || p->at / 1000 != alarm.at / 1000)
            events.push_back(alarm);
    }
}

struct Analyzer::State {
    ebur128_state *meter = nullptr;
    unsigned hz, count, used = 0;
    uint64_t total = 0;
    QStringList labels;
    int left, right;
    double l = 0, r = 0, lr = 0;
    float peak[MaxChannels]{}, sample[MaxChannels]{};
    int flat[MaxChannels]{};
    bool run[MaxChannels]{};
    Range range;
    explicit State(unsigned rate, const QStringList &channels)
        : hz(rate), count(channels.size()), labels(channels), left(labels.indexOf("FL")),
          right(labels.indexOf("FR")) {
        if (!count || count > MaxChannels || hz < 8000 || hz > 384000)
            return;
        meter = ebur128_init(
            count, hz, EBUR128_MODE_S | EBUR128_MODE_I | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_HISTOGRAM);
        if (!meter)
            return;
        for (unsigned i = 0; i < count; ++i)
            ebur128_set_channel(meter, i, ebuChannel(labels[i]));
    }
    ~State() {
        if (meter)
            ebur128_destroy(&meter);
    }
    void update(qint64 time, History &history) {
        Reading reading;
        reading.at = time;
        reading.gap = false;
        if (l > 1.e-12 && r > 1.e-12)
            reading.correlation = std::clamp(lr / std::sqrt(l * r), -1., 1.);
        double loudness = 0;
        if (total >= hz * 4 / 10) {
            if (!ebur128_loudness_momentary(meter, &loudness))
                reading.momentary = loudness;
            if (!ebur128_loudness_global(meter, &loudness))
                reading.integrated = loudness;
        }
        if (total >= 3 * hz && !ebur128_loudness_shortterm(meter, &loudness)) {
            reading.shortTerm = loudness;
            range.add(loudness);
            reading.range = range.value();
        }
        QList<Event> events;
        for (unsigned ch = 0; ch < count; ++ch) {
            const auto tp = db(peak[ch]), sp = db(sample[ch]);
            reading.truePeak = std::fmax(reading.truePeak, tp);
            reading.samplePeak = std::fmax(reading.samplePeak, sp);
            if (run[ch])
                events.append({time, labels[ch], sp, EventKind::FullScaleRun});
            if (sample[ch] > 1.f)
                events.append({time, labels[ch], sp, EventKind::SampleOver});
            else if (peak[ch] > 1.f)
                events.append({time, labels[ch], tp, EventKind::InterSample});
            run[ch] = false;
            peak[ch] = sample[ch] = 0;
        }
        history.add(reading, events);
        used = 0;
        l = r = lr = 0;
    }
};
Analyzer::Analyzer(unsigned rate, const QStringList &channels) : state(new State(rate, channels)) {}
Analyzer::~Analyzer() = default;
void Analyzer::feed(const float *samples, size_t frames, qint64 at, History &history) {
    State &s = *state;
    if (!s.meter || !samples)
        return;
    while (frames) {
        const size_t n = std::min<size_t>(frames, s.hz / 10 - s.used);
        if (ebur128_add_frames_float(s.meter, samples, n)) {
            ebur128_destroy(&s.meter);
            return;
        }
        for (size_t i = 0; i < n; ++i, samples += s.count) {
            if (s.left >= 0 && s.right >= 0) {
                const double l = samples[s.left], r = samples[s.right];
                s.l += l * l;
                s.r += r * r;
                s.lr += l * r;
            }
            for (unsigned c = 0; c < s.count; ++c) {
                // A run at a digital rail is visible here. Clipping further
                // downstream in a DAC or encoder cannot be inferred from it.
                const int sign = samples[c] == 1 ? 1 : samples[c] == -1 ? -1 : 0;
                int &k = s.flat[c];
                k = sign * k > 0 ? std::clamp(k + sign, -3, 3) : sign;
                if (std::abs(k) == 3)
                    s.run[c] = true;
            }
        }
        for (unsigned c = 0; c < s.count; ++c) {
            double peak = 0;
            if (!ebur128_prev_sample_peak(s.meter, c, &peak))
                s.sample[c] = std::max(s.sample[c], float(peak));
            if (!ebur128_prev_true_peak(s.meter, c, &peak))
                s.peak[c] = std::max(s.peak[c], float(peak));
            s.peak[c] = std::max(s.peak[c], s.sample[c]);
        }
        frames -= n;
        s.total += n;
        s.used += n;
        if (s.used == s.hz / 10)
            s.update(at - qint64(frames * 1000 / s.hz), history);
    }
}

double suggestedDelay(double measuredMs, double otherMs) {
    if (measuredMs < 0 || otherMs < 0 || !std::isfinite(measuredMs) || !std::isfinite(otherMs))
        return -1;
    return std::clamp(otherMs - measuredMs, 0., eq::MaxDelayUs / 1000.);
}
qint64 monotonicNs() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

namespace {
struct Port {
    uint32_t node = PW_ID_ANY;
    unsigned index = 0;
    QString channel;
    bool input = false;
};
struct Graph {
    pw_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    spa_hook listener{}, coreListener{};
    QMap<uint32_t, QString> nodes;
    QMap<uint32_t, Port> ports;
    bool failed = false;
    unsigned revision = 0;
    bool open() {
        if (!(loop = pw_loop_new(nullptr)))
            return false;
        pw_loop_enter(loop);
        if (!(context = pw_context_new(loop, nullptr, 0)))
            return false;
        if (!(core = pw_context_connect(context, nullptr, 0)))
            return false;
        static const auto errors = [] {
            pw_core_events e{};
            e.version = PW_VERSION_CORE_EVENTS;
            e.error = [](void *p, uint32_t id, int, int res, const char *) {
                if (id == PW_ID_CORE && (res == -EPIPE || res == -ECONNRESET))
                    static_cast<Graph *>(p)->failed = true;
            };
            return e;
        }();
        pw_core_add_listener(core, &coreListener, &errors, this);
        if (!(registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0)))
            return false;
        static const auto events = [] {
            pw_registry_events e{};
            e.version = PW_VERSION_REGISTRY_EVENTS;
            e.global = [](void *p, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props) {
                if (!props)
                    return;
                auto &g = *static_cast<Graph *>(p);
                auto get = [&](const char *key) { return QString::fromUtf8(spa_dict_lookup(props, key)); };
                if (!std::strcmp(type, PW_TYPE_INTERFACE_Node)) {
                    const auto cls = get(PW_KEY_MEDIA_CLASS);
                    if (cls.contains("Audio/Sink") || cls.contains("Audio/Source"))
                        g.nodes.insert(id, get(PW_KEY_NODE_NAME));
                } else if (!std::strcmp(type, PW_TYPE_INTERFACE_Port)) {
                    Port port{get(PW_KEY_NODE_ID).toUInt(), get(PW_KEY_PORT_ID).toUInt(),
                              get(PW_KEY_AUDIO_CHANNEL), get(PW_KEY_PORT_DIRECTION) == "in"};
                    if (!port.channel.isEmpty())
                        g.ports.insert(id, port);
                }
                ++g.revision;
            };
            e.global_remove = [](void *p, uint32_t id) {
                auto &g = *static_cast<Graph *>(p);
                g.nodes.remove(id);
                g.ports.remove(id);
                ++g.revision;
            };
            return e;
        }();
        pw_registry_add_listener(registry, &listener, &events, this);
        return true;
    }
    ~Graph() {
        if (registry)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        if (core)
            pw_core_disconnect(core);
        if (context)
            pw_context_destroy(context);
        if (loop) {
            pw_loop_leave(loop);
            pw_loop_destroy(loop);
        }
    }
    QList<uint32_t> forNode(uint32_t node, bool input) const {
        QList<uint32_t> ids;
        if (node != PW_ID_ANY) {
            for (auto it = ports.cbegin(); it != ports.cend(); ++it)
                if (it->node == node && it->input == input)
                    ids.push_back(it.key());
            std::sort(ids.begin(), ids.end(),
                      [&](auto a, auto b) { return ports.value(a).index < ports.value(b).index; });
        }
        return ids;
    }
};

// Each client owns its links. Explicit port IDs and no autoconnect keep a
// missing sink from silently substituting a microphone or a different output.
class Patch {
    pw_filter *filter = nullptr;
    spa_hook listener{};
    void *buffers[MaxChannels]{};
    std::vector<pw_proxy *> links;
    static constexpr uint32_t Capacity = 32768;
    std::vector<float> ring;
    std::atomic<uint32_t> head{0}, tail{0}, rate{0}, quantum{0};
    std::atomic<bool> lost{false};
    int output;
    qint64 toneStart;
    unsigned count;
    void process(const spa_io_position *position) {
        const uint32_t n = position->clock.duration;
        const unsigned hz = position->clock.rate.denom;
        float *samples[MaxChannels];
        bool complete = hz && n;
        for (unsigned c = 0; c < count; ++c) {
            samples[c] = static_cast<float *>(pw_filter_get_dsp_buffer(buffers[c], n));
            complete &= samples[c] != nullptr;
        }
        if (toneStart) {
            // All test generators use one monotonic time origin. The tone
            // goes directly to the chosen sink with its offset applied once.
            const qint64 dt = qint64(position->clock.nsec) - toneStart -
                              (bank ? qint64(eq::read(bank->delayUs[output])) * 1000 : 0);
            for (uint32_t i = 0; i < n; ++i) {
                const qint64 t = dt + (hz ? qint64(i) * 1000000000 / hz : 0);
                const qint64 interval = qint64(TestPeriodMs) * 1000000;
                float x = 0;
                if (complete && t >= 0 && t < TestCount * interval && t % interval < 15000000) {
                    const float seconds = float(t % interval) / 1.e9f;
                    x = .1f * std::sin(2 * float(M_PI) * 1000 * seconds) * std::exp(-seconds * 300);
                }
                for (unsigned c = 0; c < count; ++c)
                    if (samples[c])
                        samples[c][i] = x;
            }
            return;
        }
        const uint32_t h = head.load(std::memory_order_relaxed);
        if (!complete || n > Capacity || h - tail.load(std::memory_order_acquire) > Capacity - n) {
            lost.store(true, std::memory_order_release);
            return;
        }
        for (unsigned c = 0; c < count; ++c) {
            const float scale = gains[c].load(std::memory_order_relaxed);
            for (unsigned i = 0; i < n; ++i) {
                const float x = samples[c][i] * scale;
                ring[((h + i) % Capacity) * count + c] = std::isfinite(x) ? x : 0;
            }
        }
        rate.store(hz, std::memory_order_release);
        quantum.store(n, std::memory_order_release);
        head.store(h + n, std::memory_order_release);
    }
    eq::Bank *bank = eq::shared();

  public:
    std::atomic<float> gains[MaxChannels];
    const QList<uint32_t> ports;
    QStringList channels;
    bool valid = false;
    Patch(Graph &graph, const QString &name, const QList<uint32_t> &ids, int slot, qint64 start = 0)
        : output(slot), toneStart(start), count(ids.size()), ports(ids) {
        if (!count || count > MaxChannels)
            return;
        if (!start)
            ring.resize(Capacity * count);
        auto id = ("matrix_meter_" + name + (start ? "_sync" : "_level")).toUtf8();
        filter =
            pw_filter_new(graph.core, id.constData(),
                          pw_properties_new(PW_KEY_NODE_NAME, id.constData(), PW_KEY_MEDIA_CLASS,
                                            "Audio/Filter", PW_KEY_NODE_AUTOCONNECT, "false",
                                            PW_KEY_NODE_VIRTUAL, "true", PW_KEY_NODE_WANT_DRIVER, "false",
                                            PW_KEY_NODE_PASSIVE, start ? "false" : "true", nullptr));
        if (!filter)
            return;
        static const auto callbacks = [] {
            pw_filter_events e{};
            e.version = PW_VERSION_FILTER_EVENTS;
            e.process = [](void *data, spa_io_position *position) {
                static_cast<Patch *>(data)->process(position);
            };
            return e;
        }();
        pw_filter_add_listener(filter, &listener, &callbacks, this);
        for (unsigned c = 0; c < count; ++c) {
            gains[c].store(1);
            const auto ch = graph.ports.value(ids[c]).channel;
            channels.append(ch);
            buffers[c] = pw_filter_add_port(
                filter, start ? PW_DIRECTION_OUTPUT : PW_DIRECTION_INPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS, 1,
                pw_properties_new(PW_KEY_FORMAT_DSP, "32 bit float mono audio", PW_KEY_AUDIO_CHANNEL,
                                  ch.toUtf8().constData(), PW_KEY_PORT_NAME,
                                  (start ? "test_" + ch : "meter_" + ch).toUtf8().constData(), nullptr),
                nullptr, 0);
            if (!buffers[c])
                return;
        }
        valid = pw_filter_connect(filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) >= 0;
    }
    ~Patch() {
        for (auto *link : links)
            pw_proxy_destroy(link);
        if (filter)
            pw_filter_destroy(filter);
    }
    void connect(Graph &graph) {
        if (!valid || !links.empty())
            return;
        const auto node = pw_filter_get_node_id(filter);
        auto own = graph.forNode(node, !toneStart);
        if (own.size() != count)
            return;
        for (unsigned i = 0; i < count; ++i) {
            const auto in = toneStart ? ports[i] : own[i];
            const auto out = toneStart ? own[i] : ports[i];
            if (graph.ports.value(in).channel != graph.ports.value(out).channel) {
                valid = false;
                return;
            }
            auto *props = pw_properties_new(
                PW_KEY_LINK_OUTPUT_NODE, QByteArray::number(graph.ports.value(out).node).constData(),
                PW_KEY_LINK_OUTPUT_PORT, QByteArray::number(out).constData(), PW_KEY_LINK_INPUT_NODE,
                QByteArray::number(graph.ports.value(in).node).constData(), PW_KEY_LINK_INPUT_PORT,
                QByteArray::number(in).constData(), PW_KEY_LINK_PASSIVE, toneStart ? "false" : "true",
                nullptr);
            auto *link = static_cast<pw_proxy *>(pw_core_create_object(
                graph.core, "link-factory", PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));
            pw_properties_free(props);
            if (!link) {
                valid = false;
                return;
            }
            links.push_back(link);
        }
    }
    bool collect(unsigned &hz, unsigned &period, std::unique_ptr<Analyzer> &analysis, History &history,
                 qint64 now) {
        const auto end = head.load(std::memory_order_acquire);
        auto pos = tail.load(std::memory_order_relaxed);
        if (pos == end)
            return false;
        const unsigned nextHz = rate.load(std::memory_order_acquire);
        period = quantum.load(std::memory_order_acquire);
        if ((hz && hz != nextHz) || lost.exchange(false)) {
            tail.store(end, std::memory_order_release);
            analysis.reset();
            history.add({now});
            hz = nextHz;
            return false;
        }
        hz = nextHz;
        if (!analysis)
            analysis = std::make_unique<Analyzer>(hz, channels);
        while (pos != end) {
            auto n = std::min(end - pos, Capacity - pos % Capacity);
            analysis->feed(&ring[(pos % Capacity) * count], n, now - qint64(end - pos - n) * 1000 / hz,
                           history);
            pos += n;
        }
        tail.store(end, std::memory_order_release);
        return true;
    }
};

struct Record {
    std::mutex guard;
    History history;
    Snapshot snapshot;
    bool reset = false;
};

struct Monitor {
    const uint32_t id;
    const Target target;
    pw_node *node = nullptr;
    pw_port *port = nullptr;
    uint32_t latencyPort = PW_ID_ANY;
    spa_hook nodeListener{}, portListener{};
    bool running = false, includesGain = false, muted = false;
    unsigned hz = 0, quantum = 0, gainCount = 0;
    float gains[MaxChannels]{};
    qint64 lastFeed = 0, toneStart = 0;
    spa_latency_info delay{};
    std::unique_ptr<Patch> tap, tone;
    std::unique_ptr<Analyzer> analyzer;

    Monitor(Graph &graph, uint32_t nodeId, const Target &target) : id(nodeId), target(target) {
        node = static_cast<pw_node *>(
            pw_registry_bind(graph.registry, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
        if (!node)
            return;
        static const auto events = [] {
            pw_node_events e{};
            e.version = PW_VERSION_NODE_EVENTS;
            e.info = [](void *p, const pw_node_info *info) {
                auto &m = *static_cast<Monitor *>(p);
                if (info->change_mask & PW_NODE_CHANGE_MASK_STATE) {
                    if (m.running && info->state != PW_NODE_STATE_RUNNING)
                        m.flush();
                    m.running = info->state == PW_NODE_STATE_RUNNING;
                }
                // State and parameter notifications can carry an empty
                // dictionary. Keep the node's monitor mode across them so
                // a post-fader monitor never gets a second gain adjustment.
                if ((info->change_mask & PW_NODE_CHANGE_MASK_PROPS) && info->props) {
                    const char *v = spa_dict_lookup(info->props, "monitor.channel-volumes");
                    m.includesGain = m.target.endpoint == "voice_out" || (v && spa_atob(v));
                }
            };
            e.param = [](void *p, int, uint32_t id, uint32_t, uint32_t, const spa_pod *param) {
                if (id != SPA_PARAM_Props || !param)
                    return;
                auto &m = *static_cast<Monitor *>(p);
                const bool wasMuted = m.muted;
                if (auto v = spa_pod_find_prop(param, nullptr, SPA_PROP_mute))
                    spa_pod_get_bool(&v->value, &m.muted);
                if (auto v = spa_pod_find_prop(param, nullptr, SPA_PROP_channelVolumes))
                    m.gainCount = spa_pod_copy_array(&v->value, SPA_TYPE_Float, m.gains, MaxChannels);
                if (!wasMuted && m.muted)
                    m.flush();
            };
            return e;
        }();
        pw_node_add_listener(node, &nodeListener, &events, this);
        uint32_t params[] = {SPA_PARAM_Props};
        pw_node_subscribe_params(node, params, 1);
    }
    void flush() const {
        if (target.output >= 0)
            eq::flushOutput(target.output);
        if (target.slot >= 0)
            eq::flushBus(target.slot);
    }
    ~Monitor() {
        if (port)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(port));
        if (node)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(node));
    }
    void watchLatency(Graph &graph, uint32_t next) {
        if (next == latencyPort)
            return;
        delay = {};
        latencyPort = next;
        if (port)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(port));
        port = next == PW_ID_ANY ? nullptr
                                 : static_cast<pw_port *>(pw_registry_bind(
                                       graph.registry, next, PW_TYPE_INTERFACE_Port, PW_VERSION_PORT, 0));
        if (!port)
            return;
        static const auto events = [] {
            pw_port_events e{};
            e.version = PW_VERSION_PORT_EVENTS;
            e.param = [](void *p, int, uint32_t id, uint32_t, uint32_t, const spa_pod *param) {
                spa_latency_info info{};
                if (id == SPA_PARAM_Latency && param && spa_latency_parse(param, &info) >= 0 &&
                    info.direction == SPA_DIRECTION_INPUT)
                    static_cast<Monitor *>(p)->delay = info;
            };
            return e;
        }();
        pw_port_add_listener(port, &portListener, &events, this);
        uint32_t params[] = {SPA_PARAM_Latency};
        pw_port_subscribe_params(port, params, 1);
    }
    double latency() const {
        if ((!hz && (delay.max_rate || delay.max_quantum)) || (delay.max_quantum && !quantum))
            return -1;
        double ms = delay.max_ns / 1000000.0;
        if (hz)
            ms += (delay.max_rate + quantum * delay.max_quantum) * 1000.0 / hz;
        return ms > 0 ? ms : -1;
    }
    void configure(Graph &graph, const QString &key, qint64 start) {
        auto ports = graph.forNode(id, false);
        if (target.endpoint == "voice_out" && !running)
            ports.clear();
        if (tap && tap->ports != ports) {
            tap.reset();
            analyzer.reset();
            hz = 0;
            lastFeed = 0;
        }
        if (!tap && !ports.isEmpty())
            tap = std::make_unique<Patch>(graph, key, ports, target.output);
        if (tap)
            tap->connect(graph);
        if (target.output < 0)
            return;
        auto inputs = graph.forNode(id, true);
        watchLatency(graph, inputs.isEmpty() ? PW_ID_ANY : inputs.first());
        inputs.removeIf([&](auto id) {
            const auto channel = graph.ports.value(id).channel;
            return channel != "FL" && channel != "FR" && channel != "MONO";
        });
        if (tone && (tone->ports != inputs || start != toneStart))
            tone.reset();
        if (!tone && start && !inputs.isEmpty()) {
            toneStart = start;
            tone = std::make_unique<Patch>(graph, key, inputs, target.output, start);
        }
        if (tone)
            tone->connect(graph);
    }
    void tick(Record &record, qint64 now) {
        std::lock_guard<std::mutex> lock(record.guard);
        if (record.reset) {
            record.reset = false;
            analyzer.reset();
            record.history = {};
        }
        if (tap && tap->valid) {
            for (int c = 0; c < tap->channels.size(); ++c) {
                const float level = includesGain || c >= int(gainCount) ? 1.f : gains[c];
                tap->gains[c].store(muted ? 0 : level, std::memory_order_relaxed);
            }
            if (tap->collect(hz, quantum, analyzer, record.history, now))
                lastFeed = now;
        }
        auto &snapshot = record.snapshot;
        snapshot.rate = hz;
        snapshot.latencyMs = latency();
        snapshot.channels = tap ? tap->channels : QStringList{};
        if (now - lastFeed > 500) {
            if (!record.history.current.gap || now - record.history.current.at >= 1000)
                record.history.add({now});
            snapshot.status = running ? QStringLiteral("No samples") : QStringLiteral("Idle");
        } else {
            snapshot.status = muted ? QStringLiteral("Muted") : QStringLiteral("Live");
        }
        snapshot.reading = record.history.current;
        snapshot.events = record.history.events.size();
    }
};
} // namespace

struct Engine::Worker {
    using Records = QMap<QString, std::shared_ptr<Record>>;
    std::mutex guard;
    Targets targets;
    Records records;
    TestTone tone;
    std::atomic<bool> stop{false};
    std::thread thread;
    Worker() : thread([this] { run(); }) {}
    ~Worker() {
        stop = true;
        thread.join();
    }
    void update(const Targets &next) {
        std::lock_guard<std::mutex> lock(guard);
        for (const auto &key : records.keys())
            if (!next.contains(key))
                records.remove(key);
        for (auto it = next.cbegin(); it != next.cend(); ++it)
            if (!records.contains(it.key()))
                records.insert(it.key(), std::make_shared<Record>());
        targets = next;
    }
    void run() {
        static const bool initialized = [] {
            pw_init(nullptr, nullptr);
            return true;
        }();
        (void)initialized;
        while (!stop) {
            {
                Graph graph;
                if (graph.open())
                    watch(graph);
            }
            if (!stop) {
                const auto now = QDateTime::currentMSecsSinceEpoch();
                std::lock_guard<std::mutex> lock(guard);
                for (auto &r : records) {
                    std::lock_guard<std::mutex> recordLock(r->guard);
                    r->history.add({now});
                    r->snapshot = {};
                    r->snapshot.status = "Offline";
                }
            }
            for (int k = 0; k < 50 && !stop; ++k)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    void watch(Graph &graph) {
        std::map<QString, std::unique_ptr<Monitor>> taps;
        Targets wanted;
        Records data;
        TestTone test;
        qint64 nextRefresh = 0;
        unsigned revision = 0;
        while (!stop && !graph.failed) {
            const int status = pw_loop_iterate(graph.loop, 10);
            if (status < 0 && status != -EINTR)
                break;
            const auto now = QDateTime::currentMSecsSinceEpoch();
            if (revision != graph.revision || now >= nextRefresh) {
                nextRefresh = now + 100;
                revision = graph.revision;
                {
                    std::lock_guard<std::mutex> lock(guard);
                    wanted = targets;
                    data = records;
                    test = tone;
                }
                const auto testDone = test.startNs + qint64(TestCount) * TestPeriodMs * 1000000;
                if (monotonicNs() >= testDone)
                    test = {};
                for (auto it = taps.begin(); it != taps.end();) {
                    if (!wanted.contains(it->first))
                        it = taps.erase(it);
                    else
                        ++it;
                }
                for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
                    const auto &key = it.key();
                    const auto id = it->reserved || it->endpoint.isEmpty()
                                        ? PW_ID_ANY
                                        : graph.nodes.key(it->endpoint, PW_ID_ANY);
                    auto &m = taps[key];
                    if (m && (id != m->id || !(m->target == it.value()))) {
                        m->flush();
                        m.reset();
                    }
                    if (id == PW_ID_ANY) {
                        auto &r = *data[key];
                        std::lock_guard<std::mutex> lock(r.guard);
                        if (r.reset) {
                            r.reset = false;
                            r.history = {};
                        }
                        if (!r.history.current.gap || now - r.history.current.at >= 1000)
                            r.history.add({now});
                        r.snapshot = {};
                        r.snapshot.status = it->reserved ? "Bit-perfect" : "Offline";
                        r.snapshot.events = r.history.events.size();
                        continue;
                    }
                    if (!m)
                        m = std::make_unique<Monitor>(graph, id, it.value());
                    m->configure(graph, key, test.keys.contains(key) ? test.startNs : 0);
                }
            }
            for (auto &[key, m] : taps)
                if (m)
                    m->tick(*data[key], now);
        }
    }
};

Engine::Engine() : worker(new Worker) {}
Engine::~Engine() = default;
void Engine::monitor(const Targets &targets) {
    worker->update(targets);
}
void Engine::test(const TestTone &tone) {
    std::lock_guard<std::mutex> lock(worker->guard);
    worker->tone = tone;
}
QMap<QString, Snapshot> Engine::snapshot() const {
    QMap<QString, Snapshot> result;
    std::lock_guard<std::mutex> lock(worker->guard);
    for (auto it = worker->records.cbegin(); it != worker->records.cend(); ++it) {
        std::lock_guard<std::mutex> recordLock((*it)->guard);
        result.insert(it.key(), (*it)->snapshot);
    }
    return result;
}
History Engine::history(const QString &key) const {
    std::lock_guard<std::mutex> lock(worker->guard);
    if (auto record = worker->records.value(key)) {
        std::lock_guard<std::mutex> recordLock(record->guard);
        return record->history;
    }
    return {};
}
void Engine::reset(const QString &key) {
    std::lock_guard<std::mutex> lock(worker->guard);
    if (auto record = worker->records.value(key)) {
        std::lock_guard<std::mutex> recordLock(record->guard);
        record->reset = true;
        record->snapshot.reading = {};
        record->history = {};
    }
}
} // namespace MatrixMeters
