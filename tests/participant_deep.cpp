// Expose a descriptor only once to catch repeated or concurrent discovery.
#include "ladspa_abi.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <unistd.h>

namespace {
std::atomic<int> active{0};
std::atomic_flag initializing = ATOMIC_FLAG_INIT;
struct Processor {
    float *ports[10]{};
};
}

extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    static std::atomic<bool> discovered{false};
    static const bool mono = std::getenv("MATRIX_TEST_DEEP_MONO");
    static const ladspa::Descriptor descriptor{
        9822, mono ? "deep_filter_mono" : "deep_filter_stereo", 0, "Test denoiser", "Test", "",
        mono ? 8u : 10u, nullptr, nullptr, nullptr, nullptr,
        [](const ladspa::Descriptor *, unsigned long) -> void * {
            // Fail overlapping setup and multiple handles, even sequential ones.
            if (initializing.test_and_set())
                return nullptr;
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
            ++active;
            return new Processor;
        },
        [](void *data, unsigned long port, float *buffer) {
            auto *p = static_cast<Processor *>(data);
            if (port < 10) p->ports[port] = buffer;
        },
        [](void *) { initializing.clear(); },
        [](void *data, unsigned long count) {
            auto *p = static_cast<Processor *>(data);
            // Terminate only the isolated test denoiser, once, mid-call.
            const auto trip = std::getenv("MATRIX_TEST_DEEP_EXIT");
            if (active != 1 || (trip && unlink(trip) == 0))
                std::_Exit(42);
            const int channels = mono ? 1 : 2;
            if (*p->ports[2 * channels + 1] != -10) std::_Exit(43);
            for (int k = 0; k < channels; ++k)
                std::copy_n(p->ports[k], count, p->ports[k + channels]);
        },
        nullptr, nullptr, nullptr,
        [](void *data) {
            delete static_cast<Processor *>(data);
            --active;
        }};
    return index != (mono ? 0u : 1u) || discovered.exchange(true) ? nullptr : &descriptor;
}
