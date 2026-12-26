#pragma once

#include "../eq.h"
#include "peaks.h"
#include <iterator>
#include <optional>

namespace Nodes {
// Twelve segments cover normal listening levels, with extra detail near clipping.
inline int meterBars(float db) {
    static constexpr int thresholds[] = {-60, -48, -39, -32, -26, -21, -17, -13, -9, -6, -3, -1};
    return std::lower_bound(std::begin(thresholds), std::end(thresholds), db) - std::begin(thresholds);
}

// One cursor per visible send. The EQ analyzer may be reading the same ring.
// Renew its producer's request, but never advance or clear shared state on exit.
class SendMeter {
  public:
    std::optional<float> sample(eq::Route &route, std::int64_t now) {
        __atomic_store_n(&route.lease, 24000u, __ATOMIC_RELEASE);
        const auto head = eq::read(route.head);
        if (source != &route || now - lastTick > 500) {
            source = &route;
            cursor = head;
            lastTick = now;
            lastFrame.reset();
            peaks = {};
            return {};
        }
        // Unsigned subtraction also covers rollover of the producer's counter.
        const unsigned count = std::min(head - cursor, unsigned(eq::Size));
        if (count) {
            float peak = 0;
            for (unsigned k = head - count; k != head; ++k)
                for (const auto &channel : route.audio)
                    peak = std::max(peak, std::abs(channel[k % eq::Size]));
            cursor = head;
            // Discard a window that the producer overtook while we were reading it.
            if (eq::read(route.head) - (head - count) <= unsigned(eq::Size)) {
                peaks.incoming[0] = peak;
                lastFrame = now;
            }
        }
        peaks.advance({1.f, 1.f}, now - lastTick);
        lastTick = now;
        if (!lastFrame || now - *lastFrame > 500) {
            peaks = {};
            return {};
        }
        return peaks.level[0];
    }

  private:
    const eq::Route *source = nullptr;
    unsigned cursor = 0;
    std::int64_t lastTick = 0;
    std::optional<std::int64_t> lastFrame;
    Peaks peaks;
};
} // namespace Nodes
