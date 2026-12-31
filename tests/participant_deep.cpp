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
    float *input = nullptr, *output = nullptr;
};
}

extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    static std::atomic<bool> discovered{false};
    static const ladspa::Descriptor descriptor{
        9822, "deep_filter_mono", 0, "Test denoiser", "Test", "", 8, nullptr, nullptr, nullptr, nullptr,
        [](const ladspa::Descriptor *, unsigned long) -> void * {
            // The real plugin builds a shared model on cold start. Fail
            // overlapping setup, while still allowing two live handles.
            if (initializing.test_and_set())
                return nullptr;
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
            ++active;
            return new Processor;
        },
        [](void *data, unsigned long port, float *buffer) {
            auto *p = static_cast<Processor *>(data);
            if (port == 0) p->input = buffer;
            if (port == 1) p->output = buffer;
        },
        [](void *) { initializing.clear(); },
        [](void *data, unsigned long count) {
            auto *p = static_cast<Processor *>(data);
            // Terminate only the isolated test denoiser, once, mid-call.
            const auto trip = std::getenv("MATRIX_TEST_DEEP_EXIT");
            if (active != (std::getenv("MATRIX_TEST_DEEP_MONO") ? 1 : 2) || (trip && unlink(trip) == 0))
                std::_Exit(42);
            std::copy_n(p->input, count, p->output);
        },
        nullptr, nullptr, nullptr,
        [](void *data) {
            delete static_cast<Processor *>(data);
            --active;
        }};
    return index || discovered.exchange(true) ? nullptr : &descriptor;
}
