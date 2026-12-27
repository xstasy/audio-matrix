#pragma once

#include "visual_frame.h"
#include <QList>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace Viz {
enum class LevelMode { Follow, Normalize, Independent };
struct Input {
    int index;
    float gainDb = 0;
};

// Owned by AudioSession. Collection and rendering run on the panel thread.
// Only selected inputs have a history. No samples leave this process.
class Audio {
  public:
    Audio();
    ~Audio();
    void select(const QList<Input> &inputs, LevelMode mode, int bands = 512);
    bool selected(int index) const;
    bool empty() const;
    void clear(int index);
    void collect(int index, const float *data, size_t frames, int channels, std::array<float, 2> meterScale,
                 float fader, std::int64_t nowMs, bool includesVolume = false);
    Frame frame(std::int64_t nowMs);

  private:
    struct State;
    std::unique_ptr<State> state;
    int selectedBands = 512;
};
} // namespace Viz
