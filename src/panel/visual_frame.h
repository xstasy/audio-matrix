#pragma once

#include "visual_power.h"
#include <array>

namespace Viz {
inline constexpr std::array<int, 7> bandCounts{64, 128, 256, 512, 1024, 2048, 4096};
constexpr bool validBandCount(int count) {
    for (int option : bandCounts)
        if (option == count)
            return true;
    return false;
}

// Spectra are logarithmic, 20 Hz to 20 kHz. Waveforms are chronological,
// signed samples. Normalized levels, beat phase and confidence are in [0,1].
struct Frame {
    // Fixed storage keeps changes of fidelity allocation-free in the render loop.
    // Only the first 'bands' entries of each frequency array are active.
    int bands = 512;
    std::array<float, bandCounts.back()> left{}, right{}, rise{};
    std::array<float, 512> waveL{}, waveR{};
    float level = 0, bass = 0, mid = 0, high = 0, beat = 0, peakL = 0, peakR = 0;
    // The instantaneous attack above is independent of the estimated beat grid.
    float bpm = 0, beatPhase = 0, tempoConfidence = 0;
    FrequencyPower frequencies{};
};
} // namespace Viz
