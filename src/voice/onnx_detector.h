#pragma once
#include "vocal_detector.h"
namespace cues {
class OnnxDetector {
  public:
    explicit OnnxDetector(Model);
    ~OnnxDetector();
    bool ready() const;
    void reset();
    bool predict(const float *mel, Scores &out);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace cues
