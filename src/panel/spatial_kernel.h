#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

namespace spatial {
namespace design {
// Only the panel builds filters. Keep both modes, including center and LFE, on
// the same time reference. This leaves room for the opposite ear's later arrival.
constexpr int origin = 64;
constexpr int n = 1024;
using Spectrum = std::array<std::complex<double>, n>;

inline void transform(Spectrum &x, bool inverse = false) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n / 2;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j |= bit;
        if (i < j)
            std::swap(x[i], x[j]);
    }
    for (int len = 2; len <= n; len *= 2) {
        const auto step = std::polar(1., (inverse ? 2 : -2) * M_PI / len);
        for (int i = 0; i < n; i += len) {
            std::complex<double> phase = 1;
            for (int j = i; j < i + len / 2; ++j, phase *= step) {
                auto v = x[j + len / 2] * phase;
                x[j + len / 2] = x[j] - v;
                x[j] += v;
            }
        }
    }
}

inline void measure(int angle, Spectrum &near, Spectrum &far) {
    auto &h = head();
    std::vector<float> left(h.length), right(h.length);
    float dl = 0, dr = 0;
    // The installed KEMAR set is symmetric. Design one side and mirror it
    // exactly so linked pairs cannot pull a centered voice to either side.
    double a = angle * M_PI / 180;
    mysofa_getfilter_float(h.data, std::cos(a), std::sin(a), 0, left.data(), right.data(), &dl, &dr);
    for (int i = 0; i < std::min(n, h.length); ++i) {
        near[i] = left[i];
        far[i] = right[i];
    }
    transform(near);
    transform(far);
    if (dr != dl)
        for (int i = 0; i <= n / 2; ++i)
            far[i] *= std::polar(1., -2 * M_PI * i * (dr - dl) * 48000 / n);
}

// Estimate the part common to all azimuths. Removing only that response
// keeps the pinna notches that distinguish front, side and rear.
inline const auto &reference() {
    static const auto average = [] {
        std::array<double, n / 2 + 1> power{};
        for (int angle = 0; angle <= 180; angle += 15) {
            Spectrum near{}, far{};
            measure(angle, near, far);
            for (int i = 0; i <= n / 2; ++i)
                power[i] += std::norm(near[i]) + std::norm(far[i]);
        }
        for (auto &p : power)
            p = std::sqrt(p / 13.);
        return power;
    }();
    return average;
}

inline void headphones(float *same, float *opposite, int angle) {
    Spectrum near{}, far{};
    measure(angle, near, far);
    const auto &average = reference();
    // KEMAR rolls off steeply below 200 Hz. Extend its measured 375 Hz
    // arrival difference into bass rather than amplifying the noise floor.
    const double delay = -std::arg(far[8] * std::conj(near[8])) / (2 * M_PI * 8 / n);
    for (int i = 0; i <= n / 2; ++i) {
        const double hz = i * (48000. / n);
        const double bass = std::clamp((320 - hz) / 200, 0., 1.);
        const double pair = std::sqrt(std::norm(near[i]) + std::norm(far[i]));
        // Bound equalization at deep nulls and near the top of the measured
        // band. Remove common phase without changing the phase between ears.
        const double measured = std::clamp((18500 - hz) / 3500, 0., 1.);
        const double detail = angle ? .73 : .22;
        const double shape = std::clamp(pair / std::max(average[i], .01), .4, 1.4);
        const double gain = (1 + detail * (shape - 1)) / std::max(pair, .0001);
        const double magnitude = std::abs(near[i]);
        far[i] *= std::conj(near[i]) * (gain / std::max(magnitude, .0001));
        near[i] = magnitude * gain;
        if (bass > 0) {
            near[i] += bass * (M_SQRT1_2 - near[i]);
            far[i] += bass * (std::polar(M_SQRT1_2, -2 * M_PI * i * delay / n) - far[i]);
        } else if (measured < 1) {
            // Above the useful band, use a steady direct response instead
            // of steering from the phase of near-silent measurements.
            near[i] += (1 - measured) * ((angle ? 1. : M_SQRT1_2) - near[i]);
            far[i] += (1 - measured) * ((angle ? 0. : M_SQRT1_2) - far[i]);
        }
    }
    auto finish = [](Spectrum &s, float *ir) {
        for (int i = 1; i < n / 2; ++i)
            s[n - i] = std::conj(s[i]);
        transform(s, true);
        for (int i = 0; i < taps; ++i) {
            const int edge = std::min(i, taps - 1 - i);
            const double taper = edge < 32 ? .5 - .5 * std::cos(M_PI * edge / 32) : 1.;
            ir[i] = s[(i - origin + n) % n].real() * (taper / n);
        }
    };
    finish(near, same);
    finish(far, opposite);
}

// Only the nearest part of the control moves into the near field. Fade to
// the existing response with a continuous slope at the join.
inline float proximity(float radius) {
    const float x = std::max(0.f, 1 - radius / .45f);
    return x * x * (3 - 2 * x);
}

