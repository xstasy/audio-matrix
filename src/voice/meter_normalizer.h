#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace MatrixMeters {

// One instance per normalized stream. The graph callback never allocates.
// The transparent path should bypass this class entirely (zero latency).
class Normalizer {
  public:
    static constexpr unsigned MaxChannels = 32, MaxRate = 192000;
    static constexpr float MaxCorrectionDB = 12.f;
    static constexpr unsigned LookaheadMs = 5;
    static constexpr unsigned latency(unsigned rate) { return (rate * LookaheadMs + 500) / 1000; }

    Normalizer(unsigned channels, int lfeIndex, unsigned surroundMask)
        : count(std::min(channels, MaxChannels)), lfe(lfeIndex), surrounds(surroundMask),
          history(count * latency(MaxRate)) {
        // Windowed sinc interpolation at x.25, x.5 and x.75. The middle
        // phase alone is needed at double rate. Peak detection covers LFE.
        constexpr double pi = 3.141592653589793;
        for (int p = 0; p < 3; ++p) {
            double sum = 0;
            for (int k = 0; k < Taps; ++k) {
                const double x = k - 7 - .25 * (p + 1);
                sum += interp[p][k] = float(std::sin(pi * x) / (pi * x) * (.5 + .5 * std::cos(pi * x / 8)));
            }
            for (auto &w : interp[p])
                w /= sum;
        }
    }
    bool limited() const { return constrained.load(std::memory_order_relaxed); }
    float gainDB() const { return displayed.load(std::memory_order_relaxed); }

    void process(const float *const *inputs, float *const *outputs, unsigned frames, unsigned rate,
                 float targetLUFS, float trimDB, bool muted = false) noexcept {
        if (!count || !outputs)
            return;
        if (muted || !inputs || rate < 8000 || rate > MaxRate || !std::isfinite(targetLUFS) ||
            !std::isfinite(trimDB)) {
            for (unsigned c = 0; c < count; ++c)
                if (outputs[c])
                    std::fill_n(outputs[c], frames, 0.f);
            hz = 0; // Clear the envelope and queue before resuming.
            displayed.store(0, std::memory_order_relaxed);
            constrained.store(false, std::memory_order_relaxed);
            return;
        }
        const float trim = std::pow(10.f, std::clamp(trimDB, -120.f, 12.f) / 20.f);
        if (hz != rate) {
            reset(rate);
            value = trim;
        }
        const unsigned delay = latency(rate);
        const int phases = rate < 96000 ? 3 : (rate < 192000 ? 1 : 0);
        float input[MaxChannels];
        for (unsigned i = 0; i < frames; ++i) {
            double energy = 0;
            float peak = 0;
            for (unsigned c = 0; c < count; ++c) {
                const float x = inputs[c] && std::isfinite(inputs[c][i]) ? inputs[c][i] : 0;
                input[c] = x;
                auto &ch = states[c];
                if (int(c) != lfe) {
                    const double y = ch.highpass.apply(highpass, ch.shelf.apply(shelf, x));
                    energy += y * y * ((surrounds & (1u << c)) ? 1.41 : 1.);
                }
                peak = std::max(peak, std::abs(x));
                float *tap = ch.tap + tapIndex;
                tap[0] = tap[Taps] = x;
                for (int p = 0; p < phases; ++p) {
                    const auto *w = interp[phases == 1 ? 1 : p];
                    float y = 0;
                    for (int k = 0; k < Taps; ++k)
                        y += w[k] * tap[k];
                    peak = std::max(peak, std::abs(y));
                }
            }
            tapIndex = (tapIndex + Taps - 1) % Taps;
            blockEnergy += energy;
            if (++blockFrames >= rate / 10)
                measure(targetLUFS);
            // Loudness gain follows 3 s of weighted audio. Apply user's trim
            // afterwards so automatic correction never fights their control.
            const float wanted = correction * trim;
            // Allow time for the final FIR phase before the transient leaves
            // the queue. Keep that bound through the entire impulse.
            constexpr float peakLimit = .88105f; // -1.1 dBTP including margin
            if (peak * ceiling > peakLimit) {
                ceiling = peakLimit / peak;
                hold = delay + Taps;
            } else if (hold) {
                --hold;
            } else {
                ceiling += release * (16.f - ceiling);
            }
            const float goal = std::min(wanted, ceiling);
            if (value > ceiling) {
                // Do not restart the attack on every sample of the peak.
                if (!attackLeft)
                    attackLeft = std::max(1u, delay / 2);
                value += (goal - value) / float(attackLeft--);
            } else {
                attackLeft = 0;
                value += (goal < value ? downward : upward) * (goal - value);
            }
            for (unsigned c = 0; c < count; ++c) {
                float &item = history[position * count + c];
                if (outputs[c])
                    outputs[c][i] = primed ? item * value : 0.f;
                item = input[c];
            }
            if (++position == delay) {
                position = 0;
                primed = true;
            }
        }
        displayed.store(20.f * std::log10(std::max(1.e-8f, value)), std::memory_order_relaxed);
        constrained.store(ceiling < correction * trim, std::memory_order_relaxed);
    }

