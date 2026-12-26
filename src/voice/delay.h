#pragma once
#include "../eq.h"
#include <chrono>
#include <memory>

namespace eq {
// Per-send stereo delay, after spatial processing and EQ. Keep the samples
// private to the filter. Invalidating a queue takes constant time.
class StereoDelay {
    struct Frame {
        float left, right;
    };
    std::unique_ptr<Frame[]> line;
    unsigned length = 0, cursor = 0, filled = 0, outputReset = 0, busReset = 0;
    int route = -1;
    using Clock = std::chrono::steady_clock;
    Clock::time_point expected{};

  public:
    explicit StereoDelay(unsigned rate) : line(new Frame[(uint64_t(rate) * MaxDelayUs + 999999) / 1000000]) {}
    void begin(const Bank *b, int id, unsigned rate, unsigned frames, bool muted) {
        const int out = id % Outputs;
        const unsigned us = b ? std::min(read(b->delayUs[out]), MaxDelayUs) : 0;
        const auto next = unsigned((uint64_t(rate) * us + 500000) / 1000000);
        if (!next || muted) {
            length = cursor = filled = 0;
            return;
        }
        auto a = read(b->outputReset[out]), s = read(b->busReset[id / Outputs]);
        const auto now = Clock::now();
        // A suspended graph can resume with the same filter and device IDs.
        if (route != id || next != length || a != outputReset || s != busReset ||
            now > expected + std::chrono::milliseconds(50))
            cursor = filled = 0;
        expected = now + std::chrono::nanoseconds(uint64_t(frames) * 1000000000 / rate);
        route = id;
        length = next;
        outputReset = a;
        busReset = s;
    }
    void process(float &left, float &right) {
        if (!length)
            return;
        const Frame out = filled == length ? line[cursor] : Frame{};
        line[cursor] = {left, right};
        if (++cursor == length)
            cursor = 0;
        if (filled < length)
            ++filled;
        left = out.left;
        right = out.right;
    }
};
} // namespace eq
