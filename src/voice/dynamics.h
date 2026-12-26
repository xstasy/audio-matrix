#pragma once
#include <algorithm>
#include <cmath>

// All Voice Mic instances run at 48 kHz. Time constants are in milliseconds.
namespace voice {
inline float rate(float ms) {
    return 1.f - std::exp(-1.f / (48.f * ms));
}
inline float amplitude(float db) {
    return std::pow(10.f, db / 20.f);
}

struct Gate {
    int hold = 0;
    float gain = 0;
    float process(float x, float threshold) {
        // Keep a 5 dB gap between opening and closing. The short hold bridges
        // syllables while the slower release lets the end of a word decay.
        if (std::abs(x) >= threshold * (hold ? .56234f : 1.f))
            hold = 120 * 48;
        const bool open = hold > 0;
        if (open)
            --hold;
        gain += (float(open) - gain) * (open ? rate(.7f) : rate(45));
        if (gain < 1e-8f)
            gain = 0;
        return x * gain;
    }
};

struct Compressor {
    float power = 0, gain = 1;
    float process(float x, float thresholdDb, float slope) {
        // Short RMS detector, calibrated so a steady sine reads its peak.
        power += (2 * x * x - power) * rate(8);
        if (power < 1e-20f)
            power = 0;
        const float over = 10 * std::log10(std::max(power, 1e-20f)) - thresholdDb;
        // Quadratic 6 dB knee, continuous in both gain and slope.
        const float reduction = over <= -3 ? 0 : over >= 3 ? over : (over + 3) * (over + 3) / 12;
        const float target = amplitude(-slope * reduction);
        gain += (target - gain) * (target < gain ? rate(5) : rate(120));
        return x * gain;
    }
};

struct Limiter {
    float gain = 1;
    int hold = 0;
    float process(float x, float ceiling) {
        // Catch individual samples immediately. Avoid releasing between
        // consecutive peaks of a low note, without adding lookahead delay.
        if (std::abs(x) * gain >= ceiling) {
            gain = ceiling / std::abs(x);
            hold = 8 * 48;
        } else if (hold) {
            --hold;
        } else {
            gain += (1 - gain) * rate(75);
        }
        return std::clamp(x * gain, -ceiling, ceiling);
    }
};
} // namespace voice
