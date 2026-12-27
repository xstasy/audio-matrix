#pragma once

#include <array>

namespace Viz {
// Spectra are logarithmic, 20 Hz to 20 kHz. Waveforms are chronological,
// signed samples. All other values are in [0,1].
struct Frame {
    static constexpr int bands = 512;
    std::array<float, bands> left{}, right{}, rise{};
    std::array<float, 512> waveL{}, waveR{};
    float level = 0, bass = 0, mid = 0, high = 0, beat = 0, peakL = 0, peakR = 0;
};
} // namespace Viz
