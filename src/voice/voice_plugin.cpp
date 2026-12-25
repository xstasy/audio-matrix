#include <algorithm>
#include <cmath>
#include <lv2/core/lv2.h>
#include <rnnoise.h>
struct Voice {
    float *p[10]{}, block[480]{}, clean[480]{}, delayed[480]{}, dry[480]{};
    int j = 0, hold = 0;
    float env = 0, g = 0, c = 1, lim = 1;
    DenoiseState *state = rnnoise_create(nullptr);
    ~Voice() { rnnoise_destroy(state); }
    static float amp(float db) { return powf(10, db / 20); }
    void run(unsigned n) {
        float mix = *p[2], gate = amp(*p[4]), comp = amp(*p[6]), ceiling = amp(*p[9]);
        for (unsigned i = 0; i < n; i++) {
            float x = p[0][i];
            block[j] = x * 32768;
            if (mix > 0)
                x = (1 - mix) * dry[j] + mix * clean[j] / 32768;
            if (++j == 480) {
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
            lim = std::min(lim + (1 - lim) * .00035f, ceiling / std::max(.00001f, fabsf(x)));
            p[1][i] = *p[8] > .5 ? std::clamp(x * lim, -ceiling, ceiling) : x;
        }
    }
};
extern "C" const LV2_Descriptor *lv2_descriptor(uint32_t index) {
    static LV2_Descriptor d = {
        "urn:local:routevoice",
        [](auto, double rate, auto, auto) -> void * { return rate == 48000 ? new Voice : nullptr; },
        [](void *h, uint32_t i, void *v) {
            if (i < 10)
                ((Voice *)h)->p[i] = (float *)v;
        },
        nullptr,
        [](void *h, uint32_t n) { ((Voice *)h)->run(n); },
        nullptr,
        [](void *h) { delete (Voice *)h; },
        nullptr};
    return index ? nullptr : &d;
}
