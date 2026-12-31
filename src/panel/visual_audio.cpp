#include "visual_audio.h"
#include "mixer_spectrum.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace Viz {
namespace {
constexpr int perMs = 48, window = 8192, skew = 36 * perMs;
constexpr int capacity = window + skew;
using Stereo = std::array<float, 2>;
using Time = std::int64_t;

float sample(float x) {
    return std::isfinite(x) ? std::clamp(x, -1.f, 1.f) : 0.f;
}

// A single gain for both rails preserves stereo balance. Track active 10 ms
// blocks in sample time so the response does not depend on the display rate.
struct Normalization {
    float gain = 1, energy = 0;
    int count = 0;
    void feed(Stereo pair) {
        energy += .5f * (pair[0] * pair[0] + pair[1] * pair[1]);
        if (++count < perMs * 10)
            return;
        const float rms = std::sqrt(energy / count);
        count = 0;
        energy = 0;
        // Don't turn up the noise floor during pauses or start the next
        // phrase with full boost. Reduce loud peaks faster than we raise gain.
        const float target = rms < .00032f ? 1.f : std::min(100.f, .14f / rms);
        gain += (target - gain) * (target < gain ? .47f : .045f);
    }
};

struct Tap {
    std::array<Stereo, capacity> ring{};
    int head = 0, valid = 0, pending = 0;
    Time arrival = 0, end = 0;
    float trim = 1;
    float lastFader = 0, guardFader = 0;
    Time guardUntil = 0;
    Normalization automatic;
    // Timestamp a batch once, even when Pulse hands us several fragments
    // in the same poll. Thereafter count samples to avoid timer jitter.
    void commit() {
        if (!pending)
            return;
        const auto clock = arrival * perMs;
        if (valid == pending || std::abs(end + pending - clock) > skew)
            end = clock;
        else
            end += pending;
        pending = 0;
    }
    void mix(Time until, float *out) const {
        // Read the same time interval from each input. Short reads and
        // offline sources contribute silence, never recycled samples.
        const auto first = std::max(until - window, end - valid);
        const auto last = std::min(until, end);
        if (last <= first)
            return;
        int pos = int(head + capacity - (end - first)) % capacity;
        out += (first - (until - window)) * 2;
        const float scale = trim * automatic.gain;
        for (auto i = first; i < last; ++i) {
            *out++ += ring[pos][0] * scale;
            *out++ += ring[pos][1] * scale;
            if (++pos == capacity) pos = 0;
        }
    }
};

// Infer a beat grid in 10 ms blocks of the aligned mix. Keep absolute
// sample time integral and convert only short relative intervals to float.
struct Tempo {
    using Bands = std::array<float, 3>;
    struct Hit {
        Time tick;
        float weight;
    };
    std::array<Hit, 48> hits{};
    std::array<Bands, 8> blocks{};
    Bands background{};
    int count = 0, quiet = 0;
    Time now = 0, lastGrid = 0;
    float period = 0, phase = 0, quality = 0;
    int displaced = 0;
    float previousLow = 0, previous = 0, older = 0, average = 0;

    float accent(const Bands &power) {
        blocks[now % blocks.size()] = power;
        const float bed = background[0] + background[1] + background[2];
        // Keep the 50 ms guard for a nearly pure sub-bass signal. Two
        // sustained notes can otherwise beat against each other like a kick.
        float low = 0;
        for (int j = 0; j < 5; ++j)
            low += blocks[(now - j + blocks.size()) % blocks.size()][0] / 5;
        const bool sustained = background[0] > .93f * bed &&
                               (low <= 1.45f * previousLow || low <= 1.65f * background[0]);
        previousLow = low;

        // A mastered track can keep the same overall level while energy
        // moves between bands. Measure positive contrast independently
        // over 40 ms for bass and 20 ms for faster mid/treble attacks.
        float rise = 0;
        for (int i = 0; i < 3; ++i) {
            const int size = i == 0 ? 4 : 2;
            float current = 0, before = 0;
            for (int j = 0; j < size; ++j) {
                const auto index = now - j + blocks.size();
                current += blocks[index % blocks.size()][i] / size;
                before += blocks[(index - size) % blocks.size()][i] / size;
            }
            // A broadband floor keeps a tiny, noisy band from dominating.
            const float floor = background[i] + bed * (i == 0 ? .08f : .002f) + .00002f;
            const float contrast = (current - 1.22f * before) / (current + before + floor);
            rise += (i == 0 ? 2.f : 1.f) * std::max(0.f, contrast);
            background[i] += .04f * (current - background[i]);
        }
        return sustained ? 0.f : rise;
    }

