#pragma once

#include <algorithm>

namespace voice {
// RNNoise supplies one speech score per 10 ms frame, even in bypass.
struct VoiceGate {
    static constexpr int defaultPercent = 95;
    static constexpr int maxPercent = 99;
    static constexpr float threshold(float percent) {
        return std::clamp(percent, 0.f, float(maxPercent)) / 100.f;
    }

    // The DeepFilterNet 0.5.6 mono plugin buffers two more frames
    // than the gate alone. Open as soon as speech is detected to keep
    // soft onsets, but let the delayed word ending through before closing.
    static constexpr int deepDelay = 2;
    int remaining = 0;
    float gain = -1;

    void frame(float probability, float threshold) {
        if (probability > threshold)
            remaining = 1 + 20 + deepDelay; // This frame plus a 200 ms hold.
        else if (remaining)
            --remaining;
    }

    float process(float sample, bool enabled, bool includesDeep) {
        const bool pass = !enabled || remaining > (includesDeep ? 0 : deepDelay);
        // Start closed when enabled. Fade in over 2 ms and out over 5 ms,
        // reaching exact silence or unity even across short graph blocks.
        if (gain < 0)
            gain = float(pass);
        gain = std::clamp(gain + (pass ? 1.f / 96 : -1.f / 240), 0.f, 1.f);
        return sample * gain;
    }
};
} // namespace voice
