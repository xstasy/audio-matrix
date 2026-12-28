#pragma once

#include <array>
#include <cmath>

namespace Viz {
// FFT power at the native bin spacing of the visualizer's two transforms.
// The 8192-sample transform supplies the bins below 246 Hz. Above that,
// use the 4096-sample transform for lower latency and fewer duplicate bins.
struct FrequencyPower {
    static constexpr int crossover = 42;
    static constexpr int offset = crossover / 2;
    static constexpr int count = 1708 + offset; // through 20 kHz at 48 kHz
    std::array<float, count> power{};

    static int bin(float hz) {
        const float index = hz * (8192.f / 48000);
        return std::lround(index < crossover ? index : index * .5f + offset);
    }
};
} // namespace Viz
