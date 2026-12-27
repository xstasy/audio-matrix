#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace spatial {
constexpr int taps = 192;
// This field occupies former padding in the shared v7 kernel. Require
// an explicit tag so old writers do not turn the effect on by accident.
enum class Upmix : std::uint16_t { Adaptive = 0, Full = 0x7131 };
struct Kernel {
    bool enabled = false;
    Upmix upmix = Upmix::Adaptive;
    float fir[2][8][taps]{};
    int sideDelay = 0;
    float depth = 0;
    float room = 0;
};
static_assert(offsetof(Kernel, fir) == 4 && sizeof(Kernel) == 12304);
struct Slot {
    unsigned seq;
    Kernel kernel;
};
// One LV2 instance publishes block peaks for each route while its map is
// visible. Positive finite IEEE-754 values sort in unsigned bit order.
struct Meter {
    unsigned lease = 0;
    unsigned bits[8]{};
    static_assert(sizeof(float) == sizeof(unsigned) && __atomic_always_lock_free(sizeof(unsigned), nullptr));
    unsigned requested() const { return __atomic_load_n(&lease, __ATOMIC_ACQUIRE); }
    void publish(unsigned remaining, unsigned frames, const float *peak, float gain) {
        for (int i = 0; i < 8; ++i) {
            float value = peak ? peak[i] * std::abs(gain) : 0.f;
            if (!peak || !gain) {
                __atomic_store_n(&bits[i], 0u, __ATOMIC_RELEASE);
            } else if (value > 0 && std::isfinite(value)) {
                unsigned next;
                std::memcpy(&next, &value, sizeof(next));
                if (next > __atomic_load_n(&bits[i], __ATOMIC_RELAXED))
                    __atomic_store_n(&bits[i], next, __ATOMIC_RELEASE);
            }
        }
        auto left = remaining - std::min(remaining, frames);
        __atomic_compare_exchange_n(&lease, &remaining, left, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    }
    std::array<float, 8> take() {
        std::array<float, 8> peak{};
        unsigned active = __atomic_exchange_n(&lease, 12000u, __ATOMIC_ACQ_REL);
        for (int i = 0; i < 8; ++i) {
            auto sample = __atomic_exchange_n(&bits[i], 0u, __ATOMIC_ACQ_REL);
            if (active)
                std::memcpy(&peak[i], &sample, sizeof(sample));
        }
        return peak;
    }
};
// Cascaded all-pass sections diffuse the difference signal without
// repeating the center or adding a pair of full-band slap echoes.
template <int size> struct Diffuser {
    float buffer[size * 4]{};
    int length = size;
    int index = 0;
    float run(float x, float g) {
        float y = buffer[index] - g * x;
        float next = x + g * y;
        buffer[index] = std::abs(next) < 1e-18f ? 0.f : next;
        index = (index + 1) % length;
        return y;
    }
};
// Analyze the original input before deriving any virtual channels.
// Coefficients are specified at the 48 kHz kernel reference rate.
struct Ambience {
    float left = 0, right = 0, cross = 0, fast = 0, spread = 0, native = 0;
    float stereo = 0, width = 0;
    unsigned hold = 0, duration = 9600;
    float slow = .00065f, attack = .009f, rise = .008f, release = .00012f;
    float analyze(const float *in) {
        const float l = in[0], r = in[1];
        left += slow * (l * l - left);
        right += slow * (r * r - right);
        cross += slow * (l * r - cross);
        fast += attack * (l * l + r * r - fast);

        // A bus can carry stereo and discrete content simultaneously.
        // Keep priority through short gaps, recover over several hundred ms.
        for (int i = 2; i < 8; ++i)
            if (std::abs(in[i]) > .0005f)
                hold = duration;
        native += hold ? rise * (1 - native) : -release * native;
        if (native > .99999f)
            native = 1;
        if (hold)
            --hold;

        const float total = left + right + 1e-9f;
        const float incoherent = std::max(0.f, 1 - 2 * std::abs(cross) / total);
        const float balance = 2 * std::min(left, right) / total;
        const float sustained = std::clamp(2.8f - fast / total, 0.f, 1.f);
        const float target = balance * incoherent * sustained;
        spread += (target > spread ? slow : rise) * (target - spread);
        // Full uses the mid signal for independent wall reflections only
        // when the input has real stereo width. Leave centered voices dry.
        const float difference = (left + right - 2 * cross) / total;
        const float wide = std::clamp(40.f * (difference - .01f), 0.f, 1.f);
        width += (wide > width ? slow : rise) * (wide - width);
        stereo += slow * ((hold ? 0.f : balance) - stereo);
        return spread * (1 - native);
    }
};

struct DelayLines {
    Ambience ambience;
    int tail[8]{};
    Diffuser<347> first;
    Diffuser<541> second;
    Diffuser<757> third;
    float diffuse[4096]{}, bass = 0, air = 0;
    float subFirst = 0, subSecond = 0;

