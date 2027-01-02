#include "stream_gain.h"
#include "deep.h"
#include "cue_control.h"
#include "chat_bridge.h"
#include "delay.h"
#include "dynamics.h"
#include "mic_route.h"
#include "rnnoise_delay.h"
#include "speech_activity.h"
#include "voice_gate.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <lv2/core/lv2.h>
#include <string>
static chat::Bridge chatBridge{};
extern "C" chat::Bridge *audio_matrix_chat_v1() { return &chatBridge; }
static voice::MicRoute micRoute;
extern "C" voice::MicRoute *audio_matrix_mic_v1() { return &micRoute; }

struct Surround : eq::Processor {
    float *p[12]{};
    spatial::Renderer renderer;
    eq::StereoDelay delay;
    unsigned outputReset = 0, busReset = 0;
    bool startChat = true;
    explicit Surround(unsigned rate) : eq::Processor(rate), renderer(rate), delay(rate) {}
    static Surround *create(double rate) {
        return rate >= 8000 && rate <= 192000 ? new Surround(unsigned(rate)) : nullptr;
    }
    void run(unsigned frames) {
        const int id = std::clamp(int(*p[5]), 0, eq::PlaybackRoutes - 1);
        begin(id);
        delay.begin(bank, id, sampleRate, frames, *p[4] == 0);
        if (bank)
            renderer.begin(bank->spatialSlots[id]);
        auto *meter = bank ? &bank->spatialMeters[id] : nullptr;
        const unsigned lease = meter ? meter->requested() : 0;
        float peaks[8]{};
        for (unsigned i = 0; i < frames; i++, pos++) {
            const float input[] = {p[0][i], p[1][i], p[6][i],  p[7][i],
                                   p[8][i], p[9][i], p[10][i], p[11][i]};
            float left, right;
            renderer.process(input, left, right, lease ? peaks : nullptr);
            p[2][i] = process(left * *p[4], 0);
            p[3][i] = process(right * *p[4], 1);
        }
        // Chat is fixed at bus slot 1. Run its per-output effects on the
        // stereo mix, keeping the existing device alignment delay last.
        if (id / eq::Outputs == 1 && chatBridge.process && bank) {
            const int output = id % eq::Outputs;
            const unsigned a = eq::read(bank->outputReset[output]), b = eq::read(bank->busReset[1]);
            chatBridge.process(chatBridge.host, output, sampleRate, p[2], p[3], frames, *p[4] == 0,
                               startChat || a != outputReset || b != busReset);
            outputReset = a;
            busReset = b;
            startChat = false;
        }
        for (unsigned i = 0; i < frames; ++i)
            delay.process(p[2][i], p[3][i]);
        if (lease)
            meter->publish(lease, frames, renderer.current.enabled ? peaks : nullptr, *p[4]);
        end();
    }
};
struct Voice {
    eq::Processor eqp;
    Deep deep;
    cues::Control *control = cues::control();
    cues::Processor detector;
    cues::Settings config;
    unsigned seen = 0, muted = 0, discard = 0;
    bool restart = true;
    Voice(const char *path) : deep(path) {
        if (control) control->attach();
    }

