#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

struct Peaks {
    using Pair = std::array<float, 2>;
    Pair incoming{};
    Pair level{-72, -72};
    Pair hold{-72, -72};
    std::array<int, 2> ticks{};

    void collect(const float *samples, size_t frames, int channels) {
        // The processed microphone is mono. Mirror it on both rails.
        for (size_t i = 0; i < frames; ++i, samples += channels) {
            incoming[0] = std::max(incoming[0], std::abs(samples[0]));
            incoming[1] = std::max(incoming[1], std::abs(samples[channels - 1]));
        }
    }

    void advance() {
        for (int k = 0; k < 2; ++k) {
            level[k] = std::max(level[k] - 2.7f, 20.f * std::log10(std::max(.00025f, incoming[k])));
            incoming[k] = 0;
            if (level[k] >= hold[k]) {
                hold[k] = level[k];
                ticks[k] = 22;
            } else if (ticks[k] > 0) {
                --ticks[k];
            } else {
                hold[k] = std::max(level[k], hold[k] - 1.5f);
            }
        }
    }
};
