#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/panel/output_devices.h"
#include "../src/panel/spatial_preview.h"
#include "../src/panel/spatial_settings.h"
#include <QCoreApplication>
#include <cassert>
#include <cstdio>

namespace {
using namespace spatial;
using preview::Example;
using preview::Frame;
constexpr int rate = 48000;

void destinations() {
    OutputDevices devices{
        {"alsa_output.a", "bluez_output.b"},
        {{"alsa_output.a", "Speakers"}, {"bluez_output.b", "Headset"}, {"bus_stream", "Stream"}}};
    for (int route = 0; route < 12; ++route) {
        if (route % 3 == 2)
            assert(preview::target(route, devices).isEmpty());
        else
            assert(preview::target(route, devices) == devices.selected[route % 3].toUtf8());
    }
    devices.selected[0] = "bus_stream";
    devices.selected[1] = "alsa_output.disconnected";
    assert(preview::target(0, devices).isEmpty());
    assert(preview::target(1, devices).isEmpty());
    devices.selected.clear();
    assert(preview::target(0, devices).isEmpty());

    // Only invalid routes enter start() in this offline test. They must be
    // rejected synchronously, before any device or server lookup.
    Preview preview;
    for (int route : {-1, 2, 5, 8, 11, 12, 13}) {
        preview.start(route, TestSound::Surround, 0, {});
        assert(!preview.active() && !preview.error().isEmpty());
        assert(preview.takePeaks() == Frame{});
        preview.stop();
        assert(preview.error().isEmpty());
    }
}

void positions() {
    Example sample;
    for (int i = 0; i < 8; ++i) {
        sample.configure(TestSound::Speaker, i, {});
        float last = 0, peak = 0;
        int cycles = 0;
        for (int n = 0; n < rate; ++n) {
            const auto in = sample.input();
            for (int j = 0; j < 8; ++j)
                if (i != j)
                    assert(in[j] == 0);
            peak = std::max(peak, std::abs(in[i]));
            if (last <= 0 && in[i] > 0)
                ++cycles;
            last = in[i];
        }
        assert(peak > .01f && peak < .1f);
        if (i == 3)
            assert(std::abs(cycles - 72) <= 1);
    }
    sample.configure(TestSound::Rotate, 0, {});
    constexpr int ring[] = {2, 1, 7, 5, 4, 6, 0, 2};
    for (int i = 0; i < 7; ++i) {
        double power[8]{};
        for (int n = 0; n < rate; ++n) {
            const auto in = sample.input();
            for (int j = 0; j < 8; ++j)
                power[j] += in[j] * in[j];
        }
        for (int j = 0; j < 8; ++j)
            assert((power[j] > 0) == (j == ring[i] || j == ring[i + 1]));
    }
}

void sameScene() {
    Example stereo, surround, switching;
    assert(stereo.hasVoice());
    stereo.configure(TestSound::Stereo, 0, {});
    surround.configure(TestSound::Surround, 0, {});
    switching.configure(TestSound::Stereo, 0, {});
    double energy[8]{};
    float stepPeak[6][8]{};
    for (int i = 0; i < 8 * rate; ++i) {
        if (i == rate)
            switching.configure(TestSound::Surround, 0, {});
        if (i == 5 * rate)
            switching.configure(TestSound::Stereo, 0, {});
        const auto a = stereo.input(), b = surround.input(), c = switching.input();
        for (int j = 0; j < 8; ++j) {
            energy[j] += b[j] * b[j];
            if (i >= 2 * rate && j != 2 && j != 3) {
                auto &level = stepPeak[i / rate - 2][j];
                level = std::max(level, std::abs(b[j]));
            }
            if (j >= 2)
                assert(a[j] == 0);
        }
        for (int ear = 0; ear < 2; ++ear) {
            const float folded = b[ear] + .7071f * b[2] + .35f * b[3] + .83f * (b[4 + ear] + b[6 + ear]);
            assert(std::abs(a[ear] - folded) < 1e-6);
        }
        if (i > rate + 1000 && i < 5 * rate)
            assert(c == b);
        if (i > 5 * rate + 1000)
            assert(c == a);
    }
    for (double value : energy)
        assert(value > .01);
    const int path[] = {0, 6, 4, 5, 7, 1};
    for (int i = 0; i < 6; ++i)
        assert(std::max_element(stepPeak[i], stepPeak[i] + 8) == stepPeak[i] + path[i]);
}

double renderScene(const Kernel &kernel, TestSound type) {
    Example sample;
    sample.configure(type, 0, kernel);
    Frame peaks{};
    float out[960];
    double power = 0;
    for (int block = 0; block < 800; ++block) {
        sample.render(out, 480, peaks);
        for (float x : out) {
            assert(std::isfinite(x) && std::abs(x) < .125f);
            power += x * x;
        }
    }
    assert(power > 1);
    if (type == TestSound::Surround)
        for (float value : peaks)
            assert(value > 0 && value < 1);
    return power;
}

void rendered() {
    for (bool speakers : {true, false}) {
        if (!speakers && !head().data)
            continue;
        Settings settings;
        settings.enabled = true;
        settings.speaker = speakers;
        auto kernel = makeKernel(settings);
        assert(kernel.enabled);
        double a = renderScene(kernel, TestSound::Stereo);
        double b = renderScene(kernel, TestSound::Surround);
        double db = 10 * std::log10(b / a);
        std::printf("%s scene 7.1 relative to stereo %.2f dB\n", speakers ? "Speakers" : "Headphones", db);
        assert(std::abs(db) < 1);

        settings.fullUpmix = true;
        kernel = makeKernel(settings);
        Example direct;
        direct.configure(TestSound::Speaker, 0, kernel);
        Frame peaks{};
        float out[960];
        for (int i = 0; i < 50; ++i)
            direct.render(out, 480, peaks);
        assert(peaks[0] > 0);
        for (int i = 1; i < 8; ++i)
            assert(peaks[i] == 0);

        direct.configure(TestSound::Stereo, 0, kernel);
        peaks = {};
        for (int i = 0; i < 400; ++i)
            direct.render(out, 480, peaks);
        for (float value : peaks)
            assert(value > 0);
        direct.configure(TestSound::Rotate, 0, kernel);
        peaks = {};
        for (int i = 0; i < 80; ++i)
            direct.render(out, 480, peaks);
        for (int i = 3; i < 8; ++i)
            assert(peaks[i] == 0);
    }
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    destinations();
    positions();
    sameScene();
    rendered();
}
