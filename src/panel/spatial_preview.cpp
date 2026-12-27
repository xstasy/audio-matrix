#include "spatial_preview.h"
#include "output_devices.h"
#include "../layout.h"

#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QThread>
#include <QThreadPool>
#include <QtEndian>
#include <atomic>
#include <pulse/pulseaudio.h>
#include <utility>

namespace spatial {
namespace {
constexpr int rate = 48000;
constexpr int blockFrames = rate / 25; // Bound work per cancellation check to 40 ms of audio.
constexpr float pi = 3.14159265f;
bool sceneSound(TestSound sound) {
    return sound == TestSound::Stereo || sound == TestSound::Surround;
}
bool physicalRoute(int route) {
    if (route < 0 || route >= MatrixLayout::MaxBuses * 3 || route % 3 == 2) return false;
    const auto config = MatrixLayout::load();
    return config.enabled(route % 3) && config.bySlot(route / 3).slot >= 0;
}
} // namespace

namespace preview {
QByteArray target(int route, const OutputDevices &devices) {
    if (!physicalRoute(route) || devices.selected.size() != 2)
        return {};
    const auto &name = devices.selected[route % 3];
    if ((!name.startsWith("alsa_output.") && !name.startsWith("bluez_output.")) ||
        !devices.choices.contains(name))
        return {};
    return name.toUtf8();
}

Example::Example() {
    QFile file(":/spatial/voice.pcm");
    if (file.open(QIODevice::ReadOnly))
        voice = file.readAll();
}

void Example::configure(TestSound type, int speaker, const Kernel &kernel) {
    const bool sceneMode = sceneSound(type);
    // Preserve the timeline for instant A/B changes between the two mixes.
    if (!next.seq || (type != sound && !(sceneMode && sceneSound(sound)))) {
        frame = 0;
        seed = 1291;
        mix = type == TestSound::Stereo ? 1.f : 0.f;
        renderer = {};
        std::fill_n(low, 8, 0.f);
        std::fill_n(drops, 8, 0.f);
        sole = 0;
        next.seq = 0;
    }
    sound = type;
    selected = std::clamp(speaker, 0, 7);
    next.kernel = kernel;
    if (!sceneMode) {
        // A speaker test must never synthesize extra speakers.
        next.kernel.room = 0;
        next.kernel.upmix = Upmix::Adaptive;
    }
    next.seq += 2;
    if (next.seq == 2) {
        renderer.prepare(renderer.current, next.kernel);
        renderer.version = next.seq;
    }
}

float Example::noise() {
    seed = seed * 1664525u + 1013904223u;
    return float(seed >> 8) / 8388608.f - 1.f;
}

Frame Example::scene() {
    Frame in{};
    // Independent rain beds with sparse, short splashes on each side.
    for (int i : {0, 1, 4, 5, 6, 7}) {
        float x = noise();
        low[i] += .21f * (x - low[i]);
        drops[i] = x > .9997f ? .019f : drops[i] * .996f;
        in[i] = .004f * low[i] + (.0015f + drops[i]) * (x - low[i]);
    }

    const int word = int(frame) - rate / 3;
    if (word >= 0 && word < voice.size() / 2)
        in[2] = qFromLittleEndian<qint16>(voice.constData() + 2 * word) * (.125f / 32768.f);

    // Alternating heel strikes, sole slap and grit. The walker passes the
    // listener on the left, crosses behind them and returns on the right.
    constexpr int path[] = {0, 0, 6, 6, 4, 4, 5, 5, 7, 7, 1, 1};
    const int walk = int(frame) - 2 * rate;
    if (walk >= 0 && walk < 6 * rate) {
        int step = walk / (rate / 2);
        float t = float(walk % (rate / 2)) / rate - (step % 2 ? .032f : 0.f);
        if (t >= 0) {
            float pitch = step % 2 ? 107.f : 92.f;
            float heel = std::exp(-32 * t) * std::min(1.f, t * 1000);
            float toe = std::max(0.f, t - .072f);
            float scuff = std::exp(-19 * toe) * std::min(1.f, toe * 280);
            float x = noise();
            sole += .16f * (x - sole);
            in[path[step]] += heel * (.049f * std::sin(2 * pi * t * (pitch - 130 * t)) + .052f * sole) +
                              scuff * (.068f * sole + .012f * x);
            in[3] = heel * .041f * std::sin(2 * pi * 63 * t);
        }
    }

    // Match the default surround gain for the side and rear stems. A single
    // fixed mix keeps A/B comparisons stable while the user adjusts distance.
    const float goal = sound == TestSound::Stereo ? 1.f : 0.f;
    mix += std::clamp(goal - mix, -1.f / 960, 1.f / 960);
    for (int ear = 0; ear < 2; ++ear)
        in[ear] += mix * (.7071f * in[2] + .35f * in[3] + .83f * (in[4 + ear] + in[6 + ear]));
    for (int i = 2; i < 8; ++i)
        in[i] *= 1.f - mix;

    // Soften the seam when the eight-second scene repeats.
    const float envelope = std::min({1.f, frame / 2400.f, (8 * rate - frame) / 2400.f});
    for (auto &sample : in)
        sample *= envelope;
    return in;
}

Frame Example::input() {
    Frame in{};
    if (sceneSound(sound)) {
        in = scene();
        frame = (frame + 1) % (8 * rate);
        return in;
    }

    // A broadband, gently pulsed source carries both timing and spectral cues.
    low[0] += .4f * (noise() - low[0]);
    const float pulse = .5f - .5f * std::cos(2 * pi * float(frame % rate) / rate);
    if (sound == TestSound::Speaker) {
        in[selected] = pulse * (selected == 3 ? .089f * std::sin(2 * pi * 72 * float(frame % rate) / rate)
                                              : .065f * low[0]);
    } else {
        // Constant power between neighboring positions, starting straight ahead.
        constexpr int ring[] = {2, 1, 7, 5, 4, 6, 0, 2};
        int side = frame / rate;
        float angle = .5f * pi * float(frame % rate) / rate;
        float signal = (.033f + .029f * pulse) * low[0];
        in[ring[side]] = signal * std::cos(angle);
        in[ring[side + 1]] = signal * std::sin(angle);
    }
    frame = (frame + 1) % (7 * rate);
    return in;
}

void Example::render(float *stereo, int count, Frame &peak) {
    renderer.begin(next);
    for (int n = 0; n < count; ++n) {
        auto in = input();
        float left, right;
        renderer.process(in.data(), left, right, peak.data());
        for (float sample : {left, right})
            *stereo++ = std::isfinite(sample) ? std::clamp(sample, -.125f, .125f) : 0.f;
    }
}
} // namespace preview

namespace {
// Everything Pulse-related runs on one worker. Never use a default device,
// even temporarily while waiting for the requested output to appear.
struct Output {
    pa_mainloop *loop = pa_mainloop_new();
    pa_context *context = pa_context_new(pa_mainloop_get_api(loop), "Audio Matrix spatial preview");
    pa_stream *stream = nullptr;
    QByteArray bus, device;
    uint32_t busIndex = PA_INVALID_INDEX, sink = PA_INVALID_INDEX;
    bool failed = false;

