#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

struct Peaks {
    using Pair = std::array<float, 2>;
    Pair incoming{};
    Pair level{-72, -72};
    Pair hold{-72, -72};
    std::array<std::int64_t, 2> holdRemainingMs{};

    void collect(const float *samples, size_t frames, int channels) {
        // The processed microphone is mono. Mirror it on both rails.
        for (size_t i = 0; i < frames; ++i, samples += channels) {
            incoming[0] = std::max(incoming[0], std::abs(samples[0]));
            incoming[1] = std::max(incoming[1], std::abs(samples[channels - 1]));
        }
    }

    void advance(Pair scale = {1.f, 1.f}, std::int64_t elapsedMs = 25) {
        for (int k = 0; k < 2; ++k) {
            if (scale[k] == 0) {
                incoming[k] = 0;
                level[k] = hold[k] = -72;
                holdRemainingMs[k] = 0;
                continue;
            }
            const float peak = incoming[k] * scale[k];
            level[k] = std::max(level[k] - .108f * elapsedMs, 20.f * std::log10(std::max(.00025f, peak)));
            incoming[k] = 0;
            if (level[k] >= hold[k]) {
                hold[k] = level[k];
                holdRemainingMs[k] = 550;
            } else {
                const auto heldMs = std::min(holdRemainingMs[k], elapsedMs);
                holdRemainingMs[k] -= heldMs;
                hold[k] = std::max(level[k], hold[k] - .06f * (elapsedMs - heldMs));
            }
        }
    }
};
