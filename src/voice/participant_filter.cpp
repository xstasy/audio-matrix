// The per-caller worker loads this stereo adapter in its own PipeWire context.
// Unmanaged instances (for example a plugin scanner) always produce silence.
#include "ladspa_abi.h"
#include <algorithm>
#include <atomic>

namespace {
using namespace ladspa;
using Render = void (*)(float *, float *, unsigned);
std::atomic<Render> render{nullptr};
struct Stereo {
    float *ports[4]{};
};
const int ports[] = {audio | input, audio | input, audio | output, audio | output};
const char *names[] = {"Left", "Right", "Out L", "Out R"};
const Hint hints[4]{};
const Descriptor adapter = {
    5133,
    "audio_matrix_participant",
    0,
    "Audio Matrix participant",
    "Audio Matrix",
    nullptr,
    4,
    ports,
    names,
    hints,
    nullptr,
    [](const Descriptor *, unsigned long rate) -> void * { return rate == 48000 ? new Stereo : nullptr; },
    [](void *handle, unsigned long index, float *p) { static_cast<Stereo *>(handle)->ports[index] = p; },
    nullptr,
    [](void *handle, unsigned long frames) {
        auto p = static_cast<Stereo *>(handle)->ports;
        if (auto fn = render.load(std::memory_order_acquire)) {
            for (int c = 0; c < 2; ++c)
                if (p[c] != p[c + 2])
                    std::copy_n(p[c], frames, p[c + 2]);
            fn(p[2], p[3], frames);
        } else {
            for (int c = 2; c < 4; ++c)
                std::fill_n(p[c], frames, 0.f);
        }
    },
    nullptr,
    nullptr,
    nullptr,
    [](void *handle) { delete static_cast<Stereo *>(handle); }};
} // namespace
extern "C" const ladspa::Descriptor *ladspa_descriptor(unsigned long index) {
    return index ? nullptr : &adapter;
}
extern "C" void audio_matrix_set_participant_renderer(Render callback) {
    render.store(callback, std::memory_order_release);
}
