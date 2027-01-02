#pragma once
#include "vocal_detector.h"
#include <cstdint>

namespace cues {
// The low two bits report the working model even when an optional load failed.
inline constexpr int LoadFailed = 4;
enum class Overlap { Protect, Slight, Normal };
enum class Filter { Off, Rnnoise, Deep };
struct Settings {
    bool enabled = false, buffered = false, strong = false;
    Model model = Model::Q8;
    Overlap overlap = Overlap::Protect;
    Filter background = Filter::Rnnoise;
    unsigned selected = (1u << Cough) | (1u << Throat) | (1u << Sneeze) | (1u << Breathing);
    static constexpr int Mute = -61;
    std::array<int, Count> db{-12, -12, -18, -12, -18, -12, -12, -12, -12, -12};
    // A 20 ms block, 40 ms of lookahead and 20 ms scheduling margin.
    // Reuse the delay common to RNNoise and the DeepFilterNet fallback.
    int extraMs() const { return background == Filter::Off ? 80 : 60; }
};
struct Detection {
    unsigned sounds = 0;
    bool speech = false;
};
class EventTracker {
  public:
    Detection update(const Scores &);

  private:
    unsigned cough = 0, throat = 0;
};
float reduction(const Settings &, Detection);

class Processor {
  public:
    Processor();
    ~Processor();
    // One audio thread. Feed the unfiltered block before rendering the
    // corresponding processed block. All positions are in 48 kHz samples.
    void begin(const Settings &, bool reset = false, unsigned existingMs = 0) noexcept;
    void feed(float mono) noexcept;
    void render(float &left, float *right = nullptr) noexcept;
    int activeModel() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace cues
