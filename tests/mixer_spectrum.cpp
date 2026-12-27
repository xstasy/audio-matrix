#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/panel/mixer_spectrum.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <vector>

namespace {
constexpr std::array<float, 2> unity{1.f, 1.f};

float tone(int i, double hz) {
    return std::sin(2 * M_PI * hz * i / 48000.);
}

int row(double hz, int rows = 512) {
    return std::lround((rows - 1) * std::log10(hz / 20.) / 3);
}

void stereo(bool bass) {
    // Both frequencies land on bin centers. The treble tone is narrower
    // than a single display row, so averaging the bins would lose its level.
    std::vector<float> data(8192 * 2);
    for (int i = 0; i < 8192; ++i) {
        data[2 * i] = tone(i, 1500);
        data[2 * i + 1] = tone(i, 12000);
    }
    MixerSpectrum meter;
    meter.collect(data.data(), 8192, 2);
    assert(meter.advance({.5f, .25f}, 10, bass));
    const auto &frame = meter.frame();
    assert(std::abs(frame[0][row(1500)] - (1.f - 6.0206f / 80.f)) < .001f);
    assert(std::abs(frame[1][row(12000)] - (1.f - 12.0412f / 80.f)) < .001f);
    assert(frame[0][row(12000)] == 0 && frame[1][row(1500)] == 0);
    assert(!meter.advance(unity, 0, bass));

    // Muting either side clears its history including any pending samples.
    meter.collect(data.data(), 480, 2);
    assert(meter.advance({0, 1}, 10, bass));
    assert(frame[0] == SpectrumFrame{}[0] && frame[1][row(12000)] > .99f);
    meter.collect(data.data(), 480, 2);
    assert(meter.advance({0, 0}, 10, bass));
    assert(frame == SpectrumFrame{});
    std::fill(data.begin(), data.end(), 0.f);
    meter.collect(data.data(), 480, 2);
    assert(!meter.advance(unity, 10, bass));
    assert(frame == SpectrumFrame{});

    // Panning a source fully left must leave the right plot empty.
    for (int i = 0; i < 8192; ++i) data[2 * i] = tone(i, 1500);
    meter.collect(data.data(), 8192, 2);
    assert(meter.advance(unity, 10, bass));
    assert(frame[0][row(1500)] > .99f && frame[1] == SpectrumFrame{}[1]);
}

void historyAndDecay(bool bass) {
    std::vector<float> samples(13579);
    for (int i = 0; i < int(samples.size()); ++i)
        samples[i] = .3f * tone(i, 75) + .4f * tone(i, 1234);
    MixerSpectrum fast, slow;
    fast.collect(samples.data(), samples.size(), 1);
    for (std::size_t i = 0; i < samples.size(); i += 480)
        slow.collect(samples.data() + i, std::min<std::size_t>(480, samples.size() - i), 1);
    assert(fast.advance(unity, 10, bass) && slow.advance(unity, 10, bass));
    assert(fast.frame()[0] == fast.frame()[1]);
    assert(fast.frame() == slow.frame());

    // A 1 kHz clock and a 30 Hz clock must give the same release after 100 ms.
    for (int i = 0; i < 100; ++i) fast.advance(unity, 1, bass);
    for (int step : {33, 34, 33}) slow.advance(unity, step, bass);
    for (int i = 0; i < 512; ++i)
        assert(std::abs(fast.frame()[0][i] - slow.frame()[0][i]) < .00001f);
    assert(fast.advance(unity, 2000, bass));
    assert(fast.frame() == SpectrumFrame{});
    assert(!fast.advance(unity, 20, bass));
    slow.reset();
    assert(slow.frame() == SpectrumFrame{});
    float silent[480]{};
    for (auto *meter : {&fast, &slow}) {
        meter->collect(silent, 480, 1);
        assert(!meter->advance(unity, 10, bass));
    }
}

void lowFrequencies() {
    MixerSpectrum standard, enhanced;
    std::vector<float> samples(8192);
    for (int i = 0; i < 8192; ++i)
        samples[i] = .4f * (tone(i, 46.875) + tone(i, 70.3125));
    standard.collect(samples.data(), samples.size(), 1);
    enhanced.collect(samples.data(), samples.size(), 1);
    standard.advance(unity, 10, false);
    enhanced.advance(unity, 10, true);
    // The shorter window joins these tones. The longer one resolves both.
    assert(standard.frame()[0][row(58.59375)] > .8f);
    assert(enhanced.frame()[0][row(58.59375)] < .1f);
    for (double hz : {46.875, 70.3125})
        assert(enhanced.frame()[0][row(hz)] > .85f);

    // Treble responds in the same 4096-sample window at either resolution.
    for (int i = 0; i < 4096; ++i) samples[i] = tone(i, 1500);
    for (auto *meter : {&standard, &enhanced}) {
        meter->collect(samples.data(), 4096, 1);
        meter->advance(unity, 85, meter == &enhanced);
        assert(meter->frame()[0][row(1500)] > .99f);
    }

    // A steady tone retains its level across the join between resolutions.
    for (double hz : {140.625, 175.78125, 199.21875, 222.65625, 257.8125}) {
        enhanced.reset();
        for (int i = 0; i < 8192; ++i) samples[i] = tone(i, hz);
        enhanced.collect(samples.data(), samples.size(), 1);
        enhanced.advance(unity, 10, true);
        assert(enhanced.frame()[0][row(hz)] > .98f);
    }
}

void visualResolutions(bool bass) {
    std::vector<float> samples(8192 * 2);
    for (int i = 0; i < 8192; ++i) {
        samples[2 * i] = .45f * (tone(i, 46.875) + tone(i, 1500));
        samples[2 * i + 1] = tone(i, 12000);
    }
    MixerSpectrum fader;
    VisualSpectrum visual;
    assert(visual.bands() == 512);
    fader.collect(samples.data(), 8192, 2);
    visual.collect(samples.data(), 8192, 2);
    assert(fader.advance(unity, 10, bass) && visual.advance(unity, 10, bass));
    for (int c = 0; c < 2; ++c)
        assert(std::equal(fader.frame()[c].begin(), fader.frame()[c].end(), visual.frame()[c].begin()));

    for (int count : {64, 128, 256, 512, 1024, 2048, 4096}) {
        // Neither pending input nor previous peak holds survive a format change.
        visual.collect(samples.data(), 480, 2);
        visual.setBands(count);
        assert(visual.bands() == count && visual.frame() == VisualSpectrum::Frame{});
        assert(!visual.advance(unity, 10, bass));
        visual.collect(samples.data(), 8192, 2);
        assert(visual.advance(unity, 10, bass));
        visual.setBands(count);
        const auto &frame = visual.frame();
        assert(frame[0][row(46.875, count)] > .85f);
        assert(frame[0][row(1500, count)] > .9f);
        assert(frame[1][row(12000, count)] > .99f);
        assert(frame[1][row(1500, count)] == 0 && frame[0][row(12000, count)] == 0);
        for (const auto &channel : frame)
            assert(std::all_of(channel.begin() + count, channel.end(), [](float x) { return x == 0; }));
    }
    for (int invalid : {-1, 0, 32, 513, 8192}) {
        visual.setBands(4096);
        visual.setBands(invalid);
        assert(visual.bands() == 512);
    }
}

void visualTrebleDetail() {
    // Both tones fall on FFT bins within the same 512-row band. Pooling
    // first and upsampling the result would lose the gap between them.
    constexpr double lo = 11906.25, hi = 12023.4375;
    assert(row(lo) == row(hi));
    std::vector<float> samples(8192);
    for (int i = 0; i < 8192; ++i)
        samples[i] = .4f * (tone(i, lo) + tone(i, hi));
    VisualSpectrum visual;
    visual.setBands(4096);
    visual.collect(samples.data(), samples.size(), 1);
    assert(visual.advance(unity, 10, true));
    const auto &frame = visual.frame();
    assert(frame[0] == frame[1]);
    assert(frame[0][row(lo, 4096)] > .89f && frame[0][row(hi, 4096)] > .89f);
    assert(frame[0][row((lo + hi) / 2, 4096)] < .01f);
    visual.reset();
    assert(visual.bands() == 4096 && visual.frame() == VisualSpectrum::Frame{});
}
} // namespace

int main() {
    for (bool bass : {false, true}) {
        stereo(bass);
        historyAndDecay(bass);
        visualResolutions(bass);
    }
    lowFrequencies();
    visualTrebleDetail();
}
