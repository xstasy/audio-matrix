#include "deep.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <lv2/core/lv2.h>
#include <string>
#include <rnnoise.h>
struct Surround : eq::Processor {
    float *p[12]{};
    spatial::Renderer renderer;
    void run(unsigned frames) {
        const int id = std::clamp(int(*p[5]), 0, 11);
        begin(id);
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
        if (lease)
            meter->publish(lease, frames, renderer.current.enabled ? peaks : nullptr, *p[4]);
        end();
    }
};
struct Voice {
    eq::Processor eqp;
    Deep deep;
    Voice(const char *path) : deep(path) {}

    float *p[10]{}, block[480]{}, clean[480]{}, delayed[480]{}, dry[480]{};
    int j = 0, hold = 0;
    float env = 0, g = 0, c = 1, lim = 1;
    DenoiseState *state = rnnoise_create(nullptr);
    ~Voice() { rnnoise_destroy(state); }
    static float amp(float db) { return powf(10, db / 20); }
    void run(unsigned n) {
        eqp.begin(12);
        float mix = *p[2], gate = amp(*p[4]), comp = amp(*p[6]), ceiling = amp(*p[9]);
        deep.light.store(mix > 0 && mix < 1, std::memory_order_relaxed);
        for (unsigned i = 0; i < n; i++) {
            float x = p[0][i];
            block[j] = x * 32768;
            if (mix > 0)
                // Only RNNoise is aligned with the two-frame dry delay.
                x = deep.mix(j, (1 - mix) * dry[j] + mix * (clean[j] / 32768));
            if (++j == 480) {
                deep.frame(block);
                rnnoise_process_frame(state, clean, block);
                std::copy_n(delayed, 480, dry);
                for (int k = 0; k < 480; k++)
                    delayed[k] = block[k] / 32768;
                j = 0;
            }
            env = std::max(fabsf(x), env * .9994f);
            if (env > gate)
                hold = 5760;
            g += hold > 0 ? (1 - g) * .015f : -g * .0005f;
            if (hold > 0)
                --hold;
            if (*p[3] > .5)
                x *= g;
            float gain = env > comp ? powf(comp / env, 1 - 1 / *p[7]) : 1;
            c += (gain - c) * (gain < c ? .004f : .0002f);
            if (*p[5] > .5)
                x *= c;
            x = eqp.process(x);
            eqp.pos++;
            lim = std::min(lim + (1 - lim) * .00035f, ceiling / std::max(.00001f, fabsf(x)));
            p[1][i] = *p[8] > .5 ? std::clamp(x * lim, -ceiling, ceiling) : x;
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
                                   if (i < 10)
                                       ((Voice *)h)->p[i] = (float *)v;
                               },
                               nullptr,
                               [](void *h, uint32_t n) { ((Voice *)h)->run(n); },
                               nullptr,
                               [](void *h) { delete (Voice *)h; },
                               nullptr};
    static LV2_Descriptor stereo = {
        "urn:local:matrixeq",
        [](auto, double rate, auto, auto) -> void * { return rate == 48000 ? new Surround : nullptr; },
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

constexpr const char *voiceNames[] = {"in", "out", "noise", "gate", "threshold", "compress",
                                     "level", "ratio", "limit", "ceiling"};
constexpr int voicePorts[] = {audioIn, audioOut, controlIn, controlIn, controlIn, controlIn,
                              controlIn, controlIn, controlIn, controlIn};
constexpr ladspa::Hint voiceHints[] = {{}, {}, {ladspa::bounded, 0, 1}, {ladspa::bounded, 0, 1},
    {ladspa::bounded, -80, 1}, {ladspa::bounded, 0, 1}, {ladspa::bounded, -80, 1},
    {ladspa::bounded, 0, 20}, {ladspa::bounded, 0, 1}, {ladspa::bounded, -80, 1}};

constexpr const char *eqNames[] = {"left", "right", "outL", "outR", "Mult", "route", "FC",
                                  "LFE", "RL", "RR", "SL", "SR"};
constexpr int eqPorts[] = {audioIn, audioIn, audioOut, audioOut, controlIn, controlIn,
                           audioIn, audioIn, audioIn, audioIn, audioIn, audioIn};
constexpr ladspa::Hint eqHints[] = {{}, {}, {}, {}, {ladspa::bounded, 0, 4},
    {ladspa::bounded, 0, 12}, {}, {}, {}, {}, {}, {}};
}

extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    static const ladspa::Descriptor descriptors[] = {
        {5130, "audio_matrix_voice", 0, "Audio Matrix Voice", "Audio Matrix", nullptr,
         std::size(voicePorts), voicePorts, voiceNames, voiceHints, nullptr,
         createLadspaVoice, connectPort<Voice>, nullptr,
         [](void *handle, unsigned long samples) { static_cast<Voice *>(handle)->run(samples); },
         nullptr, nullptr, nullptr, [](void *handle) { delete static_cast<Voice *>(handle); }},
        {5131, "audio_matrix_eq", 0, "Audio Matrix EQ", "Audio Matrix", nullptr,
         std::size(eqPorts), eqPorts, eqNames, eqHints, nullptr,
         [](const ladspa::Descriptor *, unsigned long rate) -> void * {
             return rate == 48000 ? new Surround : nullptr;
         }, connectPort<Surround>, nullptr,
         [](void *handle, unsigned long samples) { static_cast<Surround *>(handle)->run(samples); },
         nullptr, nullptr, nullptr, [](void *handle) { delete static_cast<Surround *>(handle); }},
    };
    return index < std::size(descriptors) ? &descriptors[index] : nullptr;
}
