#include "participant_dsp.h"
#include "../participant_profile.h"
#include "../cue_profile.h"
#include "participant_deep.h"
#include "dynamics.h"
#include "effect_host.h"
#include "meter_normalizer.h"
#include "rnnoise_delay.h"

namespace {
struct Denoiser {
    std::unique_ptr<DenoiseState, decltype(&rnnoise_destroy)> rn{rnnoise_create(nullptr), rnnoise_destroy};
    float input[480]{}, clean[480]{};
};
struct Denoisers {
    const unsigned rnFrames = voice::rnnoiseDelayFrames();
    Denoiser channels[2];
    std::unique_ptr<ParticipantDeep> deep;
    unsigned pos = 0;
    explicit Denoisers(bool useDeep) {
        if (useDeep)
            deep = std::make_unique<ParticipantDeep>();
    }
    unsigned delayMs() const {
        return deep && deep->usingDeep() ? 40 : rnFrames * 10;
    }
    unsigned maxDelaySamples() const {
        // Drain the longest path even if DeepFilterNet is currently using RNNoise.
        return deep ? 1920 : rnFrames * 480;
    }
    void run(float *left, float *right, unsigned frames) {
        if (!channels[0].rn || !channels[1].rn)
            return;
        float *audio[]{left, right};
        for (unsigned i = 0; i < frames; ++i) {
            for (int k = 0; k < 2; ++k) {
                auto &c = channels[k];
                const float x = audio[k][i];
                c.input[pos] = std::isfinite(x) ? std::clamp(x, -1.f, 1.f) * 32768.f : 0.f;
                const float rn = c.clean[pos] / 32768.f;
                audio[k][i] = deep ? deep->mix(k, pos, rn) : rn;
            }
            if (++pos == 480) {
                if (deep)
                    deep->frame(channels[0].input, channels[1].input);
                for (auto &c : channels)
                    rnnoise_process_frame(c.rn.get(), c.clean, c.input);
                pos = 0;
            }
        }
    }
};
struct Stage {
    QString id, uid;
    std::shared_ptr<Effects::Insert> plugin;
};

struct Chain {
    unsigned version = 1;
    std::shared_ptr<Denoisers> denoisers;
    cues::Settings config;
    std::shared_ptr<cues::Processor> detector;
    std::vector<Stage> stages;
    bool gate, compressor, limiter, normalize;
    float gateThreshold, threshold, slope, ceiling, target;
    eq::Curve curve{};
    explicit Chain(const QJsonObject &p, const Chain *previous)
        : gate(p["gate"].toBool()), compressor(p["compressor"].toBool()), limiter(p["limiter"].toBool()),
          normalize(p["normalize"].toBool()), gateThreshold(voice::amplitude(p["gateDb"].toDouble())),
          threshold(p["threshold"].toDouble()), slope(1.f - 1.f / p["ratio"].toDouble()),
          ceiling(voice::amplitude(p["ceiling"].toDouble())), target(p["target"].toDouble()) {
        curve.bypass = !p["eq"].toBool();
        curve.db = p["preamp"].toDouble();
        curve.count = 0;
        for (const QJsonValue b : p["bands"].toArray()) {
            curve.b[curve.count++] = {float(b["hz"].toDouble()), float(b["gain"].toDouble()),
                                      float(b["q"].toDouble()), float(b["type"].toDouble())};
        }
        config = cues::decode(p["vocalCues"].toObject());
        if (config.enabled)
            detector = previous && previous->detector ? previous->detector : std::make_shared<cues::Processor>();
        if (config.enabled ? config.background != cues::Filter::Off : p["denoise"] != "off") {
            const bool deep = config.enabled ? config.background == cues::Filter::Deep : p["denoise"] == "deep";
            if (previous && previous->denoisers && bool(previous->denoisers->deep) == deep)
                denoisers = previous->denoisers;
            else
                denoisers = std::make_shared<Denoisers>(deep);
        }
        for (const QJsonValue item : p["plugins"].toArray()) {
            if (!item["enabled"].toBool())
                continue;
            Stage stage{item["id"].toString(), item["uid"].toString(), {}};
            if (previous)
                for (const auto &old : previous->stages)
                    if (old.id == stage.id && old.uid == stage.uid)
                        stage.plugin = old.plugin;
            if (!stage.plugin)
                stage.plugin = std::make_shared<Effects::Insert>(stage.id, stage.uid);
            stage.plugin->update(item["params"].toObject());
            stages.push_back(std::move(stage));
        }
    }
};
} // namespace

struct ParticipantDsp::Impl {
    std::unique_ptr<Chain> live, retired;
    std::atomic<Chain *> published{nullptr}, reader{nullptr};
    std::atomic<bool> reset{false};
    unsigned seen = 0;
    // Only the audio thread accesses the following state.
    eq::Cascade equalizer;
    voice::Gate gates[2];
    voice::Compressor compressors[2];
    voice::Limiter limiters[2];
    MatrixMeters::Normalizer normalizer{2, -1, 0};
    bool normalized = false;

