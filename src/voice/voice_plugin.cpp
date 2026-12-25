#include "deep.h"
#include <algorithm>
#include <cmath>
#include <lv2/core/lv2.h>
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
