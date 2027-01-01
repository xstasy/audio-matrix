// Run by meter_integration.sh on an isolated PipeWire server. The test signal
// is a 1 kHz tone on one surround channel of each of two multichannel sinks.
#include "audio_session.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstdio>

int main(int argc, char **argv) {
    const auto path = qgetenv("MATRIX_METER_TEST_DIR");
    if (path.isEmpty() || qgetenv("PIPEWIRE_RUNTIME_DIR") != path ||
        qgetenv("PULSE_SERVER") != "unix:" + path + "/pulse/native")
        return 77;
    QCoreApplication app(argc, argv);
    AudioSession session;
    std::array<SpectrumFrame, 3> frames{};
    QObject::connect(&session, &AudioSession::spectrumUpdated,
                     [&](int index, const SpectrumFrame &frame) { frames.at(index) = frame; });
    QObject::connect(&session, &AudioSession::meterReset, [&](int index) {
        if (index < int(frames.size())) frames[index] = {};
    });
    session.bindEndpoint(1, "meter_before");
    session.bindEndpoint(2, "meter_after");
    session.setSpectrumEnabled(1, true);
    session.start();
    auto fail = [&](const char *message) {
        std::fprintf(stderr, "%s\n", message);
        for (int i : {1, 2}) {
            const auto &side = frames[i][1];
            const auto it = std::max_element(side.begin(), side.end());
            const auto &e = session.endpoint(i);
            std::fprintf(stderr, "Sink %d, muted %d, peaks %.2f/%.2f, spectrum %.2f dB at row %td\n",
                         i, e.muted, e.peaks.level[0], e.peaks.level[1], (*it - 1.) * 80., it - side.begin());
        }
        return 1;
    };
    auto waitFor = [&](auto condition) {
        QElapsedTimer timer;
        timer.start();
        while (!condition() && timer.elapsed() < 4000) {
            app.processEvents();
            QThread::msleep(5);
        }
        return condition();
    };
    auto settle = [&] {
        // Let the server apply changes and the 171 ms window fill.
        QElapsedTimer elapsed;
        elapsed.start();
        waitFor([&] { return elapsed.elapsed() >= 300; });
    };
    auto peak = [&](int index) {
        const auto &side = frames[index][1];
        const auto it = std::max_element(side.begin(), side.end());
        const double hz = 20 * std::pow(1000., double(it - side.begin()) / (side.size() - 1));
        return std::abs(hz - 1000.) < 20. ? (*it - 1.) * 80. : -80.;
    };
    if (!waitFor([&] { return peak(1) > -50 && session.endpoint(2).peaks.level[1] > -50; }) ||
        frames[2] != SpectrumFrame{})
        return fail("Expected one visible spectrum and two active peak meters");
    // Native window occlusion can leave the Mixer tab selected. A detached
    // picture keeps this monitor open, but only its own analyzer should run.
    session.setVisualInputs({{1}}, Viz::LevelMode::Follow);
    session.setMeterView(AudioSession::MeterView::Hidden);
    if (frames[1] != SpectrumFrame{}) return fail("Hiding the Mixer kept a stale spectrum");
    settle();
    if (frames[1] != SpectrumFrame{} || session.visualFrame().level <= 0.f)
        return fail("Hiding the Mixer did not isolate the detached analyzer");
    session.setMeterView(AudioSession::MeterView::Nodes);
    session.setVisualInputs({}, Viz::LevelMode::Follow);
    if (!waitFor([&] { return peak(1) > -50; })) return fail("Mixer spectrum did not resume");
    // Changing detail at the same refresh rate must discard the previous
    // window, while a rate-only change must keep the current spectrum.
    for (auto level : {MeterPerformance::Medium, MeterPerformance::High}) {
        session.setMeterPerformance({level});
        if (session.meterTargetHz() != 60 || frames[1] != SpectrumFrame{} ||
            !waitFor([&] { return peak(1) > -50; }))
            return fail("The analyzer did not restart with the selected detail");
    }
    session.setDisplayRefreshRate(144);
    if (session.meterTargetHz() != 144 || peak(1) <= -50)
        return fail("A display change interrupted analysis");
    session.setMeterPerformance({MeterPerformance::High, 0, 137});
    if (session.meterTargetHz() != 137 || peak(1) <= -50)
        return fail("Overriding the rate interrupted analysis");
    for (auto level : {MeterPerformance::Medium, MeterPerformance::High}) {
        session.setMeterPerformance({level, 0, 137});
        if (session.meterTargetHz() != 137 || frames[1] != SpectrumFrame{} ||
            !waitFor([&] { return peak(1) > -50; }))
            return fail("Changing detail under an override lost the target or failed to restart analysis");
    }
    session.setSpectrumEnabled(2, true);
    for (int index : {1, 2}) {
        if (!waitFor([&] { return peak(index) > -50; })) return fail("No surround downmix");
        settle();
        const auto reference = peak(index);
        if (!session.setVolume(index, -60)) return fail("Could not change sink volume");
        settle();
        if (std::abs(peak(index) - reference + 6) >= .5)
            return fail("Fader gain was not applied exactly once");
        if (!session.setMuted(index, true) || frames[index] != SpectrumFrame{})
            return fail("Mute did not immediately clear the spectrum");
        settle();
        if (frames[index] != SpectrumFrame{} || !session.setMuted(index, false) ||
            !waitFor([&] { return peak(index) > -60; }))
            return fail("Muted signal reappeared or unmute did not recover");
    }
    session.reserveOutput(1, true);
    session.bindEndpoint(2, "missing_sink");
    if (frames[1] != SpectrumFrame{} || frames[2] != SpectrumFrame{})
        return fail("Reserved and rebound outputs kept stale spectra");
    session.reserveOutput(1, false);
    if (!waitFor([&] { return peak(1) > -60; })) return fail("Released output did not recover");
    session.setSpectrumEnabled(1, false);
    if (frames[1] != SpectrumFrame{}) return fail("Disabling the analyzer kept a stale spectrum");
}
