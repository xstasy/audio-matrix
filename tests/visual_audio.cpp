#ifdef NDEBUG
#undef NDEBUG
#endif
#include "visual_audio.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <random>

namespace {
using namespace Viz;
using Pair = std::array<float, 2>;
constexpr Pair unity{1, 1};

float sine(int i, float hz) {
    return std::sin(2 * M_PI * i * hz / 48000.);
}

int row(double hz) {
    return std::lround(511 * std::log10(hz / 20.) / 3);
}

float peak(const std::array<float, 512> &wave) {
    float result = 0;
    for (auto x : wave) {
        assert(std::isfinite(x) && std::abs(x) <= 1);
        result = std::max(result, std::abs(x));
    }
    return result;
}

void feed(Audio &audio, int id, int ms, float left, float right, Pair scale = unity, float fader = 1) {
    float samples[960];
    for (int i = 0; i < 480; ++i) {
        samples[2 * i] = left * sine(ms * 48 + i, 375);
        samples[2 * i + 1] = right * sine(ms * 48 + i, 1500);
    }
    audio.collect(id, samples, 480, 2, scale, fader, ms);
}

void mixing() {
    Audio audio;
    assert(audio.empty());
    audio.select({{1}, {2}, {2}}, LevelMode::Follow);
    for (int t = 10; t <= 300; t += 10) {
        feed(audio, 1, t, .2, 0);
        feed(audio, 2, t, 0, .1);
        feed(audio, 3, t, .7, .7);
        audio.frame(t);
    }
    auto frame = audio.frame(300);
    assert(std::abs(peak(frame.waveL) - .2) < .001);
    assert(std::abs(peak(frame.waveR) - .1) < .001);
    assert(frame.left[row(375)] > .78 && frame.right[row(1500)] > .72);
    assert(frame.right[row(375)] < .12 && frame.left[row(1500)] < .12);
    assert(frame.peakL > frame.peakR && frame.mid > frame.bass && frame.mid > frame.high);
    // One input is late by one callback. Read the interval shared by both.
    feed(audio, 1, 310, .2, 0);
    assert(audio.frame(310).waveL == frame.waveL);
    feed(audio, 2, 311, 0, .1);
    frame = audio.frame(311);
    assert(peak(frame.waveL) > .19 && peak(frame.waveR) > .09);
    // Muting either source removes its waveform and FFT immediately.
    audio.clear(1);
    frame = audio.frame(312);
    assert(peak(frame.waveL) == 0 && frame.left[row(375)] == 0 && frame.right[row(1500)] > .72);
    audio.select({{1}}, LevelMode::Follow);
    assert(audio.frame(313).level == 0);
    feed(audio, 1, 320, .25, .25);
    assert(audio.frame(320).level > 0);
    assert(audio.frame(450).level == 0);
    audio.select({}, LevelMode::Follow);
    assert(audio.empty());
}

void levels() {
    for (const auto mode : {LevelMode::Follow, LevelMode::Independent, LevelMode::Normalize}) {
        Audio audio;
        audio.select({{1, -6.0206f}, {2}}, mode);
        for (int t = 10; t <= 2000; t += 10) {
            // The first monitor includes a -12 dB fader and the second
            // needs meterScale to apply the same fader. Different signals.
            feed(audio, 1, t, .05, 0, unity, .25);
            feed(audio, 2, t, 0, .04, {.25, .25}, .25);
            audio.frame(t);
        }
        auto frame = audio.frame(2000);
        if (mode == LevelMode::Follow) {
            assert(std::abs(peak(frame.waveL) - .05) < .001);
            assert(std::abs(peak(frame.waveR) - .01) < .001);
        } else if (mode == LevelMode::Independent) {
            assert(std::abs(peak(frame.waveL) - .1) < .001);
            assert(std::abs(peak(frame.waveR) - .04) < .001);
            for (int t = 2010; t <= 2100; t += 10) {
                feed(audio, 1, t, .0002, 0, unity, .001);
                feed(audio, 2, t, 0, .04, {.001, .001}, .001);
                audio.frame(t);
            }
            frame = audio.frame(2100);
            assert(std::abs(peak(frame.waveL) - .1) < .001);
            assert(std::abs(peak(frame.waveR) - .04) < .001);
        } else {
            assert(peak(frame.waveL) > .2);
            assert(std::abs(peak(frame.waveL) - peak(frame.waveR)) < .015);
        }
        feed(audio, 1, 2110, 1, 1, unity, 0);
        feed(audio, 2, 2110, 1, 1, {}, 1);
        assert(audio.frame(2110).level == 0);
    }
}

void beats() {
    Audio audio;
    audio.select({{0}}, LevelMode::Normalize);
    float tone[480];
    for (int i = 0; i < 480; ++i) tone[i] = .3f * sine(i, 100);
    for (int t = 10; t <= 1000; t += 10) {
        const auto *data = t < 500 || t == 1000 ? tone : nullptr;
        audio.collect(0, data, 480, 1, unity, 1, t);
        auto f = audio.frame(t);
        assert(f.waveL == f.waveR);
        if (t == 10 || t == 1000) assert(f.beat > .8);
        if (t == 400) assert(f.bass > f.high && f.beat < .05);
        if (t == 990) assert(peak(f.waveL) == 0 && f.level < .01 && f.beat < .01);
    }
    audio.clear(0);
    std::fill_n(tone, 480, std::numeric_limits<float>::quiet_NaN());
    audio.collect(0, tone, 480, 1, unity, 1, 1010);
    assert(audio.frame(1010).level == 0);
}

void tempo() {
    Audio audio;
    audio.select({{0}}, LevelMode::Follow);
    int now = 0;
    Frame result;
    auto tick = [&](float volume, int renderEvery = 1) {
        float tone[480];
        for (int i = 0; i < 480; ++i) tone[i] = volume * sine(now * 48 + i, 100);
        now += 10;
        audio.collect(0, tone, 480, 1, unity, 1, now);
        if (now % (10 * renderEvery) == 0)
            result = audio.frame(now);
    };
    for (int i = 0; i < 400; ++i) tick(.3f);
    assert(result.tempoConfidence == 0);
    for (int i = 0; i < 100; ++i) tick(0);
    for (int i = 0; i < 600; ++i) {
        const bool kick = i % 50 < 4 && i / 50 != 8;
        tick(kick ? .5f : 0, 3);
    }
    assert(std::abs(result.bpm - 120) < 1 && result.tempoConfidence > .75f);
    assert(std::abs(std::remainder(result.beatPhase, 1.f)) < .1f);
    const auto before = audio.frame(now);
    audio.select({{0}}, LevelMode::Follow, 64);
    assert(before.bpm == audio.frame(now).bpm && before.beatPhase == audio.frame(now).beatPhase);
    for (int i = 0; i < 800; ++i) tick(i % 40 < 4 ? .3f : 0);
    assert(std::abs(result.bpm - 150) < 1 && result.tempoConfidence > .75f);
    for (int i = 0; i < 110; ++i) tick(.00001f);
    assert(result.tempoConfidence == 0);
    for (int i = 0; i < 800; ++i) tick(i % 75 < 4 ? .4f : 0);
    assert(std::abs(result.bpm - 80) < 1 && result.tempoConfidence > .75f);
    audio.clear(0);
    assert(audio.frame(now).bpm == 0 && audio.frame(now).tempoConfidence == 0);
    // None of these periods is an integer number of 10 ms analysis blocks.
    // The tracker used to favor exact multiples, such as 66 and 60 BPM.
    for (int bpm : {97, 132, 180}) {
        audio.clear(0);
        for (int i = 0; i < 900; ++i) {
            tick((i * bpm) % 6000 < 3 * bpm ? .4f : 0);
            if (i > 500) {
                assert(std::abs(result.bpm - bpm) < 1 && result.tempoConfidence > .75f);
                assert(std::abs(std::remainder(result.beatPhase - double(i * bpm) / 6000, 1.)) < .1);
            }
        }
    }
}

// A continuous chord, bass, falling-pitch kick, snare and eighth-note hats.
// Limiting the mix close to 0 dBFS masks the kick in the full-band level.
struct Music {
    std::mt19937 rng{41};
    double beat = 0, kick = -10, snare = -10, hat = -10;
    int previous = -1, index = 0;
    float noise = 0, peak = 0;