    void estimate() {
        if (count < 5)
            return;
        float best = 0, candidate = 0, offset = 0, certainty = 0;
        // Search 60–200 BPM at quarter-block spacing. Require a common
        // phase across multiple beats to reject coincidental intervals.
        for (int q = 120; q <= 400; ++q) {
            const float length = q * .25f;
            const float tolerance = std::min(3.25f, .09f * length);
            const float range = std::max(365.f, 5 * length);
            for (int k = count - 1; k >= 0 && now - hits[k].tick < length; --k) {
                const float origin = now - hits[k].tick;
                int matches = 0;
                float total = 0, strength = 0, occupancy = 0, oldest = 0;
                float sums[2]{}, counts[2]{};
                for (int i = count - 1; i >= 0; --i) {
                    const float age = now - hits[i].tick;
                    if (age > range)
                        break;
                    oldest = age;
                    const float weight = hits[i].weight / (1.f + .005f * age);
                    total += weight;
                    const int beat = int((age - origin) / length + .5f);
                    const float error = std::abs(age - origin - beat * length) / tolerance;
                    if (error >= 1)
                        continue;
                    strength += weight * (1 - error * error);
                    occupancy += 1 - error * error;
                    ++matches;
                    sums[beat % 2] += hits[i].weight;
                    counts[beat % 2] += 1;
                }
                // Require both regularly occupied beats and enough of the
                // recent accent energy to reject chance matches in noise.
                const int beats = 1 + int((oldest - origin) / length + .5f);
                const float fill = occupancy / beats, share = strength / total;
                const bool tracking = std::abs(length - period) < period * .06f &&
                                      now - lastGrid < 2.25f * period;
                if (matches < 5 || fill < (!tracking && matches <= 6 ? .90f : .68f) || share < .32f)
                    continue;
                const float confidence = std::clamp((fill * share - .28f) / .18f, 0.f, 1.f);
                float score = strength * (.6f + .4f * fill);
                // A fast sequence of consistently alternating loud/soft
                // attacks is more likely to include the offbeats.
                const float even = sums[0] / std::max(1.f, counts[0]);
                const float odd = sums[1] / std::max(1.f, counts[1]);
                if (length < 45 && (share > .7f || length < 33) && std::min(even, odd) < .90f * std::max(even, odd))
                    score *= .3f;
                if (tracking)
                    score *= 1.2f;
                if (score > best && confidence > .25f) {
                    candidate = length;
                    best = score;
                    certainty = confidence;
                    // Compensate for the smoothing window and peak confirmation.
                    offset = std::fmod((origin + 2.5f) / length, 1.f);
                }
            }
        }
        if (!candidate)
            return;
        // Brief fills should not flip a locked grid to half or double
        // tempo. Keep the waiting time shorter on a fast subdivision.
        if (period > 0 && now - lastGrid < (candidate > period ? .75f : 1.6f) * period &&
            (std::abs(candidate - period * .5f) < period * .04f ||
             std::abs(candidate - period * 2.f) < period * .16f))
            return;
        if (period == 0 || now - lastGrid > 2.25f * period || std::abs(candidate - period) > .08f * period) {
            period = candidate;
            phase = offset;
            displaced = 0;
        } else {
            period += .5f * (candidate - period);
            const float error = std::remainder(phase - offset, 1.f);
            if (std::abs(error) < .25f) {
                phase -= .35f * error;
                displaced = 0;
            } else if (++displaced >= 5) {
                phase = offset;
                displaced = 0;
            }
            phase -= std::floor(phase);
        }
        lastGrid = now;
        quality = certainty;
    }

