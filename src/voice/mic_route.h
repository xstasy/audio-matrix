#pragma once
#include <atomic>

namespace voice {
// One Voice Mic per graph host. The PipeWire registry owns the route,
// and the two 48 kHz LADSPA instances exchange controls once per block.
struct MicRoute {
    std::atomic<bool> direct{false}, effects{false}, muted{false}, effectsMuted{false};
    std::atomic<float> ceiling{0};
    bool split = false; // Set by the host before loading either filter.
};
using GetMicRoute = MicRoute *(*)();
} // namespace voice
