#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Viz {
struct FrequencyPower;
}

// L/R widths, 0..1 for -80..0 dBFS. Rows run from 20 Hz to 20 kHz logarithmically.
template<std::size_t MaxBands> class StereoSpectrum {
  public:
    using Frame = std::array<std::array<float, MaxBands>, 2>;
    // The mixer's passive streams deliver interleaved 48 kHz floats.
    void collect(const float *interleaved, std::size_t frames, int channels);
    bool advance(std::array<float, 2> scale, std::int64_t elapsedMs, bool extraBass,
                 Viz::FrequencyPower *frequencies = nullptr);
    const Frame &frame() const { return display; }
    void reset();

  private:
    friend class VisualSpectrum;
    static constexpr std::size_t capacity = 8192;
    bool measure(int channel, bool extraBass, float *levels, Viz::FrequencyPower *frequencies);

    std::array<std::array<float, capacity>, 2> audio{};
    std::array<std::size_t, 2> valid{}, silent{};
    std::size_t head = 0, pending = 0;
    std::int64_t idleMs = 0;
    int channelCount = 0;
    int rows = 512;
    bool lit = false;
    Frame display{};
};

// Only the combined visualizer mix needs room for the higher resolutions.
using MixerSpectrum = StereoSpectrum<512>;
using SpectrumFrame = MixerSpectrum::Frame;

class VisualSpectrum : public StereoSpectrum<4096> {
  public:
    int bands() const { return rows; }
    void setBands(int count);
};
