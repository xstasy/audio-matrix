#pragma once
#include <cmath>

namespace Viz {
// The GPU lettering and painted sleeve use the same clock and corner offset.
struct TrackMotion {
    float phase, depth, lift, tilt;

    TrackMotion(float time, float beat, bool right) {
        phase = time * .98f + (right ? 1.75f : 0.f);
        depth = .5f - .5f * std::cos(phase);
        lift = 2.6f * std::sin(phase * .83f) + 2.f * depth + 1.4f * beat;
        tilt = std::sin(phase * .66f);
    }
};
} // namespace Viz