    // Independent reflection patterns keep a centered source anchored while
    // increasing the apparent size of its surroundings.
    Diffuser<263> midFirst;
    Diffuser<409> midSecond;
    Diffuser<643> leftWall;
    Diffuser<823> rightWall;
    float walls[2][4096]{}, midBass = 0, midAir = 0;
    float history[8][8192]{};
    unsigned cursor = 0;
};
struct Renderer : private DelayLines {
    unsigned version = 0;
    // The panel publishes 48 kHz impulse responses. Scale the impulse delays,
    // never the incoming audio. Fractional taps share energy across neighbours.
    struct Response {
        bool enabled = false;
        float fir[2][8][taps * 4]{};
        int sideDelay = 0;
        float depth = 0, room = 0, full = 0;
    } current{}, target{};
    float scale;
    int length, fadeLength;
    int offsets[4] = {307, 417, 0, 127};
    float bassRate, airRate, midBassRate, midAirRate, releaseRate, subRate;
    Renderer(unsigned rate = 48000)
        : scale(rate / 48000.f), length(std::min(taps * 4, 4 * (int((taps - 1) * scale + 5) / 4))),
          fadeLength(rate / 100) {
        for (int &x : offsets)
            x = frames(x);
        reset();
    }
    int frames(int n) const { return int(std::lround(scale * n)); }
    float coefficient(float c) const { return scale == 1 ? c : 1 - std::pow(1 - c, 1 / scale); }
    void reset() {
        ambience.duration = frames(9600);
        ambience.slow = coefficient(.00065f);
        ambience.attack = coefficient(.009f);
        ambience.rise = coefficient(.008f);
        ambience.release = coefficient(.00012f);
        bassRate = coefficient(.025f);
        airRate = coefficient(.58f);
        midBassRate = coefficient(.021f);
        midAirRate = coefficient(.42f);
        releaseRate = coefficient(.00035f);
        subRate = 1 - std::exp(-2.f * 3.14159265f * 100.f / (48000.f * scale));
        first.length = frames(347);
        second.length = frames(541);
        third.length = frames(757);
        midFirst.length = frames(263);
        midSecond.length = frames(409);
        leftWall.length = frames(643);
        rightWall.length = frames(823);
    }
    int fade = 0;
    float headroom = 1;
    void begin(const Slot &s) {
        if (fade)
            return;
        auto v = __atomic_load_n(&s.seq, __ATOMIC_ACQUIRE);
        if (v == version || (v & 1))
            return;
        Kernel next = s.kernel;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (v != __atomic_load_n(&s.seq, __ATOMIC_RELAXED))
            return;
        version = v;
        // Restoring a disabled route must leave even its first block dry.
        if (!current.enabled && !next.enabled)
            return;
        prepare(target, next);
        fade = fadeLength;
    }
    void prepare(Response &result, const Kernel &next) const {
        result.enabled = next.enabled;
        result.full = next.enabled && next.upmix == Upmix::Full ? 1.f : 0.f;
        result.room = next.room;
        result.depth = next.depth;
        result.sideDelay = frames(next.sideDelay);
        for (int ear = 0; ear < 2; ++ear)
            for (int input = 0; input < 8; ++input) {
                auto *out = result.fir[ear][input];
                std::fill_n(out, length, 0.f);
                for (int i = 0; i < taps; ++i) {
                    const float t = scale * i;
                    const int j = int(t);
                    const float a = next.fir[ear][input][i];
                    out[j] += a * (1 - (t - j));
                    out[j + 1] += a * (t - j);
                }
            }
    }
    static float fold(const float *in, int ear) {
        return in[ear] + .7071f * in[2] + .35f * in[3] + .5f * (in[4 + ear] + in[6 + ear]);
    }
    float render(const Response &k, const float *in, int ear, float *parts) const {
        if (!k.enabled)
            return fold(in, ear);
        float out = 0;
        for (int input = 0; input < 8; ++input) {
            if (!tail[input])
                continue;
            const float *h = history[input] + cursor;
            const float *f = k.fir[ear][input];
            // Independent accumulators allow vectorization without fast-math.
            float a = 0, b = 0, c = 0, d = 0;
            static_assert(taps % 4 == 0);
            for (int i = 0; i < length; i += 4) {
                a += h[i] * f[i];
                b += h[i + 1] * f[i + 1];
                c += h[i + 2] * f[i + 2];
                d += h[i + 3] * f[i + 3];
            }
            const float sum = (a + b) + (c + d);
            if (parts)
                parts[input] = sum;
            out += sum;
        }
        // The common room return is not a discrete virtual speaker.
        return out + walls[ear][(cursor + fadeLength) & 4095] * k.depth;
    }
    void process(const float *in, float &l, float &r, float *peaks = nullptr) {
        if (!fade && !current.enabled) {
            l = fold(in, 0);
            r = fold(in, 1);
            return;
        }
        cursor = (cursor - 1) & 4095;
        const float blend = fade ? 1 - float(fade) / fadeLength : 0;
        const float room = current.room + blend * (target.room - current.room);
        const int delay = current.enabled ? current.sideDelay : target.sideDelay;
        const float adaptive = ambience.analyze(in);
        const float full = current.full + blend * (target.full - current.full);
        const float steer = full * (1 - ambience.native);
        const float send = adaptive + full * (ambience.stereo * (1 - ambience.native) - adaptive);
        // Route common bass to LFE, then share the remaining mid equally
        // between center and fronts. Compensate for their fold weights and
        // reserve headroom for reflections when there's stereo width.
        const float middle = .5f * (in[0] + in[1]);
        subFirst += subRate * (middle - subFirst);
        subSecond += subRate * (subFirst - subSecond);
        const float mix = steer * ambience.stereo;
        const float direct = mix * (1 - .25f * ambience.width);
        const float front = 1 - mix + .5f * direct;
        const float center = .7071f * direct * (middle - subSecond);
        const float low = direct * subSecond;
        // Attenuate transients before diffusion. Suppress the return as
        // well so stored reflections give way to incoming discrete sound.
        const float side = .5f * (in[0] - in[1]);
        bass += bassRate * (side - bass);
        air += airRate * (side - bass - air);
        diffuse[cursor] = third.run(second.run(first.run(air * send, .68f), -.64f), .61f);
        for (int i = 0; i < 8; ++i) {
            float x = in[i];
            if (i < 2) x = front * x - .5f * low;
            else if (i == 2) x += center;
            else if (i == 3) x += low / .35f;
            else if (room > 0) {
                const int tap = (cursor + delay + offsets[i - 4]) & 4095;
                // Each surround receives a different delayed mixture of
                // side and independently scattered mid, before its HRTF.
                const float reflection = i & 1 ? -diffuse[tap] : diffuse[tap];
                const float wall = full * ambience.stereo * ambience.width * walls[i & 1][tap];
                x += room * (1 - ambience.native) * (reflection + wall);
            }
            history[i][cursor] = history[i][cursor + 4096] = x;
            tail[i] = std::abs(x) > 1e-16f ? length : std::max(0, tail[i] - 1);
        }
        float mid = middle + .7f * in[2] + .28f * (in[4] + in[5] + in[6] + in[7]);
        midBass += midBassRate * (mid - midBass);
        midAir += midAirRate * (mid - midBass - midAir);
        float scattered = midSecond.run(midFirst.run(midAir, .59f), -.63f);
        walls[0][cursor] = leftWall.run(scattered, .57f);
        walls[1][cursor] = rightWall.run(scattered, -.53f);
        float *channels[] = {&l, &r};
        float level[8]{};
        for (int ear = 0; ear < 2; ++ear) {
            float from[8]{}, to[8]{};
            float a = render(current, in, ear, peaks ? from : nullptr);
            if (fade)
                a += blend * (render(target, in, ear, peaks ? to : nullptr) - a);
            *channels[ear] = a;
            if (peaks)
                for (int i = 0; i < 8; ++i) {
                    float sample = from[i] + blend * (to[i] - from[i]);
                    level[i] = std::max(level[i], std::abs(sample));
                }
        }
        // Correlated discrete inputs may sum above full scale. Apply one
        // gain to both ears to preserve direction, with a ~60 ms release.
        const float peak = std::max(std::abs(l), std::abs(r));
        headroom += releaseRate * (1 - headroom);
        if (peak * headroom > .99f)
            headroom = .99f / peak;
        const float wet = current.enabled ? (fade && !target.enabled ? 1 - blend : 1) : blend;
        const float gain = 1 + wet * (headroom - 1);
        l *= gain;
        r *= gain;
        if (peaks)
            for (int i = 0; i < 8; ++i)
                peaks[i] = std::max(peaks[i], level[i] * gain);
        if (fade && !--fade) {
            current = target;
            if (!current.enabled) {
                headroom = 1;
                // A subsequent enable must not play back a previous room tail.
                static_cast<DelayLines &>(*this) = {};
                reset();
            }
        }
    }
};
} // namespace spatial
