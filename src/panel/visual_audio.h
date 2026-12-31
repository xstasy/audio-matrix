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
// Only selected inputs have a history. Only the socket analyzer exports fresh blocks.
struct Block {
    // Borrowed until the next call into this analyzer.
    const float *stereo = nullptr;
    int frames = 0;
    std::int64_t first = 0;
    bool gap = false;
};

class Audio {
  public:
    Audio();
    ~Audio();
    void select(const QList<Input> &inputs, LevelMode mode, int bands = 512);
    void setSpectrumEnabled(bool enabled);
    bool selected(int index) const;
    bool empty() const;
    void clear(int index);
    void collect(int index, const float *data, size_t frames, int channels, std::array<float, 2> meterScale,
                 float fader, std::int64_t nowMs, bool includesVolume = false);
    Frame frame(std::int64_t nowMs, Block *block = nullptr);

  private:
    struct State;
    std::unique_ptr<State> state;
    int selectedBands = 512;
    bool spectrumEnabled = true;
};
} // namespace Viz
