// Expose a descriptor only once to catch repeated or concurrent discovery.
#include "ladspa_abi.h"
#include <algorithm>
#include <atomic>

namespace {
std::atomic<int> active{0};
struct Processor {
    float *input = nullptr, *output = nullptr;
};
}

extern "C" int active_processors() { return active.load(); }
extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    static std::atomic<bool> discovered{false};
    static const ladspa::Descriptor descriptor{
        9822, "deep_filter_mono", 0, "Test denoiser", "Test", "", 8, nullptr, nullptr, nullptr, nullptr,
        [](const ladspa::Descriptor *, unsigned long) -> void * {
            ++active;
            return new Processor;
        },
        [](void *data, unsigned long port, float *buffer) {
            auto *p = static_cast<Processor *>(data);
            if (port == 0) p->input = buffer;
            if (port == 1) p->output = buffer;
        },
        nullptr,
        [](void *data, unsigned long count) {
            auto *p = static_cast<Processor *>(data);
            std::copy_n(p->input, count, p->output);
        },
        nullptr, nullptr, nullptr,
        [](void *data) {
            delete static_cast<Processor *>(data);
            --active;
        }};
    return index || discovered.exchange(true) ? nullptr : &descriptor;
}
