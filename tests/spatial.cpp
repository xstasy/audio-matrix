#ifdef NDEBUG
#undef NDEBUG
#endif
#include "spatial_settings.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cassert>
#include <cstdio>
#include <random>

namespace {
using namespace spatial;
using Frame = std::array<float, 8>;

void migration() {
    FilterSettings s;
    const QString key = "bus_game_maxwell_in";
    s.setValue(key, "spatial/enabled", 1);
    s.setValue(key, "spatial/distance", 42);
    s.setValue(key, "spatial/FL/distance", 10);
    s.setValue(key, "spatial/FL/angle", -49);
    s.setValue(key, "spatial/RR/offset", -36);
    auto v = readSettings(s, key, 0);
    assert(v.enabled && v.layout[0].angle == -35);
    for (auto point : v.layout)
        assert(point.distance == 42);
    v.setLinked(5, false);
    v.setPosition(5, 150, 11);
    v.setDistance(1);
    writeSettings(s, key, v);
    assert(s.sync());
    FilterSettings reloaded;
    v = readSettings(reloaded, key, 0);
    assert(!v.isLinked(5) && v.layout[5].distance == 0 && v.layout[5].angle == 150);
    v.setDistance(42);
    assert(v.layout[5].distance == 11 && v.layout[4].distance == 42);
    v.speaker = true;
    send(0, v);
    auto bank = eq::shared();
    assert(bank && bank->spatialSlots[0].kernel.enabled);
    for (int i = 1; i < 12; ++i)
        assert(bank->spatialSlots[i].seq == 0);
}

double power(const float *ir, double hz) {
    std::complex<double> sum = 0;
    for (int i = 0; i < taps; ++i)
        sum += double(ir[i]) * std::polar(1., -2 * M_PI * i * hz / 48000);
    return std::norm(sum);
}

void directions(bool speakers) {
    Settings v{true, speakers};
    auto k = makeKernel(v);
    assert(k.enabled);
    for (int src = 0; src < 8; ++src) {
        Renderer probe;
        probe.prepare(probe.current, k);
        double early[2]{}, late = 0;
        Frame peaks{};
        for (int n = 0; n < 10000; ++n) {
            Frame in{};
            in[src] = n == 0 ? .5f : 0;
            float l, r;
            probe.process(in.data(), l, r, peaks.data());
            if (n < taps) {
                assert(l == .5f * k.fir[0][src][n] && r == .5f * k.fir[1][src][n]);
                early[0] += l * l;
                early[1] += r * r;
            } else {
                late += l * l + r * r;
            }
        }
        for (int i = 0; i < 8; ++i)
            assert((peaks[i] > 0) == (src == i));
        assert(early[0] + early[1] > .01 && std::isfinite(late));
        if (src == 2 || src == 3)
            assert(std::abs(early[0] - early[1]) < 1e-5);
        else
            assert(early[src % 2] > early[1 - src % 2]);
        assert((late > 0) == (src != 3));
    }
    // The mirrored front pair must preserve a centered signal. Check both
    // endpoints of the tuning control across bass, speech and treble.
    v.tuning = 0;
    auto focused = makeKernel(v);
    v.tuning = 100;
    auto wide = makeKernel(v);
    auto pair = [](const Kernel &k, int sign, double hz) {
        float ir[taps]{};
        for (int i = 0; i < taps; ++i)
            ir[i] = k.fir[0][0][i] + sign * k.fir[0][1][i];
        return power(ir, hz);
    };
    for (double hz : {60., 250., 1000., 4000., 8000.})
        assert(std::abs(pair(wide, 1, hz) / pair(focused, 1, hz) - 1.) < .001);
    assert(pair(wide, -1, 1000) / pair(focused, -1, 1000) > 1.5);
    assert(pair(wide, -1, 45) / pair(focused, -1, 45) < 1.15);
    assert(wide.depth > focused.depth && focused.room == 0);
    // Equal sine pan positions still need different responses.
    assert(std::abs(power(k.fir[0][0], 8000) - power(k.fir[0][4], 8000)) > .02);
    v.setLinked(6, false);
    v.setPosition(6, -98, 100);
    auto moved = makeKernel(v);
    assert(power(moved.fir[0][6], 1000) < power(wide.fir[0][6], 1000));
    for (int i = 0; i < 8; ++i)
        for (int ear = 0; ear < 2; ++ear)
            assert(bool(std::memcmp(wide.fir[ear][i], moved.fir[ear][i], sizeof(float) * taps)) == (i == 6));
}

void proximity(bool speakers) {
    Settings setup{true, speakers, 100};
    setup.setDistance(45);
    const auto middle = makeKernel(setup);
    setup.setDistance(0);
    const auto near = makeKernel(setup);
    assert(near.depth == 0 && near.room < .1f * middle.room);
    // Ratios remove any difference in overall loudness. At Near a left
    // source should reach the left ear more strongly even in the low mids.
    auto separation = [](const Kernel &k, int input) {
        return power(k.fir[0][input], 200) / power(k.fir[1][input], 200);
    };
    assert(separation(near, 0) > 500);
    for (int input : {4, 6})
        assert(separation(near, input) > 1.5 * separation(middle, input));
    for (int input : {2, 3})
        assert(!std::memcmp(near.fir[0][input], near.fir[1][input], taps * sizeof(float)));
    assert(design::proximity(.45f) == 0 && design::proximity(1.f) == 0);
    // A single close speaker changes neither the room nor the other side.
    setup.setDistance(65);
    const auto base = makeKernel(setup);
    setup.setLinked(0, false);
    setup.setPosition(0, -35, 0);
    const auto one = makeKernel(setup);
    assert(one.room == base.room && one.depth == base.depth);
    for (int ear = 0; ear < 2; ++ear) {
        assert(!std::memcmp(one.fir[ear][0], near.fir[ear][0], taps * sizeof(float)));
        assert(!std::memcmp(one.fir[ear][1], base.fir[ear][1], taps * sizeof(float)));
    }
}

void adaptive(bool speakers) {
    Renderer r;
    r.prepare(r.current, makeKernel({true, speakers, 100}));
    std::mt19937 rng(41);
    std::uniform_real_distribution<float> noise(-.2f, .2f);
    auto render = [&](int samples, int mode, int native = -1) {
        Frame peaks{};
        for (int i = 0; i < samples; ++i) {
            Frame x{noise(rng), noise(rng)};
            if (mode == 0)
                x[1] = x[0];
            if (mode == 1)
                x[1] = 0;
            if (native >= 0)
                x[native] = .025f;
            float l, rgt;
            r.process(x.data(), l, rgt, peaks.data());
            assert(std::isfinite(l) && std::isfinite(rgt));
        }
        return peaks;
    };
    for (int mode : {0, 1}) {
        r = {};
        r.prepare(r.current, makeKernel({true, speakers, 100}));
        auto centeredOrPanned = render(16000, mode);
        for (int i = 2; i < 8; ++i)
            assert(centeredOrPanned[i] == 0);
    }
    auto stereo = render(30000, 2);
    assert(stereo[2] == 0 && stereo[3] == 0);
    for (int i = 4; i < 8; ++i)
        assert(stereo[i] > .001);
    // A 5.1 track with either layout takes priority. The absent pair
    // stays silent, even through a brief pause, then recovers smoothly.
    for (int src : {4, 6, 2, 3}) {
        render(3000, 2, src);
        auto native = render(3000, 2, src);
        auto gap = render(6000, 2);
        auto recovered = render(40000, 2);
        for (int i = 4; i < 8; ++i) {
            assert((native[i] > 0) == (i == src));
            if (i != src)
                assert(gap[i] == 0);
            assert(recovered[i] > .001);
        }
    }
}

void fullStereo(bool speakers) {
    Settings s{true, speakers, 100};
    s.fullUpmix = true;
    s.setDistance(0); // Even at Near there should be a clear side and rear contribution.
    const auto kernel = makeKernel(s);
    assert(kernel.upmix == Upmix::Full);
    for (int rate : {44100, 48000, 192000}) {
        Renderer r(rate);
        auto play = [&](float hz, float right, bool difference, bool discrete = false) {
            Frame peaks{};
            for (int n = 0; n < rate / 4; ++n) {
                const double t = 2 * M_PI * n / rate;
                const float common = .1f * std::sin(hz * t);
                const float side = difference ? .05f * std::sin(733 * t) : 0.f;
                Frame input{common + side, right * common - side};
                if (discrete) input[6] = .04f;
                float l, rr;
                r.process(input.data(), l, rr, n >= rate / 6 ? peaks.data() : nullptr);
                assert(std::isfinite(l) && std::isfinite(rr));
            }
            return peaks;
        };
        r.prepare(r.current, kernel);
        const auto pan = play(600, 0, false);
        assert(pan[0] > .01f);
        for (int i = 1; i < 8; ++i) assert(pan[i] == 0);
        const auto voice = play(1200, 1, false);
        assert(voice[2] > .005f);
        // A preceding pan can leave a short tail in the diffusers.
        for (int i = 4; i < 8; ++i) assert(voice[i] < 1.e-6f);
        const auto bass = play(50, 1, true);
        for (float peak : bass) assert(peak > .001f);
        assert(bass[3] > voice[3] * 50);

        const auto native = play(50, 1, true, true);
        assert(native[6] > .001f);
        for (int i : {2, 3, 4, 5, 7}) assert(native[i] < 1.e-6f);
        play(50, 1, true); // Allow the native channel hold to expire.
        const auto resumed = play(50, 1, true);
        for (float peak : resumed) assert(peak > .001f);
        const auto opposite = play(600, -1, false);
        assert(opposite[2] == 0 && opposite[3] < 1.e-6f && opposite[4] > .001f);
    }
}

void fullBalance(bool speakers) {
    Settings s{true, speakers, 100};
    s.fullUpmix = true;
    for (int distance : {0, 65}) {
        s.setDistance(distance);
        Renderer r;
        r.prepare(r.current, makeKernel(s));
        Frame peaks{}, energy{};
        float separation = 0;
        // Correlated music with a shared bass line and a quieter stereo
        // component. Measure each contribution after the directional FIR.
        for (int n = 0; n < 24000; ++n) {
            const double t = 2 * M_PI * n / 48000;
            const float mid = .045f * std::sin(58 * t) + .038f * std::sin(421 * t);
            const float side = .02f * std::sin(733 * t);
            Frame input{mid + side, mid - side}, sample{};
            float l, rr;
            r.process(input.data(), l, rr, sample.data());
            if (n < 12000) continue;
            for (int i = 0; i < 8; ++i) {
                peaks[i] = std::max(peaks[i], sample[i]);
                energy[i] += sample[i] * sample[i];
            }
            for (int i : {4, 6})
                separation += std::abs(sample[i] - sample[i + 1]);
        }
        // Within 3 dB RMS and 5 dB peak of the fronts, with distinct
        // left and right reflections instead of polarity-inverted copies.
        const float front = .5f * (energy[0] + energy[1]);
        for (int i = 2; i < 8; ++i) {
            assert(energy[i] > .5f * front && energy[i] < 2.f * front);
            assert(peaks[i] > .56f * peaks[0] && peaks[i] < 1.78f * peaks[0]);
        }
        assert(separation / 12000 > .001f);
    }
}

void transitions(bool speakers) {
    Renderer r;
    Frame x{};
    float l, rgt;
    x.fill(.8f);
    r.begin(Slot{2, {}});
    r.process(x.data(), l, rgt);
    assert(l == Renderer::fold(x.data(), 0) && rgt == Renderer::fold(x.data(), 1));
    x = {};
    Slot slot{4, makeKernel({true, speakers, 100, defaults(35, 0)})};
    r.begin(slot);
    for (int i = 0; i < 480; ++i)
        r.process(x.data(), l, rgt);
    for (int i = 0; i < 8000; ++i) {
        x.fill(std::sin(i * .04f));
        r.process(x.data(), l, rgt);
        assert(std::abs(l) <= .99001f && std::abs(rgt) <= .99001f);
    }
    slot = {6, {}};
    r.begin(slot);
    x = {.1f, -.05f, .08f, .03f, .03f, .05f, .08f, .02f};
    for (int i = 0; i < 900; ++i) {
        r.process(x.data(), l, rgt);
        if (i >= 480) {
            assert(l == x[0] + .7071f * x[2] + .35f * x[3] + .5f * (x[4] + x[6]));
            assert(rgt == x[1] + .7071f * x[2] + .35f * x[3] + .5f * (x[5] + x[7]));
        }
    }
    slot = {8, makeKernel({true, speakers, 90})};
    r.begin(slot);
    x = {};
    for (int i = 0; i < 2400; ++i) {
        r.process(x.data(), l, rgt);
        assert(l == 0 && rgt == 0);
    }
}
} // namespace

int main(int argc, char **argv) {
    QTemporaryDir dir;
    assert(dir.isValid() && qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8()));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QCoreApplication app(argc, argv);
    migration();
    for (bool speakers : {true, false}) {
        if (!speakers && !head().data) {
            assert(!makeKernel({true, false}).enabled);
            std::puts("KEMAR unavailable, verified bypass");
            continue;
        }
        directions(speakers);
        proximity(speakers);
        adaptive(speakers);
        fullStereo(speakers);
        fullBalance(speakers);
        transitions(speakers);
    }
}