    ~Output() {
        if (stream) {
            pa_stream_disconnect(stream);
            pa_stream_unref(stream);
        }
        if (context) {
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        pa_mainloop_free(loop);
    }

    static void inspect(pa_context *, const pa_sink_input_info *info, int end, void *data) {
        auto &out = *static_cast<Output *>(data);
        if (end) {
            if (end < 0 || out.busIndex == PA_INVALID_INDEX)
                out.failed = true;
            return;
        }
        if (out.bus == pa_proplist_gets(info->proplist, "node.name")) {
            out.busIndex = info->index;
            if (out.sink != PA_INVALID_INDEX && out.sink != info->sink)
                out.failed = true;
            out.sink = info->sink;
        }
    }

    // An output swap can leave the old device connected. Follow the bus only
    // to detect the change, never to move or restart this stream on its own.
    static void changed(pa_context *ctx, pa_subscription_event_type_t event, uint32_t id, void *data) {
        auto &out = *static_cast<Output *>(data);
        if (id != out.busIndex)
            return;
        if ((event & PA_SUBSCRIPTION_EVENT_TYPE_MASK) == PA_SUBSCRIPTION_EVENT_REMOVE)
            out.failed = true;
        else if (auto op = pa_context_get_sink_input_info(ctx, id, inspect, data))
            pa_operation_unref(op);
        else
            out.failed = true;
    }

    bool connectStream() {
        pa_context_set_subscribe_callback(context, changed, this);
        auto sub = pa_context_subscribe(
            context, PA_SUBSCRIPTION_MASK_SINK_INPUT,
            [](auto *, int ok, void *p) {
                if (!ok)
                    static_cast<Output *>(p)->failed = true;
            },
            this);
        if (!sub)
            return false;
        pa_operation_unref(sub);
        auto query = pa_context_get_sink_input_info_list(context, inspect, this);
        if (!query)
            return false;
        pa_operation_unref(query);

        const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, rate, 2};
        auto props = pa_proplist_new();
        pa_proplist_sets(props, "node.name", "matrix_spatial_preview");
        pa_proplist_sets(props, "node.dont-fallback", "true");
        pa_proplist_sets(props, "node.dont-reconnect", "true");
        pa_proplist_sets(props, "node.dont-move", "true");
        stream = pa_stream_new_with_proplist(context, "Spatial preview", &spec, nullptr, props);
        pa_proplist_free(props);
        if (!stream)
            return false;
        pa_stream_set_moved_callback(
            stream, [](auto *, void *p) { static_cast<Output *>(p)->failed = true; }, this);
        pa_buffer_attr buffer{UINT32_MAX, uint32_t(pa_usec_to_bytes(50000, &spec)), UINT32_MAX, UINT32_MAX,
                              UINT32_MAX};
        const auto flags = pa_stream_flags_t(PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY);
        return pa_stream_connect_playback(stream, device, &buffer, flags, nullptr, nullptr) == 0;
    }

