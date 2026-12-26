#ifdef NDEBUG
#undef NDEBUG
#endif
#include "meter_engine.h"
#include "../src/voice/meter_normalizer.h"
#include "delay_settings.h"
#include "../src/voice/delay.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <cassert>
#include <csignal>
#include <sys/prctl.h>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace MatrixMeters;
namespace {
void measurements() {
    constexpr unsigned rate = 48000;
    History history;
    Analyzer meter(rate, {"FL", "FR"});
    std::vector<float> audio(2 * rate * 4);
    for (size_t i = 0; i < audio.size() / 2; ++i) {
        audio[2 * i] = .1f * std::sin(i * 2 * M_PI * 997 / rate);
        audio[2 * i + 1] = -audio[2 * i];
    }
    meter.feed(audio.data(), audio.size() / 2, 4000, history);
    const auto high = history.current;
    assert(std::abs(high.shortTerm + 20) < .1 && std::abs(high.integrated + 20) < .1);
    assert(std::abs(high.samplePeak + 20) < .01 && high.correlation < -.999);
    for (auto &x : audio)
        x *= std::pow(10.f, -6.f / 20);
    meter.feed(audio.data(), audio.size() / 2, 8000, history);
    assert(std::abs(high.shortTerm - history.current.shortTerm - 6) < .01);
    assert(std::abs(high.truePeak - history.current.truePeak - 6) < .01);
    assert(std::abs(history.current.range - 6) < .2);
    Analyzer mono(rate, {"MONO"});
    for (size_t i = 0; i < audio.size(); ++i)
        audio[i] = (i % 4 < 2 ? .8f : -.8f);
    mono.feed(audio.data(), rate, 9000, history);
    assert(std::isnan(history.current.correlation));
    assert(history.current.truePeak > 0 && history.current.samplePeak < 0);
    assert(!history.events.empty() && history.events.back().kind == EventKind::InterSample);
    std::fill(audio.begin(), audio.end(), 1.f);
    audio[0] = 1.1f;
    mono.feed(audio.data(), rate, 10000, history);
    bool run = false, over = false;
    for (auto &event : history.events) {
        run |= event.kind == EventKind::FullScaleRun;
        over |= event.kind == EventKind::SampleOver;
    }
    assert(run && over);
    history.add({10000 + HourMs - 1});
    assert(history.current.gap && history.events.size() > 0);
    history.expire(10000 + HourMs);
    assert(history.events.empty() && history.readings.size() == 1);
    Analyzer lfe(rate, {"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"});
    History sub;
    for (int i = 0; i < int(rate); ++i)
        for (int c = 0; c < 8; ++c)
            audio[i * 8 + c] = c == 3 ? .8f * std::sin(i * 2 * M_PI * 50 / rate) : 0;
    lfe.feed(audio.data(), rate, 1000, sub);
    assert(sub.current.momentary < -100 && sub.current.truePeak > -2.);

    // Each 5.1 / 7.1 surround at 997 Hz is 1.5 LU louder than the center
    // for the same amplitude. Channel order comes from the monitor ports.
    for (int count : {6, 8}) {
        const auto layout = QStringList{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"}.mid(0, count);
        Analyzer mix(rate, layout);
        History levels;
        for (int channel = 2; channel < count; ++channel) {
            std::fill(audio.begin(), audio.end(), 0.f);
            for (unsigned i = 0; i < rate; ++i)
                audio[count * i + channel] = .1f * std::sin(i * 2 * M_PI * 997 / rate);
            mix.feed(audio.data(), rate, channel * 1000, levels);
            const auto &r = levels.current;
            if (channel == 3)
                assert(r.momentary < -100);
            else
                assert(std::abs(r.momentary + (channel == 2 ? 23. : 21.5)) < .1);
            assert(std::abs(r.truePeak + 20) < .1);
        }
    }
}

void historyWindow() {
    History h;
    const auto end = HourMs + 120000;
    for (qint64 t = 0; t <= end; t += 100) {
        Reading r;
        r.at = t;
        r.gap = false;
        r.truePeak = t % 1000 == 400 ? 3.f : .1f;
        h.add(r, {{t, "FR", r.truePeak, EventKind::InterSample}});
    }
    assert(h.readings.front().at > end - HourMs && h.readings.back().at == end);
    assert(h.readings.size() >= 3600 && h.readings.size() <= 3601);
    assert(h.events.front().at > end - HourMs && h.events.back().at == end);
    assert(h.events.size() == 3600);
    assert(h.events.front().peak == 3.f && h.readings.front().truePeak == 3.f);
    h.expire(end + HourMs);
    assert(h.events.empty() && h.readings.empty());
}

void normalization() {
    for (unsigned count : {2u, 6u, 8u}) {
        constexpr int rate = 48000, chunk = 480;
        Normalizer n(count, count > 2 ? 3 : -1, 0xf0);
        Analyzer check(rate, QStringList{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"}.mid(0, count));
        History h;
        float in[8][chunk]{}, out[8][chunk]{}, *source[8]{}, *dest[8]{};
        float result[8 * chunk];
        for (unsigned c = 0; c < count; ++c) {
            source[c] = in[c];
            dest[c] = out[c];
            for (int i = 0; i < chunk; ++i)
                in[c][i] = (.025f + .005f * c) * std::sin(i * 2 * M_PI * 1000 / rate);
        }
        for (int k = 1; k <= 1200; ++k) {
            n.process(source, dest, chunk, rate, -20, k <= 600 ? 0 : -6);
            for (int i = 0; i < chunk; ++i) {
                for (unsigned c = 0; c < count; ++c) {
                    result[i * count + c] = out[c][i];
                    assert(std::abs(out[c][i] - out[0][i] * (1.f + c * .2f)) < .00001f);
                }
            }
            check.feed(result, chunk, k * 10, h);
            if (k == 600)
                assert(std::abs(h.current.shortTerm + 20) < 1.);
        }
        assert(std::abs(h.current.shortTerm + 26) < 1.);
        for (auto &channel : in)
            std::fill_n(channel, chunk, 0.f);
        for (int i = 0; i < 350; ++i)
            n.process(source, dest, chunk, rate, -20, 0);
        assert(n.gainDB() < .1);
        const auto speaker = count > 2 ? 3u : 0u;
        in[speaker][1] = 1.25f;
        n.process(source, dest, chunk, rate, -20, 0);
        assert(n.limited());
        assert(out[speaker][1 + Normalizer::latency(rate)] > .8f);
        assert(out[speaker][1 + Normalizer::latency(rate)] < .892f);
        n.process(source, dest, chunk, rate, -20, 0, true);
        for (float x : out[speaker])
            assert(x == 0);
        // An on-target signal after a long pause must not be boosted to
        // compensate for silence. User trim applies from the first frame.
        in[speaker][1] = 0;
        for (int k = 0; k < 400; ++k)
            n.process(source, dest, chunk, rate, -20, -6);
        for (int i = 0; i < chunk; ++i)
            in[0][i] = in[1][i] = .1f * std::sin(i * 2 * M_PI * 1000 / rate);
        for (int k = 0; k < 150; ++k) {
            n.process(source, dest, chunk, rate, -20, -6);
            assert(std::abs(n.gainDB() + 6) < .1);
        }
    }
}

void delayTest() {
    assert(suggestedDelay(90, 10) == 0 && suggestedDelay(10, 90) == 80);
    assert(suggestedDelay(-1, 90) < 0);
    assert(saveDelay(1, "device.hifi", 80000));
    assert(savedDelay(0, "device.hifi") == 80000 && !savedDelay(1, "device.spdif"));
    assert(savedDelay(2, "bus_stream") == 0);
    auto *bank = eq::shared();
    assert(bank && eq::VoiceMic == 96);
    for (unsigned rate : {44100, 48000, 96000, 192000}) {
        for (int route : {0, 1, 4, 13, 94, 95}) {
            eq::StereoDelay d(rate);
            const int frames = std::lround(.08 * rate);
            d.begin(bank, route, rate, frames + 2, false);
            for (int i = 0; i < frames + 2; ++i) {
                float x = i == 0 ? 1.f : 0, y = -x;
                d.process(x, y);
                assert(x == (i == (route % 3 == 1 ? frames : 0) ? 1.f : 0.f) && y == -x);
            }
        }
        eq::StereoDelay d(rate);
        d.begin(bank, 94, rate, 10, false);
        float left = 1, right = -1;
        d.process(left, right);
        eq::flushBus(31);
        d.begin(bank, 94, rate, rate, false);
        for (unsigned i = 0; i < rate; ++i) {
            d.process(left, right);
            assert(left == 0 && right == 0);
        }
    }
}

// Run against a new, private server with no device discovery or session
// manager. A click source and passive monitor share the same simulated sink.
void nativeTest(const QString &path) {
    if (QStandardPaths::findExecutable("pipewire").isEmpty())
        return;
    QFile file(path + "/test.conf");
    assert(file.open(QIODevice::WriteOnly));
    file.write(R"(
context.properties = { core.daemon = true core.name = meters-test support.dbus = false }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert support.* = support/libspa-support }
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-access }
    { name = libpipewire-module-adapter }
    { name = libpipewire-module-link-factory }
]
context.objects = [
    { factory = spa-node-factory args = {
        factory.name = support.node.driver node.name = Dummy-Driver
        node.group = pipewire.dummy priority.driver = 200000
    } }
    { factory = adapter args = {
        factory.name = support.null-audio-sink node.name = virtual_sink media.class = Audio/Sink
        audio.channels = 2 audio.position = [ FL FR ]
        adapter.auto-port-config = { mode = dsp monitor = true position = preserve }
    } }
]
)");
    file.close();
    QProcess server;
    server.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
    server.start("pipewire", {"-c", file.fileName()});
    assert(server.waitForStarted(3000));
    auto until = [](auto success) {
        QElapsedTimer timer;
        timer.start();
        do {
            if (success())
                return true;
            QThread::msleep(20);
        } while (timer.elapsed() < 4000);
        return false;
    };
    assert(until([&] { return server.waitForFinished(0) || QFile::exists(path + "/meters-test"); }));
    if (server.state() == QProcess::NotRunning)
        qFatal("Private PipeWire failed: %s", server.readAllStandardError().constData());
    {
        Engine engine;
        engine.monitor({{"A0", {"virtual_sink", 0}}, {"A1", {"missing", 1}}});
        engine.test({monotonicNs() + 300000000, {"A0"}});
        const bool heard = until([&] {
            auto snapshot = engine.snapshot().value("A0");
            return snapshot.rate && snapshot.channels.size() == 2 && snapshot.reading.truePeak > -30;
        });
        if (!heard) {
            const auto snapshot = engine.snapshot().value("A0");
            qWarning() << snapshot.status << snapshot.channels << snapshot.rate << snapshot.reading.truePeak;
        }
        assert(heard);
        assert(engine.snapshot().value("A1").status == "Offline");
        engine.test({});
        engine.monitor({{"A0", {"virtual_sink", 0, -1, true}}});
        assert(until([&] { return engine.snapshot().value("A0").status == "Bit-perfect"; }));
        engine.reset("A0");
        assert(engine.history("A0").events.empty());
    }
    server.terminate();
    server.waitForFinished(3000);
}
} // namespace

int main(int argc, char **argv) {
    QTemporaryDir dir;
    assert(dir.isValid());
    for (const auto *key : {"HOME", "XDG_RUNTIME_DIR", "PIPEWIRE_RUNTIME_DIR", "XDG_CONFIG_HOME"})
        assert(qputenv(key, dir.path().toUtf8()));
    qputenv("PULSE_SERVER", "unix:/nonexistent/isolated-meters");
    qputenv("PIPEWIRE_REMOTE", "meters-test");
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/isolated-meters");
    QCoreApplication app(argc, argv);
    measurements();
    historyWindow();
    normalization();
    delayTest();
    nativeTest(dir.path());
}
