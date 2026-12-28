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

// Infer a beat grid from recent attacks, in 10 ms blocks of the aligned mix.
// A recurring pulse can survive a missed hit or a syncopated note. A single
// loud attack, a sustained tone and the display frame rate cannot set a BPM.
struct Tempo {
    struct Hit {
        Time tick;
        float weight;
    };
    std::array<Hit, 48> hits{};
    int count = 0;
    Time now = 0;
    float period = 0, phase = 0, quality = 0;
    float floor = 0, previous = 0;
    std::array<float, 5> recent{};

    void estimate() {
        if (count < 4)
            return;
        // Compare intervals of up to four beats. Reward one-beat intervals
        // most and let older intervals lose influence as the tempo changes.
        float best = 0, candidate = 0, support = 0;
        for (int i = 1; i < count; ++i)
            support += hits[i].weight / (1 + (now - hits[i].tick) * .008f);
        // Search between the sample blocks. Rounding a 132 BPM period to
        // 45 blocks accumulates more error than its 91-block half tempo.
        for (int quarterTicks = 120; quarterTicks <= 400; ++quarterTicks) {
            const float length = quarterTicks * .25f;
            constexpr float tolerance = 4.f;
            float score = 0, weightedLength = 0;
            for (int i = 1; i < count; ++i) {
                const float recency = 1 / (1 + (now - hits[i].tick) * .008f);
                for (int j = i - 1; j >= 0; --j) {
                    const int delta = int(hits[i].tick - hits[j].tick);
                    if (delta > 4 * length + tolerance)
                        break;
                    const int beats = int(delta / length + .5f);
                    const float error = std::abs(delta - beats * length);
                    if (!beats || error >= tolerance)
                        continue;
                    const float adjacent = i == j + 1 && beats == 1 ? 1.35f : 1.f;
                    const float weight = recency * std::min(hits[i].weight, hits[j].weight) *
                                         (1 - error * error / (tolerance * tolerance)) * adjacent / beats;
                    score += weight;
                    weightedLength += weight * delta / beats;
                }
            }
            if (score > best) {
                best = score;
                candidate = weightedLength / score;
            }
        }
        quality = std::clamp((best / support - .35f) / .9f, 0.f, 1.f);
        if (quality < .25f)
            return;
        if (period == 0 || std::abs(candidate - period) > .08f * period) {
            period = candidate;
            phase = 0;
        } else {
            period += .32f * (candidate - period);
            // Only pull toward hits close to a predicted beat, never an offbeat.
            const float error = std::remainder(phase, 1.f);
            if (std::abs(error) < .2f)
                phase -= .35f * error;
        }
    }

    void feed(float energy, Frame &frame) {
        ++now;
        if (period > 0) {
            phase += 1 / period;
            phase -= std::floor(phase);
        }
        if (count && now - hits[count - 1].tick > 220) {
            count = 0;
            quality = period = phase = 0;
        }
        // One 10 ms block can contain a trough of a steady sub-bass tone.
        // Cover a full 20 Hz cycle without delaying the Beat control.
        recent[now % recent.size()] = energy;
        energy = 0;
        for (float block : recent)
            energy += block / recent.size();
        // Fast and slow energy comparisons reject sustained notes and hiss.
        if ((!count || now - hits[count - 1].tick >= 9) && energy > .000025f &&
            energy > 1.65f * floor && energy > 1.45f * previous) {
            if (count == int(hits.size()) || (count && now - hits[0].tick > 640)) {
                std::move(hits.begin() + 1, hits.begin() + count, hits.begin());
                --count;
            }
            hits[count++] = {now, std::sqrt(std::sqrt(energy))};
            estimate();
        }
        previous = energy;
        floor += .075f * (energy - floor);
        const float stale = period > 0 ? (now - hits[count - 1].tick) / period : 3.f;
        frame.tempoConfidence = quality * std::clamp(2.25f - stale, 0.f, 1.f);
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
        tempo.feed(onset, frame);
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
        if (state->fresh)
            state->updateSpectrum(window, true);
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

Frame Audio::frame(Time nowMs) {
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
    s.cursor = until;
    s.fresh = true;
    s.mix.fill(0);
    for (const auto &[id, tap] : s.taps)
        if (tap.valid) tap.mix(until, s.mix.data());
    auto &result = s.cached;
    const auto *samples = s.mix.data() + (window - added) * 2;
    for (int i = 0; i < added; ++i)
        s.envelopes.feed(sample(samples[2 * i]), sample(samples[2 * i + 1]), result);
    for (size_t i = 0; i < result.waveL.size(); ++i) {
        const auto pos = (window - result.waveL.size() + i) * 2;
        result.waveL[i] = sample(s.mix[pos]);
        result.waveR[i] = sample(s.mix[pos + 1]);
    }
    s.updateSpectrum(added);
    return result;
}
} // namespace Viz