    void feed(Bands power, Frame &frame) {
        ++now;
        if (period > 0) {
            phase += 1 / period;
            phase -= std::floor(phase);
        }
        const float strength = accent(power);
        quiet = power[0] + power[1] + power[2] < 1.e-7f ? std::min(100, quiet + 1) : 0;
        if (quiet == 100 || (count && now - hits[count - 1].tick > 220)) {
            count = 0;
            quality = period = phase = 0;
        }
        if (previous >= strength && previous > older && previous > .13f + 1.6f * average &&
            (!count || now - hits[count - 1].tick >= 7)) {
            if (count == int(hits.size())) {
                std::move(hits.begin() + 1, hits.end(), hits.begin());
                --count;
            }
            hits[count++] = {now, std::min(1.f, previous)};
            estimate();
        }
        average += .05f * (strength - average);
        older = previous;
        previous = strength;
        // Unrelated attacks do not keep a lost clock alive.
        const float stale = period > 0 ? (now - lastGrid) / period : 3.f;
        frame.tempoConfidence = quality * std::clamp(5.f - .05f * quiet, 0.f, 1.f) *
                                std::clamp(2.25f - stale, 0.f, 1.f);
        frame.bpm = period > 0 ? 6000.f / period : 0;
        frame.beatPhase = phase;
    }
};

// Detect transients independently of the longer FFT windows. A short
// refractory period prevents one drum hit from generating several beats.
struct Envelopes {
    Tempo tempo;
    Stereo low{}, upper{}, peaks{};
    float power = 0, bass = 0, mid = 0, high = 0, background = 0;
    int count = 0, hold = 0;

    void feed(float l, float r, Frame &frame) {
        const Stereo pair{l, r};
        for (int c = 0; c < 2; ++c) {
            const float x = pair[c];
            peaks[c] = std::max(peaks[c], std::abs(x));
            low[c] += .0233f * (x - low[c]);     // 180 Hz
            upper[c] += .368f * (x - upper[c]); // 3.5 kHz
            const float m = upper[c] - low[c], h = x - upper[c];
            power += x * x;
            bass += low[c] * low[c];
            mid += m * m;
            high += h * h;
        }
        if (++count < perMs * 10)
            return;
        const float divisor = 1.f / (2 * count);
        const float onset = (power + 2.f * bass) * divisor;
        tempo.feed({bass * divisor, mid * divisor, high * divisor}, frame);
        frame.beat *= .90f;
        if (hold)
            --hold;
        else if (onset > .000025f && onset > 2.7f * background) {
            frame.beat = 1;
            hold = 11;
        }
        background += .065f * (onset - background);
        // Respond to quiet passages without flattening the relative levels.
        auto envelope = [divisor](float &value, float energy) {
            const float next = std::min(1.f, std::sqrt(2.f * std::sqrt(energy * divisor)));
            value = std::max(value * .91f, next);
        };
        envelope(frame.level, power);
        envelope(frame.bass, bass);
        envelope(frame.mid, mid);
        envelope(frame.high, high);
        frame.peakL = std::max(peaks[0], frame.peakL * .88f);
        frame.peakR = std::max(peaks[1], frame.peakR * .88f);
        peaks = {};
        count = 0;
        power = bass = mid = high = 0;
    }
};
} // namespace

struct Audio::State {
    std::map<int, Tap> taps;
    LevelMode mode = LevelMode::Follow;
    std::array<float, window * 2> mix{};
    VisualSpectrum spectrum;
    std::array<float, bandCounts.back()> background{};
    Envelopes envelopes;
    Frame cached;
    Time cursor = 0;
    bool fresh = false;

