#pragma once
#include <algorithm>
#include <cmath>
namespace spatial {
constexpr int taps = 192;
struct Kernel {
    bool enabled = false;
    float fir[2][8][taps]{};
    int sideDelay = 0;
    float depth = 0;
    int reserved[6]{};
    int length = taps;
    float room = 0;
};
struct Slot {
    unsigned seq;
    Kernel kernel;
};
// Cascaded all-pass sections diffuse the difference signal without
// repeating the center or adding a pair of full-band slap echoes.
template <int size> struct Diffuser {
    float buffer[size]{};
    int index = 0;
    float run(float x, float g) {
        float y = buffer[index] - g * x;
        buffer[index] = x + g * y;
        index = (index + 1) % size;
        return y;
    }
};
struct Renderer {
    Diffuser<347> first;
    Diffuser<541> second;
    Diffuser<757> third;
    float diffuse[1024]{}, bass = 0, air = 0;

    // Independent reflection patterns keep a centered source anchored while
    // increasing the apparent size of its surroundings.
    Diffuser<263> midFirst;
    Diffuser<409> midSecond;
    Diffuser<643> leftWall;
    Diffuser<823> rightWall;
    float walls[2][1024]{}, midBass = 0, midAir = 0;
    float history[8][2048]{};
    unsigned cursor = 0, version = 0;
    Kernel current{}, target{};
    int fade = 0;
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
        target = next;
        fade = 480;
    }
    float render(const Kernel &k, int ear) {
        if (!k.enabled)
            return history[ear][cursor] + .7071f * history[2][cursor] + .35f * history[3][cursor] +
                   .5f * (history[4 + ear][cursor] + history[6 + ear][cursor]);
        float out = 0;
        for (int input = 0; input < 8; input++) {
            const float *h = history[input] + cursor;
            const float *f = k.fir[ear][input];
            float sum = 0;
            for (int i = 0; i < k.length; i++)
                sum += h[i] * f[i];
            out += sum;
        }
        float ambience = diffuse[(cursor + k.sideDelay) & 1023] * k.room;
        float reflected = walls[ear][(cursor + 480) & 1023] * k.depth;
        return out + reflected + (ear ? -ambience : ambience);
    }
    void process(const float *in, float &l, float &r) {
        cursor = (cursor - 1) & 1023;
        for (int i = 0; i < 8; i++)
            history[i][cursor] = history[i][cursor + 1024] = in[i];
        float side = .5f * (in[0] - in[1]) + .35f * (in[4] - in[5] + in[6] - in[7]);
        bass += .033f * (side - bass);
        air += .5f * (side - bass - air);
        diffuse[cursor] = third.run(second.run(first.run(air, .68f), -.64f), .61f);
        float mid = .5f * (in[0] + in[1]) + .7f * in[2] + .28f * (in[4] + in[5] + in[6] + in[7]);
        midBass += .021f * (mid - midBass);
        midAir += .42f * (mid - midBass - midAir);
        float scattered = midSecond.run(midFirst.run(midAir, .59f), -.63f);
        walls[0][cursor] = leftWall.run(scattered, .57f);
        walls[1][cursor] = rightWall.run(scattered, -.53f);
        float *channels[] = {&l, &r};
        for (int k = 0; k < 2; k++) {
            float a = render(current, k);
            *channels[k] = fade ? a + (render(target, k) - a) * (1 - fade / 480.f) : a;
        }
        if (fade && !--fade) {
            current = target;
        }
    }
};
} // namespace spatial
