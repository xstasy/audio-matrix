#pragma once
#include <array>
#include <memory>

namespace cues {
enum class Model { Q8, Q4, Int8, Fp16 };
inline bool optional(Model model) { return model == Model::Int8 || model == Model::Fp16; }
// Stable upstream class order, independent of display order.
enum Class { Laughter, Sigh, Cough, Throat, Sneeze, Sniff, Breathing, Music, Crying, Alert, Count };
using Frame = std::array<float, 320>; // 20 ms at 16 kHz
struct Scores {
    std::array<float, Count> cue{};
    float speech = 0;
};

// One stream per voice. Call only from the analysis worker.
class Detector {
  public:
    explicit Detector(Model);
    ~Detector();
    bool ready() const;
    void reset();
    Scores predict(const Frame &);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace cues
