#include "mixer_spectrum.h"
#include "visual_power.h"

#include <fftw3.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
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

    // Map each requested resolution directly onto the FFT, before pooling.
    // Build each immutable table once, only when its resolution is used.
    using Bands = std::vector<Band>;
    static Bands makeBands(int rows) {
        Bands bands;
        const double step = std::log(1000.) / (rows - 1);
        bands.reserve(N == bass ? int(std::ceil(std::log(250./20.) / step)) : rows);
        const double half = std::exp(step / 2);
        for (int i = 0; i < rows; ++i) {
            const double hz = 20. * std::exp(i * step);
            if (N == bass && hz >= 250.) break;
            const double bin = hz * N / rate;
            auto &b = bands.emplace_back();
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
        return bands;
    }
    template<int Rows> static const Bands &table() {
        static const Bands result = makeBands(Rows);
        return result;
    }
    static const Bands &table(int rows) {
        switch (rows) {
        case 64: return table<64>();
        case 128: return table<128>();
        case 256: return table<256>();
        case 1024: return table<1024>();
        case 2048: return table<2048>();
        case 4096: return table<4096>();
        default: return table<512>();
        }
    }

  public:
    static const Analyzer &instance() {
        static const Analyzer shared;
        return shared;
    }
    Analyzer() : plan(fftwf_plan_dft_r2c_1d(N, scratch.in, scratch.out, FFTW_ESTIMATE)) {
        // Use the EQ's Hann window. Include the negative half's amplitude so
        // a full-scale, bin-centered sine reads 0 dBFS on this one-sided plot.
        for (std::size_t i = 0; i < N; ++i)
            window[i] = 2. * (1. - std::cos(2. * M_PI * i / N)) / N;
    }
    ~Analyzer() { if (plan) fftwf_destroy_plan(plan); }
    Analyzer(const Analyzer &) = delete;
    Analyzer &operator=(const Analyzer &) = delete;

    void measure(const float *ring, std::size_t head, std::size_t valid, int rows, float *result,
                 Viz::FrequencyPower *frequencies) const {
        if (!plan) return;
        const auto count = std::min(valid, N);
        const auto begin = (head + bass - count) % bass;
        std::fill_n(scratch.in, N - count, 0.f);
        for (std::size_t i = 0; i < count; ++i)
            scratch.in[N - count + i] = ring[(begin + i) % bass] * window[N - count + i];
        fftwf_execute_dft_r2c(plan, scratch.in, scratch.out);
        // Share the transform with frequency mappings. The mixer doesn't
        // request these bins, and its display grouping and release stay local.
        if (frequencies) {
            using Bins = Viz::FrequencyPower;
            constexpr int first = N == bass ? 0 : Bins::crossover;
            constexpr int end = N == bass ? Bins::crossover : Bins::count;
            constexpr int shift = N == bass ? 0 : Bins::offset;
            for (int i = first; i < end; ++i) {
                float &bin = frequencies->power[i];
                bin = std::max(bin, power(scratch.out[i - shift]));
            }
        }
        const auto &bands = table(rows);
        int previous = -1;
        float a = 0, delta = 0;
        for (std::size_t i = 0; i < bands.size(); ++i) {
            const auto &b = bands[i];
            float value;
            if (b.fraction >= 0) {
                // Dense bass rows often share the same two FFT bins.
                if (previous != b.first) {
                    previous = b.first;
                    a = width(power(scratch.out[b.first]));
                    delta = width(power(scratch.out[b.last])) - a;
                }
                value = a + delta * b.fraction;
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

template<std::size_t MaxBands>
void StereoSpectrum<MaxBands>::collect(const float *samples, std::size_t frames, int channels) {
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

template<std::size_t MaxBands>
bool StereoSpectrum<MaxBands>::measure(int c, bool extraBass, float *levels,
                                       Viz::FrequencyPower *frequencies) {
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

    std::fill_n(levels, rows, -1.f);
    Analyzer<standard>::instance().measure(audio[c].data(), head, valid[c], rows, levels, frequencies);
    if (extraBass)
        Analyzer<bass>::instance().measure(audio[c].data(), head, valid[c], rows, levels, frequencies);
    return true;
}

template<std::size_t MaxBands>
bool StereoSpectrum<MaxBands>::advance(std::array<float, 2> scale, std::int64_t elapsedMs, bool extraBass,
                                      Viz::FrequencyPower *frequencies) {
    if (frequencies)
        frequencies->power.fill(0);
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
    std::array<float, MaxBands> measured;
    bool fresh = false;
    for (int c = 0; c < 2; ++c) {
        if (c < channelCount) {
            const bool enabled = scale[c] > 0 || (channelCount == 1 && scale[1] > 0);
            if (!enabled) valid[c] = 0;
            fresh = enabled && pending && measure(c, extraBass, measured.data(), frequencies);
        }
        // The mono microphone reuses the first transform on both sides.
        if (!fresh && !wasLit) continue;
        const float gain = scale[c] > 0 ? std::log10(scale[c]) / 4.f : 0.f;
        for (int i = 0; i < rows; ++i) {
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

template<std::size_t MaxBands>
void StereoSpectrum<MaxBands>::reset() {
    display = {};
    valid = silent = {};
    head = pending = 0;
    idleMs = 0;
    channelCount = 0;
    lit = false;
}

template class StereoSpectrum<512>;
template class StereoSpectrum<4096>;

void VisualSpectrum::setBands(int count) {
    if (count < 64 || count > 4096 || (count & (count - 1)) != 0)
        count = 512;
    if (rows == count) return;
    rows = count;
    reset();
}