    float random() { return rng() / 2147483648.f - 1.f; }
    void block(Audio &audio, std::int64_t ms, float bpm, bool syncopated) {
        std::array<float, 960> samples;
        for (int i = 0; i < 480; ++i) {
            const double t = index++ / 48000.;
            const int slot = int(beat * 8);
            if (slot != previous) {
                const int n = slot / 8 % 16, part = slot % 8;
                if (part == 0 && !(syncopated && (n == 8 || n == 11 || n == 15)))
                    kick = t;
                if (syncopated && ((n == 7 && part == 6) || (n == 3 && part == 4) || (n == 11 && part == 5)))
                    kick = t;
                if (part == 0 && n % 2)
                    snare = t;
                if (part % 4 == 0)
                    hat = t;
                previous = slot;
            }
            const double x = t - kick, phase = 2 * M_PI * t;
            const float drum = .46 * std::exp(-14 * x) * std::sin(2 * M_PI * (49 * x - 1.8 * std::exp(-50 * x)));
            const float bed = .25 * std::sin(82.407 * phase) + .23 * std::sin(220 * phase) +
                              .15 * std::sin(329.6 * phase) + .14 * std::sin(392 * phase);
            const float clap = .19 * std::exp(-21 * (t - snare)) * random();
            const float next = random();
            const float hats = .085 * std::exp(-67 * (t - hat)) * (next - noise);
            noise = next;
            samples[2 * i] = std::tanh(3.4f * (bed + drum + clap + hats));
            samples[2 * i + 1] = std::tanh(3.4f * (bed + drum + clap - hats));
            peak = std::max(peak, std::abs(samples[2 * i]));
            beat += bpm / (60. * 48000);
        }
        // Two fragments arrive in one poll. The display reads at a lower rate.
        audio.collect(0, samples.data(), 128, 2, unity, 1, ms, true);
        audio.collect(0, samples.data() + 256, 352, 2, unity, 1, ms, true);
    }
};

void compressedMusic() {
    for (int bpm : {97, 123, 138, 174}) {
        Audio audio;
        audio.select({{0}}, LevelMode::Follow, 128);
        Music music;
        int good = 0, locked = 0;
        // Cross the two-hour mark in the capture clock during a continuous mix.
        for (int i = 0; i < 1400; ++i) {
            const auto ms = 7200000LL + (i - 700) * 10;
            music.block(audio, ms, bpm, i > 600);
            if (i % 3)
                continue;
            const auto f = audio.frame(ms);
            if (i <= 400)
                continue;
            assert(f.beatPhase >= 0 && f.beatPhase < 1);
            if (f.tempoConfidence > .2f) {
                ++locked;
                if (std::abs(f.bpm - bpm) < 2 &&
                    std::abs(std::remainder(f.beatPhase - music.beat, 1.)) < .12)
                    ++good;
            }
        }
        assert(music.peak > .99f);
        assert(locked > 320 && good > 300);
    }
}

void mixChanges() {
    Audio audio;
    audio.select({{0}}, LevelMode::Follow, 64);
    Music music;
    for (int i = 0; i < 3800; ++i) {
        const float target = i < 800 ? 123 : i < 1600 ? 151 : i < 2400 ? 96 : 96 + (i - 2400) / 100.f;
        const int ms = (i + 1) * 10;
        music.block(audio, ms, target, false);
        if (i % 3)
            continue;
        const auto f = audio.frame(ms);
        if (i >= 2400 || i % 800 > 450)
            assert(f.tempoConfidence > .2f && std::abs(f.bpm - target) < 3);
    }
    for (int i = 1; i <= 110; ++i) {
        const auto ms = 38000 + i * 10;
        audio.collect(0, nullptr, 480, 2, unity, 1, ms);
        audio.frame(ms);
    }
    assert(audio.frame(39100).tempoConfidence == 0);
}

void shiftedBeat() {
    Audio audio;
    audio.select({{0}}, LevelMode::Follow, 64);
    Music music;
    for (int i = 0; i < 1500; ++i) {
        // Shift the beat by half a cycle without changing tempo.
        if (i == 600)
            music.beat += .5;
        const int ms = (i + 1) * 10;
        music.block(audio, ms, 125, false);
        if (i % 3)
            continue;
        const auto f = audio.frame(ms);
        if ((i > 400 && i < 600) || i >= 1200) {
            assert(f.tempoConfidence > .2f && std::abs(f.bpm - 125) < 2);
            assert(std::abs(std::remainder(f.beatPhase - music.beat, 1.)) < .12);
        }
    }
}

void irregularNoise() {
    for (bool bursts : {true, false}) {
        Audio audio;
        audio.select({{0}}, LevelMode::Follow, 64);
        std::mt19937 rng{71};
        int next = 0;
        float gain = 0;
        int falseBeats = 0;
        for (int t = 0; t < 1500; ++t) {
            if (t == next) {
                next += 14 + rng() % 75;
                gain = .95f;
            }
            float samples[480];
            for (auto &x : samples)
                x = (rng() / 2147483648.f - 1.f) * (bursts ? .08f + gain : .5f);
            gain *= .8f;
            audio.collect(0, samples, 480, 1, unity, 1, t * 10);
            if (t % 3 == 2 && audio.frame(t * 10).tempoConfidence > .2f)
                ++falseBeats;
        }
        assert(falseBeats == 0);
    }
}

void sustainedBass() {
    Audio audio;
    audio.select({{0}}, LevelMode::Follow);
    // A sustained bass tone can vary significantly between adjacent 10 ms
    // blocks. A second steady tone a few Hz away also produces interference.
    for (int frequency : {21, 24, 30}) {
        for (bool pair : {false, true}) {
            audio.clear(0);
            for (int t = 10; t <= 4500; t += 10) {
                float samples[480];
                for (int i = 0; i < 480; ++i) {
                    samples[i] = .3f * sine(t * 48 + i, frequency);
                    if (pair)
                        samples[i] += .45f * sine(t * 48 + i, frequency + 12);
                }
                audio.collect(0, samples, 480, 1, unity, 1, t);
                const auto frame = audio.frame(t);
                assert(frame.tempoConfidence == 0);
                if (t == 10) assert(frame.beat > .8f);
            }
        }
    }
}

void queuedAudio() {
    Audio audio;
    audio.select({{2}}, LevelMode::Independent);
    float samples[480];
    std::fill_n(samples, 480, .1f);
    audio.collect(2, samples, 480, 1, unity, 1, 10, true);
    audio.frame(10);
    // After a large fader cut two pending fragments still have the old gain.
    for (int t : {20, 30, 40}) {
        if (t == 40) std::fill_n(samples, 480, .0001f);
        audio.collect(2, samples, 480, 1, unity, .001, t, true);
        assert(std::abs(peak(audio.frame(t).waveL) - .1f) < .0001);
    }
}

void frequencyAttacks() {
    Audio audio;
    audio.select({{1}}, LevelMode::Follow);
    // A right-channel note should get its own accent over a steady left tone.
    for (int t = 10; t <= 1000; t += 10) {
        feed(audio, 1, t, .2f, 0);
        audio.frame(t);
    }
    for (int t = 1010; t <= 1080; t += 10) {
        feed(audio, 1, t, .2f, .2f);
        audio.frame(t);
    }
    const auto hit = audio.frame(1080);
    assert(hit.rise[row(1500)] > .25f && hit.rise[row(375)] < .02f);
    assert(audio.frame(1081).rise == hit.rise);
    for (int t = 1090; t <= 2000; t += 10) {
        feed(audio, 1, t, .2f, .2f);
        audio.frame(t);
    }
    assert(audio.frame(2000).rise[row(1500)] < .02f);
    audio.clear(1);
    assert(audio.frame(2001).rise == Frame{}.rise);
}

void independentPower() {
    Audio audio;
    audio.select({{1}}, LevelMode::Follow, 64);
    float samples[960];
    for (int t = 10; t <= 300; t += 10) {
        for (int i = 0; i < 480; ++i) {
            samples[2*i] = .5f * sine(t * 48 + i, 46.875);
            samples[2*i+1] = .25f * sine(t * 48 + i, 9609.375);
        }
        audio.collect(1, samples, 480, 2, unity, 1, t);
        audio.frame(t);
    }
    const auto original = audio.frame(300).frequencies.power;
    assert(std::abs(original[FrequencyPower::bin(46.875)] - .25f) < .001f);
    assert(std::abs(original[FrequencyPower::bin(9609.375)] - .0625f) < .001f);
    assert(original[FrequencyPower::bin(9700)] < 1.e-7f);
    assert(FrequencyPower::bin(20000) < FrequencyPower::count);
    for (int bands : bandCounts) {
        audio.select({{1}}, LevelMode::Follow, bands);
        assert(original == audio.frame(300).frequencies.power);
    }
    for (int t = 310; t <= 500; t += 10) {
        audio.collect(1, nullptr, 480, 2, unity, 1, t);
        audio.frame(t);
    }
    const auto silent = audio.frame(500);
    assert(silent.frequencies.power == FrequencyPower{}.power);
    assert(*std::max_element(silent.left.begin(), silent.left.end()) > 0);
}

void socketSpectrumDemand() {
    Audio audio;
    audio.setSpectrumEnabled(false);
    audio.select({{1}}, LevelMode::Independent);
    // Keep a PCM subscription crossing 2^32 frames while a spectrum
    // subscriber joins and leaves. The grab of the current mix must not
    // change the sample clock, feed old samples again or reset levels.
    constexpr auto start = (std::int64_t{1} << 32) / 48 - 200;
    float samples[480];
    for (int i = 0; i < 480; ++i) samples[i] = .25f * sine(i, 1000);
    Block block;
    for (int ms = 10; ms <= 240; ms += 10) {
        audio.collect(1, samples, 480, 1, unity, 1, start + ms);
        const auto frame = audio.frame(start + ms, &block);
        assert(block.frames == 480 && block.first == (start + ms - 10) * 48);
        assert(block.gap == (ms == 10) && frame.level > 0);
        if (ms == 210) {
            assert(frame.left[row(1000)] > .7f);
            audio.setSpectrumEnabled(false);
        } else {
            assert(frame.left == Frame{}.left && frame.frequencies.power == FrequencyPower{}.power);
        }
        if (ms == 200) {
            audio.setSpectrumEnabled(true);
            const auto warm = audio.frame(start + ms, &block);
            assert(warm.left[row(1000)] > .7f && warm.right == warm.left);
            assert(warm.level == frame.level && warm.waveL == frame.waveL && block.frames == 0);
        }
    }
}

void liveFidelity() {
    Audio audio;
    audio.select({{1}}, LevelMode::Independent);
    for (int t = 10; t <= 200; t += 10) {
        feed(audio, 1, t, .2f, .1f);
        audio.frame(t);
    }
    const auto before = audio.frame(200);
    for (int count : bandCounts) {
        audio.select({{1}}, LevelMode::Independent, count);
        const auto after = audio.frame(200);
        assert(after.bands == count && after.waveL == before.waveL && after.waveR == before.waveR);
        assert(after.level == before.level && after.beat == before.beat && after.peakL == before.peakL);
        assert(after.left[std::lround((count - 1) * std::log10(375. / 20.) / 3)] > .78f);
        assert(std::all_of(after.rise.begin(), after.rise.begin() + count, [](float v) { return v == 0; }));
    }
    audio.clear(1);
    assert(audio.frame(201).bands == 4096 && audio.frame(201).left == Frame{}.left);
    audio.select({{1}}, LevelMode::Independent, 123);
    assert(audio.frame(201).bands == 512);
}
} // namespace

int main() {
    mixing();
    levels();
    beats();
    tempo();
    compressedMusic();
    mixChanges();
    shiftedBeat();
    irregularNoise();
    sustainedBass();
    queuedAudio();
    frequencyAttacks();
    independentPower();
    socketSpectrumDemand();
    liveFidelity();
}