    // Returns a bounded number of writable frames, or -1 on failure.
    int poll() {
        int result;
        for (int n = 0; n < 16; ++n) {
            int pending = pa_mainloop_iterate(loop, 0, &result);
            if (pending < 0 || failed)
                return -1;
            if (!pending)
                break;
        }
        auto state = pa_context_get_state(context);
        if (state != PA_CONTEXT_READY)
            return PA_CONTEXT_IS_GOOD(state) ? 0 : -1;
        if (!stream && !connectStream())
            return -1;
        auto status = pa_stream_get_state(stream);
        if (status != PA_STREAM_READY)
            return PA_STREAM_IS_GOOD(status) ? 0 : -1;
        if (sink == PA_INVALID_INDEX)
            return 0;
        if (device != pa_stream_get_device_name(stream) || sink != pa_stream_get_device_index(stream))
            return -1;
        const size_t bytes = pa_stream_writable_size(stream);
        return bytes == size_t(-1) ? -1 : int(std::min<size_t>(bytes / (2 * sizeof(float)), blockFrames));
    }
};
} // namespace

struct Preview::Playback {
    int route;
    std::atomic_bool running{true};
    QMutex mutex;
    QString message;
    preview::Frame peaks{};
    TestSound sound;
    int selected;
    Kernel kernel;
    bool dirty = true;

    void fail(const QString &reason) {
        QMutexLocker lock(&mutex);
        message = reason;
        running = false;
    }

    void run() {
        if (!running)
            return;
        auto devices = OutputDeviceClient().list();
        if (!running)
            return;
        Output out;
        if (devices)
            out.device = preview::target(route, *devices);
        if (out.device.isEmpty())
            return fail("Selected output unavailable.");
        out.bus = MatrixLayout::load().bySlot(route / 3).endpoint().toUtf8()
                  + (route % 3 ? "_spdif_out" : "_maxwell_out");
        if (!out.context || pa_context_connect(out.context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0)
            return fail("Audio service unavailable.");

        preview::Example example;
        QElapsedTimer lastWrite;
        lastWrite.start();
        while (running && lastWrite.elapsed() < 3000) {
            int count = out.poll();
            if (count < 0)
                break;
            if (count) {
                {
                    QMutexLocker lock(&mutex);
                    if (dirty) {
                        example.configure(sound, selected, kernel);
                        dirty = false;
                    }
                }
                float samples[blockFrames * 2];
                preview::Frame peak{};
                example.render(samples, count, peak);
                if (!running || pa_stream_write(out.stream, samples, count * 2 * sizeof(float), nullptr, 0,
                                                PA_SEEK_RELATIVE) < 0)
                    break;
                lastWrite.restart();
                QMutexLocker lock(&mutex);
                for (int i = 0; i < 8; ++i)
                    peaks[i] = std::max(peaks[i], peak[i]);
            }
            QThread::msleep(4);
        }
        if (running)
            fail("Output changed or unavailable. Preview stopped.");
    }
};

Preview::Preview(QObject *parent) : QObject(parent) {}
Preview::~Preview() {
    stop();
}

void Preview::start(int route, TestSound sound, int selected, const Kernel &kernel) {
    // Reuse the verified connection on the same route. The worker owns all
    // generator state and applies changes at the next audio block boundary.
    if (active() && playback->route == route) {
        QMutexLocker lock(&playback->mutex);
        playback->peaks = {};
        playback->sound = sound;
        playback->selected = selected;
        playback->kernel = kernel;
        playback->dirty = true;
        return;
    }
    stop();
    playback = std::make_shared<Playback>();
    if (!physicalRoute(route))
        return playback->fail("Choose A0 or A1 for a preview.");
    playback->route = route;
    playback->sound = sound;
    playback->selected = selected;
    playback->kernel = kernel;
    QThreadPool::globalInstance()->start([job = playback] { job->run(); });
}

void Preview::updateKernel(const Kernel &kernel, int selected) {
    if (active()) {
        QMutexLocker lock(&playback->mutex);
        playback->kernel = kernel;
        playback->selected = selected;
        playback->dirty = true;
    }
}

void Preview::stop() {
    if (playback) {
        playback->running = false;
        playback.reset();
    }
}

bool Preview::active() const {
    return playback && playback->running;
}

std::array<float, 8> Preview::takePeaks() {
    if (!active())
        return {};
    QMutexLocker lock(&playback->mutex);
    return std::exchange(playback->peaks, {});
}

QString Preview::error() const {
    if (!playback)
        return {};
    QMutexLocker lock(&playback->mutex);
    return playback->message;
}
} // namespace spatial