    void updateSpectrum(int added, bool remap = false) {
        spectrum.collect(mix.data() + (window - added) * 2, added, 2);
        spectrum.advance({1.f, 1.f}, std::max(1, added / perMs), true, &cached.frequencies);
        cached.bands = spectrum.bands();
        cached.left = spectrum.frame()[0];
        cached.right = spectrum.frame()[1];
        if (remap)
            cached.rise = {};
        // Give a new note a brief accent even when the overall mix stays loud.
        // Follow each band in sample time, independent of GPU refresh and speed.
        const float follow = 1.f - std::exp(-float(added) / (perMs * 160));
        for (int i = 0; i < cached.bands; ++i) {
            const float level = std::max(cached.left[i], cached.right[i]);
            if (remap)
                background[i] = level;
            const float diff = level - background[i];
            background[i] += follow * diff;
            cached.rise[i] = std::max(0.f, diff);
        }
    }

    // Rebuild from the remaining sources immediately after mute or removal.
    // The FFT decay and beat detector must not leak a retired input.
    void invalidate() {
        spectrum.reset();
        background = {};
        envelopes = {};
        cached = {};
        fresh = false;
    }
};

Audio::Audio() = default;
Audio::~Audio() = default;

void Audio::select(const QList<Input> &inputs, LevelMode mode, int bands) {
    selectedBands = validBandCount(bands) ? bands : 512;
    if (inputs.isEmpty()) {
        state.reset();
        return;
    }
    if (!state || mode != state->mode) {
        state = std::make_unique<State>();
        state->mode = mode;
    }
    for (auto it = state->taps.begin(); it != state->taps.end();) {
        if (std::none_of(inputs.begin(), inputs.end(), [&](Input input) { return it->first == input.index; })) {
            it = state->taps.erase(it);
            state->invalidate();
        } else {
            ++it;
        }
    }
    for (auto input : inputs) {
        auto &tap = state->taps[input.index];
        const auto db = mode == LevelMode::Independent && std::isfinite(input.gainDb)
                            ? std::clamp(input.gainDb, -60.f, 36.f) : 0.f;
        const float trim = std::pow(10.f, db / 20.f);
        if (tap.trim != trim) {
            tap.trim = trim;
            state->invalidate();
        }
    }
    if (state->spectrum.bands() != selectedBands) {
        state->spectrum.setBands(selectedBands);
        // Reanalyze the existing aligned mix. A change of display resolution
        // must not replay the samples through the beat or peak detectors.
        if (spectrumEnabled && state->fresh)
            state->updateSpectrum(window, true);
    }
}

void Audio::setSpectrumEnabled(bool enabled) {
    if (spectrumEnabled == enabled) return;
    spectrumEnabled = enabled;
    if (!state) return;
    if (enabled) {
        // A late subscriber gets the current mix without replaying the
        // window through the beat detector or the outgoing PCM stream.
        if (state->fresh) state->updateSpectrum(window, true);
    } else {
        state->spectrum.reset();
        state->background = {};
        state->cached.left = state->cached.right = state->cached.rise = {};
        state->cached.frequencies = {};
    }
}

bool Audio::selected(int index) const {
    return state && state->taps.count(index);
}

bool Audio::empty() const {
    return !state;
}

void Audio::clear(int index) {
    if (!selected(index)) return;
    auto &tap = state->taps.at(index);
    if (!tap.valid) return;
    tap.pending = tap.valid = tap.head = 0;
    tap.lastFader = tap.guardFader = 0;
    tap.guardUntil = 0;
    tap.automatic = {};
    tap.ring.fill({});
    state->invalidate();
}

