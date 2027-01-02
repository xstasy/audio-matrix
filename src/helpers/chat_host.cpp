#include "chat_host.h"
#include "../chat_settings.h"
#include "../eq.h"
#include "../voice/chat_bridge.h"
#include "../voice/participant_dsp.h"
#include <QCoreApplication>
#include <QLibrary>
#include <QTimer>
#include <speex/speex_resampler.h>
#include <atomic>
#include <chrono>

namespace chat {
namespace {
// Only enabled Chat outputs go through the 48 kHz voice processor. Use
// separate resampler history per send when the graph follows another rate.
struct Stream {
    unsigned rate;
    ParticipantDsp dsp;
    std::atomic<float> ceiling{0};
    using State = std::unique_ptr<SpeexResamplerState, decltype(&speex_resampler_destroy)>;
    State down{nullptr, speex_resampler_destroy}, up{nullptr, speex_resampler_destroy};
    float converted[2][1536]{}, back[2][256]{};
    unsigned pending = 0;
    bool paused = false;
    std::chrono::steady_clock::time_point last{};
    explicit Stream(unsigned hz) : rate(hz) {
        if (rate != 48000) {
            down.reset(speex_resampler_init(2, rate, 48000, 5, nullptr));
            up.reset(speex_resampler_init(2, 48000, rate, 5, nullptr));
        }
    }
    bool valid() const { return rate == 48000 || (up && down); }
    void configure(const QJsonObject &profile) {
        dsp.configure(profile);
        ceiling = profile["limiter"].toBool() ? std::pow(10., profile["ceiling"].toDouble() / 20.) : 0.;
    }
    void process(float *l, float *r, unsigned count, bool muted, bool reset) {
        auto now = std::chrono::steady_clock::now();
        if (reset || paused != muted || now - last > std::chrono::milliseconds(100)) {
            pending = 0;
            if (down)
                speex_resampler_reset_mem(down.get());
            if (up)
                speex_resampler_reset_mem(up.get());
            dsp.resetCues();
        }
        last = now;
        paused = muted;
        if (muted) {
            std::fill_n(l, count, 0.f);
            std::fill_n(r, count, 0.f);
            return;
        }
        if (rate == 48000)
            return dsp.process(l, r, count);
        // At 8..192 kHz 192 input samples produce at most 1152 model
        // samples. Carry fractional round-trip output across callbacks.
        const float peak = ceiling.load();
        for (unsigned offset = 0; offset < count;) {
            unsigned n = std::min(192u, count - offset);
            float *channels[] = {l + offset, r + offset};
            spx_uint32_t frames = 0, produced = 0;
            for (int ch = 0; ch < 2; ++ch) {
                spx_uint32_t input = n;
                frames = std::size(converted[ch]);
                speex_resampler_process_float(down.get(), ch, channels[ch], &input, converted[ch], &frames);
            }
            if (frames)
                dsp.process(converted[0], converted[1], frames);
            for (int ch = 0; ch < 2; ++ch) {
                spx_uint32_t input = frames;
                produced = std::size(back[ch]) - pending;
                speex_resampler_process_float(up.get(), ch, converted[ch], &input, back[ch] + pending,
                                              &produced);
                unsigned total = pending + produced, copy = std::min(total, n);
                std::copy_n(back[ch], copy, channels[ch]);
                // Interpolation after the 48 kHz limiter can create new peaks.
                if (peak)
                    for (unsigned i = 0; i < copy; ++i)
                        channels[ch][i] = std::clamp(channels[ch][i], -peak, peak);
                std::fill(channels[ch] + copy, channels[ch] + n, 0.f);
                std::copy_n(back[ch] + copy, total - copy, back[ch]);
            }
            pending = pending + produced > n ? pending + produced - n : 0;
            offset += n;
        }
    }
};
struct Lane {
    unsigned version = ~0u;
    unsigned rate = 0;
    std::unique_ptr<Stream> live, retired;
    std::atomic<Stream *> published{nullptr}, reader{nullptr};
    void apply(unsigned hz, float *l, float *r, unsigned n, bool mute, bool reset) {
        auto current = published.load();
        if (!current)
            return;
        reader = current;
        if (current == published.load() && hz == current->rate)
            current->process(l, r, n, mute, reset);
        reader = nullptr;
    }
    void refresh(int output, QSettings &store) {
        auto slot = status(output);
        if (!slot)
            return;
        const unsigned edit = slot->version();
        auto bank = eq::shared();
        const unsigned hz = bank ? eq::read(bank->sampleRates[3 + output]) : 0;
        if (retired && reader.load() != retired.get())
            retired.reset();
        if (version != edit || (hz && hz != rate)) {
            rate = hz ? hz : 48000;
            version = edit;
            store.sync();
            const auto p = profile(store.value(key(output)).toByteArray());
            const bool on = enabled(p);
            if (!on || !live || live->rate != rate) {
                auto next = on ? std::make_unique<Stream>(rate) : nullptr;
                if (next)
                    next->configure(p);
                published = next && next->valid() ? next.get() : nullptr;
                if (live && reader.load() == live.get())
                    retired = std::move(live);
                live = std::move(next);
            } else
                live->configure(p);
        }
        int error = !live ? 0 : !live->valid() ? 2 : !live->dsp.warnings().isEmpty() ? 1 : 0;
        slot->report(live ? live->dsp.cueModel() : -1, error);
    }
};
} // namespace
struct Host::Impl {
    QLibrary library;
    Bridge *bridge = nullptr;
    Lane lanes[3];
    QSettings store{QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Mixer"};
    QTimer timer;
    ~Impl() {
        if (bridge)
            *bridge = {};
    }
};
Host::Host() : impl(std::make_unique<Impl>()) {
    const auto dir = QCoreApplication::applicationDirPath();
    for (auto suffix : {"/voice.so", "/../lib/audio-matrix/voice.so", "/lv2/voice.lv2/voice.so"}) {
        auto path = QFileInfo(dir + suffix).canonicalFilePath();
        if (path.isEmpty())
            continue;
        impl->library.setFileName(path);
        auto get = reinterpret_cast<GetBridge>(impl->library.resolve("audio_matrix_chat_v1"));
        if (!get) {
            impl->library.unload();
            continue;
        }
        impl->bridge = get();
        *impl->bridge = {impl.get(), [](void *state, int output, unsigned rate, float *l, float *r, unsigned n,
                                        bool mute, bool reset) {
                             static_cast<Impl *>(state)->lanes[output].apply(rate, l, r, n, mute, reset);
                         }};
        refresh();
        QObject::connect(&impl->timer, &QTimer::timeout, &impl->timer, [this] { refresh(); });
        impl->timer.start(100);
        return;
    }
    qWarning("Chat effects unavailable in the loaded voice plugin.");
}
Host::~Host() = default;
void Host::refresh() {
    for (int i = 0; i < 3; ++i)
        impl->lanes[i].refresh(i, impl->store);
}
} // namespace chat
