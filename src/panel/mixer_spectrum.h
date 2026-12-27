#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// L/R widths, 0..1 for -80..0 dBFS. Rows run from 20 Hz to 20 kHz logarithmically.
using SpectrumFrame = std::array<std::array<float, 512>, 2>;

class MixerSpectrum {
  public:
    // The mixer's passive streams deliver interleaved 48 kHz floats.
    void collect(const float *interleaved, std::size_t frames, int channels);
    bool advance(std::array<float, 2> scale, std::int64_t elapsedMs, bool extraBass);
    const SpectrumFrame &frame() const { return display; }
    void reset();

  private:
    static constexpr std::size_t capacity = 8192;
    bool measure(int channel, bool extraBass, SpectrumFrame::value_type &levels);

    std::array<std::array<float, capacity>, 2> audio{};
    std::array<std::size_t, 2> valid{}, silent{};
    std::size_t head = 0, pending = 0;
    std::int64_t idleMs = 0;
    int channelCount = 0;
    bool lit = false;
    SpectrumFrame display{};
};