    const unsigned rnFrames = voice::rnnoiseDelayFrames();
    float *p[13]{}, block[480]{}, clean[480]{}, dry[3][480]{};
    unsigned cursor = 0;
    int j = 0;
    float wet = -1, buffered = 0, strength = .5f, speech = 0;
    voice::Gate gate;
    voice::VoiceGate voiceGate;
    voice::Compressor compressor;
    voice::Limiter limiter;
    voice::SpeechActivity *activity = voice::speechActivity();
    DenoiseState *state = rnnoise_create(nullptr);
    ~Voice() {
        if (control) control->detach();
        rnnoise_destroy(state);
    }
    void run(unsigned n) {
        eqp.begin(eq::VoiceMic);
        const bool previous = config.enabled;
        if (control) control->read(config, seen);
        const float mix = !config.enabled ? std::clamp(*p[2], 0.f, 1.f) :
            config.background == cues::Filter::Off ? 0.f : config.strong ? 1.f : .5f;
        const int overrideDeep = config.enabled ? int(config.background == cues::Filter::Deep) : -1;
        const float threshold = voice::amplitude(*p[4]);
        const float slope = 1 - 1 / std::max(1.f, *p[7]);
        const float ceiling = voice::amplitude(std::min(*p[9], 0.f));
        // PipeWire maps the source volume to this port instead of applying
        // software gain downstream. Preserve attenuation after limiting.
        const float volume = micRoute.split ? (micRoute.muted.load() ? 0.f : 1.f)
                                            : (p[10] ? std::max(0.f, *p[10]) : 1.f);
        const float boost = std::max(1.f, volume), trim = std::min(1.f, volume);
        const bool light = mix > 0 && mix < 1;
        const bool gateOn = *p[3] > .5f, compress = *p[5] > .5f, limit = *p[8] > .5f;
        if (micRoute.split)
            micRoute.ceiling.store(limit ? ceiling : 0.f);
        const bool voiceOn = p[11] && *p[11] > .5f;
        const float voiceThreshold = voice::VoiceGate::threshold(p[12] ? *p[12] : voice::VoiceGate::defaultPercent);
        const bool buffer = mix > 0 || voiceOn;
        if (config.enabled || previous) {
            const unsigned serial = control->mute();
            const bool reset = serial != muted || !volume || restart;
            muted = serial;
            restart = false;
            const unsigned frames = mix > 0 ? rnFrames : voiceOn ? 2u : 0u;
            const bool usingDeep = overrideDeep == 1 && deep.blend.blend > .5f;
            detector.begin(config, reset, usingDeep ? 40 : frames * 10);
            control->status(config.enabled ? detector.activeModel() : -1);
            if (reset) discard = overrideDeep == 1 ? 1920 : frames * 480;
        }
        // A loud peak from before bypass must not duck a later quiet phrase.
        if (!compress)
            compressor = {};
        if (!limit)
            limiter = {};
        deep.light.store(light, std::memory_order_relaxed);
        if (wet < 0) {
            wet = mix > 0 ? 1 : 0;
            buffered = buffer ? 1 : 0;
            strength = mix;
        }
        for (unsigned i = 0; i < n; i++) {
            float x = p[0][i];
            if (config.enabled && !(muted & 1)) detector.feed(x);
            block[j] = x * 32768;
            // Voice gate alone keeps its 20 ms delay. Light must mix the
            // original sample from the exact frame RNNoise is returning.
            const float gateDry = dry[(cursor + 1) % 3][j];
            const float rnDry = rnFrames == 2 ? gateDry : dry[cursor][j];
            dry[cursor][j] = x;
            // Crossfade the delay separately so changing engines never mixes
            // undelayed speech into the gated signal.
            buffered = std::clamp(buffered + (buffer ? 1.f : -1.f) / 240, 0.f, 1.f);
            wet = std::clamp(wet + (mix > 0 ? 1.f : -1.f) / 240, 0.f, 1.f);
            x = (1 - buffered) * x + (buffered - wet) * gateDry;
            if (wet > 0) {
                // Light preserves more dry voice during speech and suppresses
                // more noise between phrases.
                const float target = light ? mix + .65f * (1 - mix) * (1 - speech) : 1.f;
                strength += (target - strength) * voice::rate(target < strength ? 4 : 35);
                const float rn = rnDry * (1 - strength) + clean[j] * (strength / 32768);
                x += wet * deep.mix(j, rn, overrideDeep);
            }
            // The new frame decision below applies to the next output sample.
            const float gated = gate.process(x, threshold);
            if (gateOn)
                x = gated;
            x = voiceGate.process(x, voiceOn, wet > 0 && deep.blend.blend > 0);
            if (++j == 480) {
                deep.frame(block);
                speech = std::clamp(rnnoise_process_frame(state, clean, block), 0.f, 1.f);
                voiceGate.frame(speech, voiceThreshold);
                if (activity)
                    activity->frame(speech, block);
                cursor = (cursor + 1) % 3;
                j = 0;
            }
            if (compress)
                x = compressor.process(x, *p[6], slope);
            x = eqp.process(x) * boost;
            eqp.pos++;
            if (limit && !micRoute.split)
                x = limiter.process(x, ceiling);
            if (config.enabled) {
                if (discard) {
                    x = 0;
                    --discard;
                }
                if (muted & 1) x = 0;
                else detector.render(x);
            }
            p[1][i] = x * trim;
        }
        eqp.end();
    }
};
extern "C" const LV2_Descriptor *lv2_descriptor(uint32_t index) {
    static LV2_Descriptor d = {"urn:local:routevoice",
                               [](auto, double rate, const char *path, auto) -> void * {
                                   return rate == 48000 ? new Voice(path) : nullptr;
                               },
                               [](void *h, uint32_t i, void *v) {
                                   auto &ports = static_cast<Voice *>(h)->p;
                                   if (i < std::size(ports))
                                       ports[i] = static_cast<float *>(v);
                               },
                               [](void *h) { static_cast<Voice *>(h)->restart = true; },
                               [](void *h, uint32_t n) { ((Voice *)h)->run(n); },
                               nullptr,
                               [](void *h) { delete (Voice *)h; },
                               nullptr};
    static LV2_Descriptor stereo = {
        "urn:local:matrixeq",
        [](auto, double rate, auto, auto) -> void * { return Surround::create(rate); },
        [](void *h, uint32_t i, void *v) {
            if (i < 12)
                ((Surround *)h)->p[i] = (float *)v;
        },
        nullptr,
        [](void *h, uint32_t n) { ((Surround *)h)->run(n); },
        nullptr,
        [](void *h) { delete (Surround *)h; },
        nullptr};
    return index == 1 ? &stereo : index ? nullptr : &d;
}

