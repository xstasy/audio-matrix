#pragma once
#include "eq.h"

namespace eq {
inline Curve flat() {
    Curve c;
    for (int i = 0; i < c.count; ++i)
        c.b[i] = {31.25f * (1 << i), 0, i == 0 || i == 9 ? .707f : 1.414f,
                  float(i == 0   ? LowShelf
                        : i == 9 ? HighShelf
                                 : Peak)};
    return c;
}

// Fits to the visible 48 kHz responses. Trim rounds the combined peak up
// to the next half dB so a full-scale steady tone still has headroom.
inline Curve recommended() {
    return {{{40, 0, .707f, LowCut},
             {125, 4, .707f},
             {200, 2, .707f},
             {1000, -1, .707f},
             {2000, -.5f, 1},
             {6000, .5f, .707f}},
            6,
            0,
            -5.5f};
}

inline Curve walkieTalkie() {
    Curve c = flat();
    constexpr float levels[] = {-12, -12, -12, -12, 5, 6, 6, 5, -12, -12};
    for (int i = 0; i < c.count; ++i) {
        c.b[i].gain = levels[i];
        c.b[i].q = .707f;
    }
    c.db = -10;
    return c;
}

inline bool sameEq(const Curve &a, const Curve &b) {
    // Bypass belongs to the output, never to a preset.
    return a.count == b.count && a.db == b.db && std::equal(a.b, a.b + a.count, b.b);
}
} // namespace eq
