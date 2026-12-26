#pragma once
#include "spatial.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
namespace eq {
constexpr int N = 16, Size = 8192;
constexpr int BusSlots = 32, Outputs = 3, PlaybackRoutes = BusSlots * Outputs;
constexpr int VoiceMic = PlaybackRoutes, RouteCount = VoiceMic + 1;
constexpr unsigned MaxDelayUs = 1000000;
constexpr int Peak = 0, LowShelf = 1, HighShelf = 2, LowCut = 3;
struct Band {
    float hz = 1000, gain = 0, q = 1, type = 0;
    bool active() const { return type == LowCut || gain != 0; }
    bool operator==(const Band &b) const {
        return hz == b.hz && gain == b.gain && q == b.q && type == b.type;
    }
};
struct Curve {
    Band b[N];
    int count = 10, bypass = 0;
    float db = 0;
};
struct Filter {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double rate = 48000;
    Filter(Band b = {}, double sampleRate = 48000) : rate(sampleRate) {
        if (!b.active())
            return;
        double w = 2 * M_PI * std::min<double>(b.hz, rate * .499) / rate, c = cos(w), a = sin(w) / (2 * b.q), A = pow(10., b.gain / 40),
               d = 1 + a / A;
        b0 = 1 + a * A;
        b1 = a1 = -2 * c;
        b2 = 1 - a * A;
        a2 = 1 - a / A;
        if (b.type == LowCut) {
            // Second-order high-pass. The handle marks the cutoff at 0 dB.
            b0 = b2 = (1 + c) / 2;
            b1 = -2 * b0;
            a2 = 1 - a;
            d = 1 + a;
        } else if (b.type) {
            double s = b.type == 1 ? 1 : -1, p = A + 1, m = A - 1, h = 2 * sqrt(A) * a;
            b0 = A * (p - s * m * c + h);
            b1 = 2 * A * (s * m - p * c);
            b2 = A * (p - s * m * c - h);
            d = p + s * m * c + h;
            a1 = -2 * (s * m + p * c);
            a2 = p + s * m * c - h;
        }
        b0 /= d;
        b1 /= d;
        b2 /= d;
        a1 /= d;
        a2 /= d;
    }
    double response(double hz) const {
        auto z = std::polar(1., -2 * M_PI * hz / rate);
        return 20 * log10(abs((b0 + b1 * z + b2 * z * z) / (1. + a1 * z + a2 * z * z)));
    }
};
// Private session transport. One writer per route, no allocation or locks in run().
struct Route {
    unsigned seq;
    Curve curve;
    unsigned head, lease;
    float audio[2][Size];
};
struct Bank {
    Route route[RouteCount];
    int deep, ready;
    spatial::Slot spatialSlots[PlaybackRoutes];
    spatial::Meter spatialMeters[PlaybackRoutes];
    unsigned sampleRates[RouteCount];
    unsigned delayUs[Outputs], outputReset[Outputs], busReset[BusSlots];
};
inline Bank *shared() {
    static Bank *bank = []() -> Bank * {
        auto dir = getenv("XDG_RUNTIME_DIR");
        if (!dir)
            return nullptr;
        int fd = open((std::string(dir) + "/matrix-eq-v7").c_str(),
                      O_CREAT | O_NOFOLLOW | O_RDWR | O_CLOEXEC, 0600);
        if (fd < 0)
            return nullptr;
        void *p = ftruncate(fd, sizeof(Bank))
                      ? MAP_FAILED
                      : mmap(nullptr, sizeof(Bank), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        return p == MAP_FAILED ? nullptr : (Bank *)p;
    }();
    return bank;
}
inline unsigned read(const unsigned &n) { return __atomic_load_n(&n, __ATOMIC_ACQUIRE); }
// Flush by generation. A suspended filter also notices a mute followed by
// unmute, even if neither event happened during an audio callback.
inline void flushOutput(int output) {
    if (auto b = shared(); b && output >= 0 && output < Outputs)
        __atomic_add_fetch(&b->outputReset[output], 1, __ATOMIC_RELEASE);
}
inline void flushBus(int slot) {
    if (auto b = shared(); b && slot >= 0 && slot < BusSlots)
        __atomic_add_fetch(&b->busReset[slot], 1, __ATOMIC_RELEASE);
}
inline void setDelayUs(int output, unsigned us) {
    if (auto b = shared(); b && output >= 0 && output < Outputs) {
        us = std::min(us, MaxDelayUs);
        if (__atomic_exchange_n(&b->delayUs[output], us, __ATOMIC_ACQ_REL) != us)
            flushOutput(output);
    }
}
inline void publish(int id, const Curve &c) {
    if (auto bank = shared(); bank && id >= 0 && id < RouteCount) {
        auto &r = bank->route[id];
        unsigned v = read(r.seq);
        __atomic_store_n(&r.seq, v | 1u, __ATOMIC_SEQ_CST);
        r.curve = c;
        __atomic_add_fetch(&r.seq, 1, __ATOMIC_RELEASE);
    }
}
struct Cascade {
    struct Section {
        Band band;
        Filter filter;
        double x[2]{}, y[2]{};
    } sections[N];
    int n = 0;
    double gain = 1;
    void configure(const Curve &c, unsigned rate = 48000) {
        const int oldCount = n;
        n = 0;
        gain = c.bypass ? 1 : pow(10., c.db / 20);
        if (c.bypass)
            return;
        for (int i = 0; i < std::clamp(c.count, 0, N); ++i) {
            const auto &b = c.b[i];
            if (!b.active())
                continue;
            // The delay state is only valid for its original coefficients.
            if (n >= oldCount || !(sections[n].band == b) || sections[n].filter.rate != rate)
                sections[n] = {b, Filter(b, rate)};
            ++n;
        }
    }
    double process(double a, int k) {
        for (int i = 0; i < n; i++) {
            auto &s = sections[i];
            const auto &f = s.filter;
            const double out = f.b0 * a + s.x[k];
            s.x[k] = f.b1 * a - f.a1 * out + s.y[k];
            s.y[k] = f.b2 * a - f.a2 * out;
            a = out;
        }
        return a * gain;
    }
};
struct Processor {
    Bank *bank = shared();
    Route *r = nullptr;
    unsigned seq = 0, pos = 0, lease = 0, start = 0;
    Cascade current, previous;
    static constexpr int fadeSamples = 480; // 10 ms at 48 kHz
    unsigned sampleRate = 48000;
    int fadeLength = fadeSamples;
    explicit Processor(unsigned rate = 48000) : sampleRate(rate), fadeLength(rate / 100) {}
    int remaining[2]{};
    void begin(int id) {
        if (!bank || id < 0 || id >= RouteCount)
            return;
        auto next = &bank->route[id];
        if (next != r) {
            r = next;
            __atomic_store_n(&bank->sampleRates[id], sampleRate, __ATOMIC_RELEASE);
            seq = 0;
            current = {};
            remaining[0] = remaining[1] = 0;
        }
        start = pos = read(r->head);
        lease = read(r->lease);
        auto v = read(r->seq);
        if (v == seq || v % 2)
            return;
        Curve c = r->curve;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (read(r->seq) != v)
            return;
        // Finish the current fade before accepting another drag update.
        // First use and explicit bypass take effect immediately.
        if (seq && !c.bypass) {
            if (remaining[0])
                return;
            previous = current;
            remaining[0] = remaining[1] = fadeLength;
        } else {
            remaining[0] = remaining[1] = 0;
        }
        current.configure(c, sampleRate);
        seq = v;
    }
    float process(double input, int k = 0) {
        double a = current.process(input, k);
        if (remaining[k]) {
            const double weight = double(remaining[k]--) / fadeLength;
            a += (previous.process(input, k) - a) * weight;
        }
        if (lease)
            r->audio[k][pos % Size] = a;
        return a;
    }
    void end() {
        if (r && lease) {
            __atomic_store_n(&r->head, pos, __ATOMIC_RELEASE);
            unsigned remaining = lease - std::min(lease, pos - start);
            __atomic_compare_exchange_n(&r->lease, &lease, remaining, false, __ATOMIC_RELEASE,
                                        __ATOMIC_RELAXED);
            if (!remaining)
                for (auto &channel : r->audio)
                    std::fill_n(channel, Size, 0.f);
        }
    }
};
} // namespace eq