    bool silenced = false;
    unsigned discard = 0;
    void apply(Chain &c, float *left, float *right, unsigned frames, bool audible) {
        const unsigned version = c.version;
        if (version != seen) {
            equalizer.configure(c.curve, Effects::Rate);
            seen = version;
            if (!c.compressor)
                compressors[0] = compressors[1] = {};
            if (!c.limiter)
                limiters[0] = limiters[1] = {};
        }
        const bool restart = reset.exchange(false) || silenced != !audible;
        silenced = !audible;
        if (restart) {
            gates[0] = gates[1] = {};
            compressors[0] = compressors[1] = {};
            limiters[0] = limiters[1] = {};
            discard = c.denoisers ? c.denoisers->maxDelaySamples() : 0;
        }
        if (c.detector) {
            c.detector->begin(c.config, restart, c.denoisers ? c.denoisers->delayMs() : 0);
            if (audible)
                for (unsigned i = 0; i < frames; ++i) c.detector->feed(.5f * (left[i] + right[i]));
        }
        if (c.denoisers)
            c.denoisers->run(left, right, frames);
        float *channels[]{left, right};
        if (c.gate)
            for (int k = 0; k < 2; ++k)
                for (unsigned i = 0; i < frames; ++i)
                    channels[k][i] = gates[k].process(channels[k][i], c.gateThreshold);
        for (auto &stage : c.stages)
            stage.plugin->process(left, right, frames);
        if (c.compressor || !c.curve.bypass)
            for (int k = 0; k < 2; ++k)
                for (unsigned i = 0; i < frames; ++i) {
                    float &x = channels[k][i];
                    if (c.compressor)
                        x = compressors[k].process(x, c.threshold, c.slope);
                    x = equalizer.process(x, k);
                }
        if (c.normalize)
            normalizer.process(channels, channels, frames, Effects::Rate, c.target, 0);
        else if (normalized)
            normalizer.process(nullptr, channels, 0, Effects::Rate, c.target, 0, true);
        normalized = c.normalize;
        if (c.limiter)
            for (int k = 0; k < 2; ++k)
                for (unsigned i = 0; i < frames; ++i)
                    channels[k][i] = limiters[k].process(channels[k][i], c.ceiling);
        if (c.detector || discard)
            for (unsigned i = 0; i < frames; ++i) {
                if (!audible || discard) left[i] = right[i] = 0;
                if (discard) --discard;
                if (c.detector && audible) c.detector->render(left[i], &right[i]);
            }
    }
};

ParticipantDsp::ParticipantDsp() : impl(std::make_unique<Impl>()) {}
ParticipantDsp::~ParticipantDsp() = default;

bool ParticipantDsp::configure(const QJsonObject &profile) {
    if (!ParticipantProfile::valid(profile))
        return false;
    auto next = std::make_unique<Chain>(profile, impl->live.get());
    // At most one old chain can be in flight. Reclaim it on the control
    // thread, keeping plugin teardown, joins and allocation out of process().
    if (impl->live)
        next->version = impl->live->version + 1;
    impl->published.store(next.get());
    auto *held = impl->reader.load();
    if (held != impl->retired.get())
        impl->retired.reset();
    if (held && held == impl->live.get())
        impl->retired = std::move(impl->live);
    impl->live = std::move(next);
    return true;
}

void ParticipantDsp::resetCues() noexcept { impl->reset = true; }

int ParticipantDsp::cueModel() const {
    return impl->live && impl->live->detector ? impl->live->detector->activeModel() : -1;
}

void ParticipantDsp::process(float *left, float *right, unsigned frames, bool audible) noexcept {
    Chain *chain;
    do {
        chain = impl->published.load();
        impl->reader.store(chain);
    } while (chain != impl->published.load());
    if (chain)
        impl->apply(*chain, left, right, frames, audible);
    impl->reader.store(nullptr);
}

QStringList ParticipantDsp::warnings() const {
    QStringList warnings;
    if (auto *c = impl->live.get()) {
        if (cueModel() == -2)
            warnings << "Vocal Cues unavailable. Selective suppression bypassed.";
        if (auto noise = c->denoisers.get()) {
            if (!noise->channels[0].rn || !noise->channels[1].rn)
                warnings << "RNNoise unavailable. Noise suppression bypassed.";
            else if (noise->deep && !noise->deep->running)
                warnings << "DeepFilterNet unavailable. Using RNNoise.";
        }
        for (const auto &stage : c->stages)
            if (stage.plugin->failed())
                warnings << "Bypassed unavailable effect " + stage.id;
    }
    return warnings;
}