// Preserve the common part of stereo exactly, including dialogue and bass.
// Blend the measured difference into the stereo image. Vary only the upper
// part of the difference with tuning so bass stays stable across the slider.
inline void front(float *same, float *opposite, float lateral, float tuning, bool speaker, float close) {
    // At arm's length favor the direct signal, even at high Immersion.
    // Keep the angle adjustment independent of the simulated room size.
    const float spread = .88f + .34f * tuning;
    const float width = spread + .85f * close * (1 - spread) +
                        (lateral - .574f) * (speaker ? .70f : .42f);
    for (int i = 0; i < taps; ++i) {
        const float direct = i == origin ? 1.f : 0.f;
        // A triangular low pass centered on the direct arrival adds no
        // relative phase shift as the width changes.
        const float low = float(std::max(0, origin - std::abs(i - origin))) / (origin * origin);
        float side = speaker ? direct : .55f * direct + .45f * (same[i] - opposite[i]);
        side += .9f * close * (direct - side);
        side += (width - 1) * (direct - low);
        same[i] = .5f * (direct + side);
        opposite[i] = .5f * (direct - side);
    }
}

// Increase the level difference between ears without shifting the measured
// arrival times or increasing the pair's total impulse energy.
inline void nearbySurround(float *same, float *opposite, float lateral, float close) {
    const float scale = 1 - .44f * close * lateral;
    float a = 0, b = 0;
    for (int i = 0; i < taps; ++i) {
        a += same[i] * same[i];
        b += opposite[i] * opposite[i];
    }
    const float gain = std::sqrt((a + b) / std::max(1e-12f, a + scale * scale * b));
    for (int i = 0; i < taps; ++i) {
        same[i] *= gain;
        opposite[i] *= gain * scale;
    }
}

// Centered voices have no ear separation to adjust. Add a small amount of
// body and presence to the direct sound, identically at both ears. Bake
// the response into the FIR on the panel, leaving the audio callback alone.
inline void presence(float *ir, float close) {
    for (const eq::Filter &filter : {eq::Filter({280, 1.2f * close, .65f}),
                                     eq::Filter({3100, .85f * close, .8f})}) {
        double x = 0, y = 0;
        for (int i = 0; i < taps; ++i) {
            const double sample = ir[i];
            const double out = filter.b0 * sample + x;
            x = filter.b1 * sample - filter.a1 * out + y;
            y = filter.b2 * sample - filter.a2 * out;
            const float taper = std::min(1.f, (taps - 1 - i) / 24.f);
            ir[i] += taper * float(out - sample);
        }
    }
}

inline void distance(float *ir, float gain, float damping) {
    const float smooth = 1 - std::exp(-2.f * float(M_PI) * 4200 / 48000);
    float low = 0;
    for (int i = 0; i < taps; ++i) {
        low += smooth * (ir[i] - low);
        ir[i] = gain * (ir[i] + damping * (low - ir[i]));
    }
}
} // namespace design

inline Kernel makeKernel(const Settings &v) {
    Kernel k;
    if (!v.enabled || (!v.speaker && !head().data))
        return k;
    const float t = v.tuning * .01f, d = v.distance * .01f;
    k.enabled = true;
    if (v.fullUpmix) {
        k.upmix = Upmix::Full;
        k.room = .55f + .13f * t + .04f * d;
    } else {
        k.room = t * t * (.12f + .125f * d) * (1 - .9f * design::proximity(d));
    }
    k.depth = d * (.05f + .25f * d) * (.5f + .5f * t);
    k.sideDelay = 590;
    for (int i = 0; i < 8; ++i) {
        const int angle = std::abs(v.layout[i].angle);
        const float a = angle * float(M_PI) / 180;
        const float lateral = std::sin(a);
        const float radius = v.layout[i].distance * .01f;
        const float close = design::proximity(radius);
        float gain = .91f * std::pow(10.f, -.18f * radius);
        float damping = .28f * radius;
        const int ear = v.layout[i].angle > 0;
        float *same = k.fir[ear][i], *opposite = k.fir[1 - ear][i];
        if (i == 3) {
            // The low frequency effects track is already band limited.
            same[design::origin] = opposite[design::origin] = .35f;
        } else {
            if (!v.speaker) {
                design::headphones(same, opposite, angle);
            } else if (i >= 2) {
                // Panning alone gives identical results at 35 and 145 degrees.
                // Recede into the back of the stage with darker direct sound
                // and a slightly later arrival at the opposite speaker.
                const float back = .5f * (1.f - std::cos(a));
                const float pan = lateral * (.85f + .13f * t);
                same[design::origin] = std::sqrt(.5f * (1 + pan));
                const float delay = 24 * back, fraction = delay - int(delay);
                const float level = std::sqrt(.5f * (1 - pan));
                opposite[design::origin + int(delay)] = level * (1 - fraction);
                opposite[design::origin + int(delay) + 1] = level * fraction;
                damping += .45f * back;
            }
            if (i < 2)
                design::front(same, opposite, lateral, t, v.speaker, close);
            if (close > 0) {
                if (i >= 4)
                    design::nearbySurround(same, opposite, lateral, close);
                design::presence(same, close);
                design::presence(opposite, close);
            }
            if (i >= 4)
                gain *= .78f + .10f * t;
        }
        design::distance(same, gain, damping);
        design::distance(opposite, gain, damping);
    }
    return k;
}
} // namespace spatial
