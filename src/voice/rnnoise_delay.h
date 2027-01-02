#pragma once

#include <cmath>
#include <rnnoise.h>

namespace voice {
// RNNoise builds differ by one frame of lookahead. Measure the installed
// library once at setup, off the audio thread and on a separate state.
// Include the frame collected by the host before the first result is played.
inline unsigned rnnoiseDelayFrames() {
    static const unsigned frames = [] {
        auto *probe = rnnoise_create(nullptr);
        if (!probe)
            return 3u;
        float input[480]{16384.f}, output[480]{};
        rnnoise_process_frame(probe, output, input);
        input[0] = 0;
        rnnoise_process_frame(probe, output, input);
        const float early = std::abs(output[0]);
        rnnoise_process_frame(probe, output, input);
        rnnoise_destroy(probe);
        return early > std::abs(output[0]) ? 2u : 3u;
    }();
    return frames;
}
} // namespace voice