void Audio::collect(int index, const float *data, size_t frames, int channels, Stereo scale,
                    float fader, Time nowMs, bool includesVolume) {
    if (!selected(index) || !frames || (channels != 1 && channels != 2))
        return;
    if (scale == Stereo{} || !(fader > 0) || !std::isfinite(fader)) {
        clear(index);
        return;
    }
    auto &tap = state->taps.at(index);
    if (tap.valid && nowMs - tap.arrival > 100)
        clear(index);
    // meterScale already incorporates the device fader for pre-volume
    // monitors. Dividing out its common component works for both monitor
    // types and leaves per-channel balance intact. Never invert silence.
    if (state->mode == LevelMode::Independent) {
        // A local fader move reaches us before the already queued capture
        // fragments. Never amplify those old samples by a large inverse gain.
        if (includesVolume) {
            if (nowMs >= tap.guardUntil) tap.guardFader = 0;
            if (fader < tap.lastFader * .8f) {
                tap.guardFader = std::max(tap.guardFader, tap.lastFader);
                tap.guardUntil = nowMs + 20;
            }
            tap.lastFader = fader;
            fader = std::max(fader, tap.guardFader);
        }
        for (float &v : scale)
            v /= fader;
    }
    if (frames > capacity) {
        if (data) data += (frames - capacity) * channels;
        frames = capacity;
    }
    for (size_t i = 0; i < frames; ++i) {
        Stereo pair{};
        if (data) {
            pair = {sample(data[0] * scale[0]), sample(data[channels - 1] * scale[1])};
            data += channels;
        }
        tap.ring[tap.head] = pair;
        if (++tap.head == capacity) tap.head = 0;
        if (state->mode == LevelMode::Normalize) tap.automatic.feed(pair);
    }
    tap.arrival = nowMs;
    tap.valid = std::min(capacity, tap.valid + int(frames));
    tap.pending = std::min(capacity, tap.pending + int(frames));
}

Frame Audio::frame(Time nowMs, Block *block) {
    if (block) *block = {};
    if (!state) return Frame{selectedBands};
    auto &s = *state;
    Time latest = 0;
    bool active = false;
    for (auto &[id, tap] : s.taps) {
        if (tap.valid && nowMs - tap.arrival > 100) clear(id);
        if (!tap.valid) continue;
        tap.commit();
        latest = std::max(latest, tap.end);
        active = true;
    }
    if (!active) return Frame{selectedBands};
    // Normally consume up to the slower source. A stalled source cannot
    // hold up another one beyond the bounded alignment window.
    auto until = latest;
    for (const auto &[id, tap] : s.taps)
        if (tap.valid && latest - tap.end <= skew)
            until = std::min(until, tap.end);
    if (s.fresh && until <= s.cursor) return s.cached;
    const int added = s.fresh ? int(std::min<Time>(window, until - s.cursor)) : window;
    // The analyzer may rebuild its full window after a reset. Stream only
    // the new suffix, never the zero padding or already delivered history.
    const auto previous = s.cursor;
    s.cursor = until;
    s.fresh = true;
    s.mix.fill(0);
    for (const auto &[id, tap] : s.taps)
        if (tap.valid) tap.mix(until, s.mix.data());
    if (block) {
        auto first = until;
        for (const auto &[id, tap] : s.taps)
            if (tap.valid) first = std::min(first, tap.end - tap.valid);
        first = std::max({first, previous, until - window});
        if (first < until)
            *block = {s.mix.data() + 2 * (window - (until - first)), int(until - first),
                      first, previous != first || !previous};
    }
    auto &result = s.cached;
    const auto *samples = s.mix.data() + (window - added) * 2;
    for (int i = 0; i < added; ++i)
        s.envelopes.feed(sample(samples[2 * i]), sample(samples[2 * i + 1]), result);
    for (size_t i = 0; i < result.waveL.size(); ++i) {
        const auto pos = (window - result.waveL.size() + i) * 2;
        result.waveL[i] = sample(s.mix[pos]);
        result.waveR[i] = sample(s.mix[pos + 1]);
    }
    if (spectrumEnabled) s.updateSpectrum(added);
    return result;
}
} // namespace Viz
