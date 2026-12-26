#ifdef NDEBUG
#undef NDEBUG
#endif
#include "spatial_settings.h"
#include "nodes_meter.h"
#include <QLibrary>
#include <QTemporaryDir>
#include <cassert>
#include <lv2/core/lv2.h>

// Run the actual installed-format plugin in a fresh transport. No PipeWire
// server, physical device, or user configuration is accessed.
int main(int argc, char **argv) {
    QTemporaryDir dir;
    assert(argc == 2 && dir.isValid() && qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8()));
    QLibrary library(QString::fromLocal8Bit(argv[1]));
    auto descriptor = reinterpret_cast<LV2_Descriptor_Function>(library.resolve("lv2_descriptor"));
    assert(descriptor);
    auto d = descriptor(1);
    assert(d && !std::strcmp(d->URI, "urn:local:matrixeq"));
    assert(!d->instantiate(d, 0, "", nullptr));
    auto bank = eq::shared();
    assert(bank);
    constexpr int frames = 512;
    constexpr int in[] = {0, 1, 6, 7, 8, 9, 10, 11};
    using Frame = std::array<float, 8>;
    for (int rate : {44100, 88200, 96000, 176400, 192000}) {
        auto instance = d->instantiate(d, rate, "", nullptr);
        assert(instance);
        float ports[12][frames]{};
        for (int i = 0; i < 12; ++i)
            d->connect_port(instance, i, ports[i]);
        ports[4][0] = 1;
        for (int i = 0; i < frames; ++i)
            ports[0][i] = (i % 3 - 1) * (1048577.f / 8388608.f);
        d->run(instance, frames);
        assert(eq::read(bank->sampleRates[0]) == unsigned(rate));
        assert(!std::memcmp(ports[0], ports[2], sizeof(ports[0])));
        d->cleanup(instance);
    }
    // Cover the first custom bus (formerly the Voice Mic slot) and the
    // highest allocated bus through the actual LV2 control port.
    for (int route : {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,93,94,95}) {
        auto instance = d->instantiate(d, 48000, "", nullptr);
        assert(instance);
        float ports[12][frames]{};
        for (int i = 0; i < 12; ++i)
            d->connect_port(instance, i, ports[i]);
        ports[4][0] = .5f;
        ports[5][0] = route;
        // At Performance, transient tests have only the discrete FIR contributions.
        auto kernel = spatial::send(route, {true, true, 0});
        auto &meter = bank->spatialMeters[route];
        auto &eqRoute = bank->route[route];
        eq::Curve curve;
        curve.count = 0;
        curve.db = -6;
        eq::publish(route, curve);
        d->run(instance, frames);
        assert(!meter.requested());
        assert(meter.take() == Frame{});
        for (int i = 0; i < 8; ++i) {
            ports[in[i]][0] = .25f;
            d->run(instance, frames);
            ports[in[i]][0] = 0;
            const auto peaks = meter.take();
            float expected = 0;
            for (int ear = 0; ear < 2; ++ear)
                for (float tap : kernel.fir[ear][i])
                    expected = std::max(expected, std::abs(tap) * .125f);
            assert(expected > 0);
            for (int j = 0; j < 8; ++j)
                assert(peaks[j] == (j == i ? expected : 0.f));
            if (i == 0) {
                const auto post = expected * std::pow(10., -6. / 20.);
                assert(std::abs(ports[2][64] - post) < 1.e-6);
            }
            assert(!eqRoute.lease && !eqRoute.head);
            assert(meter.take() == Frame{});
        }
        ports[0][0] = .5f;
        d->run(instance, frames);
        ports[4][0] = 0;
        d->run(instance, frames);
        assert(meter.take() == Frame{});
        for (float x : ports[2])
            assert(x == 0);
        ports[4][0] = 1;
        for (int i = 0; i < 25; ++i)
            d->run(instance, frames);
        assert(!meter.requested() && meter.take() == Frame{});
        spatial::send(route, {});
        d->run(instance, frames);
        d->run(instance, frames);
        assert(meter.take() == Frame{});
        assert(std::abs(ports[2][0] - .5 * std::pow(10., -6. / 20.)) < 1e-6);
        // Nodes gets the stereo signal after route gain and EQ, even with spatial off.
        Nodes::SendMeter send;
        assert(!send.sample(eqRoute, 0));
        d->run(instance, frames);
        const auto level = send.sample(eqRoute, 12);
        assert(level && std::abs(*level - 20 * std::log10(std::abs(ports[2][0]))) < .01f);
        assert(eqRoute.lease > 0 && eqRoute.head == frames);
        d->cleanup(instance);
    }
    assert(!eq::read(bank->sampleRates[eq::VoiceMic]));
    auto instance = d->instantiate(d, 48000, "", nullptr);
    float p[12][frames]{};
    for (int port = 0; port < 12; ++port)
        d->connect_port(instance, port, p[port]);
    p[5][0] = eq::PlaybackRoutes - 1;
    p[4][0] = 1.f;
    p[0][0] = .75f;
    eq::publish(eq::PlaybackRoutes - 1, {});
    eq::setDelayUs(2, 5000);
    d->run(instance, frames);
    for (int i = 0; i < frames; ++i)
        assert(p[2][i] == (i == 240 ? .75f : 0.f));
    d->cleanup(instance);
}