namespace {
struct MicOutput {
    float *p[5]{};
    voice::Limiter limiter;
    void run(unsigned frames) {
        const bool effects = micRoute.effects.load();
        const float ceiling = micRoute.ceiling.load();
        const bool muted = micRoute.muted.load() || (effects ? micRoute.effectsMuted.load() : !micRoute.direct.load());
        const float volume = muted ? 0.f : std::max(0.f, *p[4]);
        const float boost = std::max(1.f, volume), trim = std::min(1.f, volume);
        if (!ceiling || !volume) limiter = {};
        for (unsigned i = 0; i < frames; ++i) {
            float x = effects ? (p[1][i] + p[2][i]) * .5f : p[0][i];
            if (!std::isfinite(x) || !volume) x = 0;
            x *= boost;
            if (ceiling) x = limiter.process(x, ceiling);
            p[3][i] = x * trim;
        }
    }
};

template<class Processor>
void connectPort(void *handle, unsigned long index, float *samples) {
    auto &ports = static_cast<Processor *>(handle)->p;
    if (index < std::size(ports))
        ports[index] = samples;
}

void *createLadspaVoice(const ladspa::Descriptor *, unsigned long rate) {
    if (rate != 48000)
        return nullptr;
    Dl_info info{};
    if (!dladdr(reinterpret_cast<const void *>(&createLadspaVoice), &info))
        return nullptr;
    const std::string filename(info.dli_fname);
    const auto slash = filename.rfind('/');
    const std::string directory = slash == std::string::npos ? "." : filename.substr(0, slash);
    return new Voice(directory.c_str());
}

constexpr int audioIn = ladspa::input | ladspa::audio;
constexpr int audioOut = ladspa::output | ladspa::audio;
constexpr int controlIn = ladspa::input | ladspa::control;

constexpr const char *outputNames[] = {"direct", "left", "right", "out", "volume"};
constexpr int outputPorts[] = {audioIn, audioIn, audioIn, audioOut, controlIn};
constexpr ladspa::Hint outputHints[] = {{}, {}, {}, {}, {ladspa::bounded | ladspa::defaultOne, 0, 16}};

constexpr const char *voiceNames[] = {"in", "out", "noise", "gate", "threshold", "compress",
                                     "level", "ratio", "limit", "ceiling", "volume", "vad", "vadThreshold"};
constexpr int voicePorts[] = {audioIn, audioOut, controlIn, controlIn, controlIn, controlIn,
                              controlIn, controlIn, controlIn, controlIn, controlIn, controlIn, controlIn};
constexpr ladspa::Hint voiceHints[] = {{}, {}, {ladspa::bounded, 0, 1}, {ladspa::bounded, 0, 1},
    {ladspa::bounded, -80, 1}, {ladspa::bounded, 0, 1}, {ladspa::bounded, -80, 1},
    {ladspa::bounded, 0, 20}, {ladspa::bounded, 0, 1}, {ladspa::bounded, -80, 1},
    {ladspa::bounded | ladspa::defaultOne, 0, 16}, {ladspa::bounded | ladspa::defaultZero, 0, 1},
    {ladspa::bounded | ladspa::defaultMaximum, 0, voice::VoiceGate::maxPercent}};
static_assert(std::size(voiceNames) == std::size(voicePorts) && std::size(voicePorts) == std::size(voiceHints));

constexpr const char *eqNames[] = {"left", "right", "outL", "outR", "Mult", "route", "FC",
                                  "LFE", "RL", "RR", "SL", "SR"};
constexpr int eqPorts[] = {audioIn, audioIn, audioOut, audioOut, controlIn, controlIn,
                           audioIn, audioIn, audioIn, audioIn, audioIn, audioIn};
constexpr ladspa::Hint eqHints[] = {{}, {}, {}, {}, {ladspa::bounded, 0, 4},
    {ladspa::bounded, 0, eq::PlaybackRoutes - 1}, {}, {}, {}, {}, {}, {}};
}

extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    if (index == 2) return streamGainDescriptor();
    static const ladspa::Descriptor output{
        5134, "audio_matrix_mic_output", 0, "Audio Matrix Voice Mic output", "Audio Matrix", nullptr,
        std::size(outputPorts), outputPorts, outputNames, outputHints, nullptr,
        [](const ladspa::Descriptor *, unsigned long rate) -> void * {
            return rate == 48000 ? new MicOutput : nullptr;
        }, connectPort<MicOutput>, nullptr,
        [](void *h, unsigned long n) { static_cast<MicOutput *>(h)->run(n); },
        nullptr, nullptr, nullptr, [](void *h) { delete static_cast<MicOutput *>(h); }};
    if (index == 3) return &output;
    static const ladspa::Descriptor descriptors[] = {
        {5130, "audio_matrix_voice", 0, "Audio Matrix Voice", "Audio Matrix", nullptr,
         std::size(voicePorts), voicePorts, voiceNames, voiceHints, nullptr,
         createLadspaVoice, connectPort<Voice>, [](void *h) { static_cast<Voice *>(h)->restart = true; },
         [](void *handle, unsigned long samples) { static_cast<Voice *>(handle)->run(samples); },
         nullptr, nullptr, nullptr, [](void *handle) { delete static_cast<Voice *>(handle); }},
        {5131, "audio_matrix_eq", 0, "Audio Matrix EQ", "Audio Matrix", nullptr,
         std::size(eqPorts), eqPorts, eqNames, eqHints, nullptr,
         [](const ladspa::Descriptor *, unsigned long rate) -> void * {
             return Surround::create(rate);
         }, connectPort<Surround>, nullptr,
         [](void *handle, unsigned long samples) { static_cast<Surround *>(handle)->run(samples); },
         nullptr, nullptr, nullptr, [](void *handle) { delete static_cast<Surround *>(handle); }},
    };
    return index < std::size(descriptors) ? &descriptors[index] : nullptr;
}