  private:
    static constexpr int Taps = 16;
    struct Coefficients {
        double b0, b1, b2, a1, a2;
    };
    struct State {
        double s1 = 0, s2 = 0;
        double apply(const Coefficients &c, double x) {
            const double y = c.b0 * x + s1;
            s1 = c.b1 * x - c.a1 * y + s2;
            s2 = c.b2 * x - c.a2 * y;
            if (std::abs(s1) < 1.e-25)
                s1 = 0;
            if (std::abs(s2) < 1.e-25)
                s2 = 0;
            return y;
        }
    };
    struct Channel {
        State shelf, highpass;
        float tap[Taps * 2]{};
    };
    std::array<Channel, MaxChannels> states{};
    Coefficients shelf{}, highpass{};
    float interp[3][Taps]{};
    const unsigned count;
    const int lfe;
    const unsigned surrounds;
    std::vector<float> history;
    std::atomic<bool> constrained{false};
    std::atomic<float> displayed{0.f};
    unsigned hz = 0, position = 0, hold = 0, attackLeft = 0, blockFrames = 0, index = 0;
    int tapIndex = 0;
    bool primed = false;
    float value = 1, correction = 1, ceiling = 16, release = 0, upward = 0, downward = 0;
    double blockEnergy = 0;
    std::array<double, 30> windows{};
    void measure(float target) {
        const double energy = blockEnergy / blockFrames;
        windows[index] = energy;
        index = (index + 1) % windows.size();
        blockFrames = 0;
        blockEnergy = 0;
        constexpr double gate = 1.e-6;
        if (energy < gate) {
            correction = std::min(1.f, correction);
            return;
        }
        // A pause between phrases must not dilute the loudness estimate
        // and turn the first words after silence up by the full 12 dB.
        double sum = 0;
        unsigned blocks = 0;
        for (double sample : windows) {
            if (sample < gate)
                continue;
            sum += sample;
            ++blocks;
        }
        if (blocks < 4)
            return;
        const double lufs = -.691 + 10 * std::log10(sum / blocks);
        const float change = std::clamp(target - float(lufs), -MaxCorrectionDB, MaxCorrectionDB);
        correction = std::pow(10.f, change / 20.f);
    }
    void reset(unsigned rate) {
        hz = rate;
        position = hold = attackLeft = blockFrames = index = 0;
        tapIndex = 0;
        primed = false;
        value = correction = 1;
        ceiling = 16;
        blockEnergy = 0;
        windows.fill(0);
        states.fill({});
        release = 1.f / (rate * 4.f);
        upward = 1.f / (rate * .45f);
        downward = 1.f / (rate * .12f);
        // BS.1770 K weighting, bilinear transform at the graph clock.
        constexpr double pi = 3.141592653589793;
        double k = std::tan(pi * 1681.974450955533 / rate), q = .7071752369554196;
        const double vh = std::pow(10., 3.999843853973347 / 20.);
        const double vb = std::pow(vh, .4996667741545416);
        double a = 1 + k / q + k * k;
        shelf = {(vh + vb * k / q + k * k) / a, 2 * (k * k - vh) / a, (vh - vb * k / q + k * k) / a,
                 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
        k = std::tan(pi * 38.13547087602444 / rate);
        q = .5003270373238773;
        a = 1 + k / q + k * k;
        highpass = {1, -2, 1, 2 * (k * k - 1) / a, (1 - k / q + k * k) / a};
    }
};
} // namespace MatrixMeters
