#include "mixer_spectrum.h"

#include <fftw3.h>
#include <algorithm>
#include <cmath>

namespace {
using Curve = SpectrumFrame::value_type;
constexpr std::size_t standard = 4096, bass = 8192;
constexpr int rate = 48000;

// Share the plans across strips. FFTW's new-array execution uses equally
// aligned scratch space, so strips need only retain their own audio history.
struct Scratch {
    alignas(64) float in[bass];
    alignas(64) fftwf_complex out[bass / 2 + 1];
};
thread_local Scratch scratch;

float power(const fftwf_complex &z) {
    return z[0] * z[0] + z[1] * z[1];
}

// Leave headroom for the device's meter scale. Clamp only after applying gain.
float width(float power) {
    return power > 1.e-16f ? 1.f + .125f * std::log10(power) : -1.f;
}

template<std::size_t N> class Analyzer {
    struct Band {
        int first, last;
        float fraction, weight;
    };
    fftwf_plan plan;
    std::array<float, N> window;
    std::array<Band, std::tuple_size_v<Curve>> bands;
    std::size_t rows = 0;

  public:
    Analyzer() : plan(fftwf_plan_dft_r2c_1d(N, scratch.in, scratch.out, FFTW_ESTIMATE)) {
        // Use the EQ's Hann window. Include the negative half's amplitude so
        // a full-scale, bin-centered sine reads 0 dBFS on this one-sided plot.
        for (std::size_t i = 0; i < N; ++i)
            window[i] = 2. * (1. - std::cos(2. * M_PI * i / N)) / N;
        const double step = std::log(1000.) / (bands.size() - 1);
        const double half = std::exp(step / 2);
        for (; rows < bands.size(); ++rows) {
            const double hz = 20. * std::exp(rows * step);
            if (N == bass && hz >= 250.) break;
            const double bin = hz * N / rate;
            auto &b = bands[rows];
            b.first = std::ceil(bin / half);
            b.last = std::floor(std::min(hz * half, 20000.) * N / rate);
            b.fraction = -1.f;
            if (b.first > b.last) {
                // Low frequencies often have several display rows per bin.
                b.first = std::floor(bin);
                b.last = b.first + 1;
                b.fraction = bin - b.first;
            }
            // Crossfade the two resolutions over 150–250 Hz.
            b.weight = std::clamp((250. - hz) / 100., 0., 1.);
        }
    }
    ~Analyzer() { if (plan) fftwf_destroy_plan(plan); }
    Analyzer(const Analyzer &) = delete;
    Analyzer &operator=(const Analyzer &) = delete;

    void measure(const float *ring, std::size_t head, std::size_t valid, Curve &result) const {
        if (!plan) return;
        const auto count = std::min(valid, N);
        const auto begin = (head + bass - count) % bass;
        std::fill_n(scratch.in, N - count, 0.f);
        for (std::size_t i = 0; i < count; ++i)
            scratch.in[N - count + i] = ring[(begin + i) % bass] * window[N - count + i];
        fftwf_execute_dft_r2c(plan, scratch.in, scratch.out);
        for (std::size_t i = 0; i < rows; ++i) {
            const auto &b = bands[i];
            float value;
            if (b.fraction >= 0) {
                const float a = width(power(scratch.out[b.first]));
                value = a + (width(power(scratch.out[b.last])) - a) * b.fraction;
            } else {
                // Several treble bins may land on one row. Keep narrow peaks.
                float peak = 0;
                for (int j = b.first; j <= b.last; ++j)
                    peak = std::max(peak, power(scratch.out[j]));
                value = width(peak);
            }
            if constexpr (N == bass)
                result[i] += b.weight * (value - result[i]);
            else
                result[i] = value;
        }
    }
};
} // namespace

void MixerSpectrum::collect(const float *samples, std::size_t frames, int channels) {
    if (!samples || !frames || (channels != 1 && channels != 2)) return;
    if (channelCount != channels) {
        reset();
        channelCount = channels;
    }
    if (frames > capacity) {
        samples += (frames - capacity) * channels;
        frames = capacity;
    }
    for (std::size_t i = 0; i < frames; ++i) {
        for (int c = 0; c < channels; ++c) {
            const float x = *samples++;
            audio[c][head] = std::isfinite(x) ? x : 0.f;
        }
        head = (head + 1) % capacity;
    }
    pending = std::min(capacity, pending + frames);
}

bool MixerSpectrum::measure(int c, bool extraBass, Curve &levels) {
    static_assert(capacity == bass);
    // Check only the newest samples. Once the window has emptied, digital
    // silence needs no FFT even when audio keeps flowing.
    std::size_t zeros = 0;
    while (zeros < pending && audio[c][(head + capacity - 1 - zeros) % capacity] == 0.f)
        ++zeros;
    silent[c] = zeros == pending ? std::min(capacity, silent[c] + zeros) : zeros;
    valid[c] = std::min(capacity, valid[c] + pending);
    if (silent[c] >= std::min(valid[c], extraBass ? bass : standard))
        return false;

    static const Analyzer<standard> normal;
    levels.fill(-1.f);
    normal.measure(audio[c].data(), head, valid[c], levels);
    if (extraBass) {
        static const Analyzer<bass> low;
        low.measure(audio[c].data(), head, valid[c], levels);
    }
    return true;
}

bool MixerSpectrum::advance(std::array<float, 2> scale, std::int64_t elapsedMs, bool extraBass) {
    // Don't replay old history when a suspended stream returns.
    constexpr std::int64_t windowMs = (1000 * capacity + rate - 1) / rate;
    elapsedMs = std::max<std::int64_t>(0, elapsedMs);
    if (pending)
        idleMs = 0;
    else if (elapsedMs >= windowMs - idleMs)
        valid = {};
    else
        idleMs += elapsedMs;
    if (!pending && !lit) return false;
    // Same release as the EQ's 0.76 amplitude multiplier per 45 ms.
    const float decay = -std::log10(.76f) * elapsedMs / (4 * 45);
    bool changed = false;
    const bool wasLit = lit;
    lit = false;
    Curve measured;
    bool fresh = false;
    for (int c = 0; c < 2; ++c) {
        if (c < channelCount) {
            const bool enabled = scale[c] > 0 || (channelCount == 1 && scale[1] > 0);
            if (!enabled) valid[c] = 0;
            fresh = enabled && pending && measure(c, extraBass, measured);
        }
        // The mono microphone reuses the first transform on both sides.
        if (!fresh && !wasLit) continue;
        const float gain = scale[c] > 0 ? std::log10(scale[c]) / 4.f : 0.f;
        for (std::size_t i = 0; i < measured.size(); ++i) {
            float &old = display[c][i];
            float next = fresh ? std::max(measured[i] + gain, old - decay) : old - decay;
            next = scale[c] > 0 ? std::clamp(next, 0.f, 1.f) : 0.f;
            changed |= old != next;
            lit |= next > 0;
            old = next;
        }
    }
    pending = 0;
    return changed;
}

void MixerSpectrum::reset() {
    display = {};
    valid = silent = {};
    head = pending = 0;
    idleMs = 0;
    channelCount = 0;
    lit = false;
}
