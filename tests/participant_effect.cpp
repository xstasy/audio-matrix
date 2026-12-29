// A mono LV2 multiplier and LADSPA offset. Applying them in opposite orders
// must produce distinct signals, with both stereo channels kept separate.
#include "ladspa_abi.h"
#include <lv2/core/lv2.h>
#include <cmath>

struct Effect {
    float *audioIn, *audioOut, *parameter;
};
static void connect(void *instance, unsigned index, void *ptr) {
    auto *fx = static_cast<Effect *>(instance);
    auto *data = static_cast<float *>(ptr);
    if (index == 0)
        fx->audioIn = data;
    else if (index == 1)
        fx->audioOut = data;
    else if (index == 2)
        fx->parameter = data;
}
static void destroy(void *instance) { delete static_cast<Effect *>(instance); }
extern "C" const LV2_Descriptor *lv2_descriptor(uint32_t index) {
    static const LV2_Descriptor descriptor{"urn:matrix:test:multiply",
                                           [](const LV2_Descriptor *, double, const char *,
                                              const LV2_Feature *const *) -> void * { return new Effect{}; },
                                           connect,
                                           nullptr,
                                           [](void *instance, unsigned frames) {
                                               auto *fx = static_cast<Effect *>(instance);
                                               for (unsigned i = 0; i < frames; ++i)
                                                   fx->audioOut[i] = fx->audioIn[i] * *fx->parameter;
                                           },
                                           nullptr,
                                           destroy,
                                           nullptr};
    return index == 0 ? &descriptor : nullptr;
}
extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    using namespace ladspa;
    static const int ports[]{audio | input, audio | output, control | input};
    static const Hint hints[]{{}, {}, {bounded, -1, 1}};
    static const char *names[]{"In", "Out", "Offset"};
    static const Descriptor descriptor{
        9821,
        "matrix_test_add",
        0,
        "Test offset",
        "Audio Matrix",
        nullptr,
        3,
        ports,
        names,
        hints,
        nullptr,
        [](const Descriptor *, unsigned long) -> void * { return new Effect{}; },
        [](void *instance, unsigned long i, float *port) { connect(instance, i, port); },
        nullptr,
        [](void *instance, unsigned long frames) {
            auto *fx = static_cast<Effect *>(instance);
            for (unsigned i = 0; i < frames; ++i)
                fx->audioOut[i] = *fx->parameter == 1 ? NAN : fx->audioIn[i] + *fx->parameter;
        },
        nullptr,
        nullptr,
        nullptr,
        destroy};
    return index == 0 ? &descriptor : nullptr;
}
