// Run only inside meter_integration.sh's private PipeWire graph.
#include "audio_session.h"

#include <QCoreApplication>
#include <QProcess>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
template<class Check> bool waitFor(Check ready, int timeout = 2500) {
    QElapsedTimer clock;
    clock.start();
    do {
        QCoreApplication::processEvents();
        if (ready()) return true;
        QThread::msleep(10);
    } while (clock.elapsed() < timeout);
    return false;
}

void play(QProcess &tone, const QString &id, const QString &sink, int channel) {
    tone.start("pacat", {"--playback", "--raw", "--format=float32le", "--channels=2", "--rate=48000",
                          "--latency-msec=30", "--device=" + sink, "--property=node.name=fluxer-user-" + id,
                          "--property=fluxer.user.id=" + id, "--property=fluxer.managed=true"});
    std::vector<float> samples(48000 * 2 * 20);
    for (size_t i = channel; i < samples.size(); i += 2)
        samples[i] = .2f * std::sin(2 * M_PI * (i / 2) / 48.);
    if (!tone.waitForStarted() || tone.write(reinterpret_cast<char *>(samples.data()),
                                            samples.size() * sizeof(float)) < 0)
        qFatal("Cannot play test voice");
}

void stop(QProcess &tone) {
    tone.terminate();
    if (!tone.waitForFinished(1000))
        qFatal("Cannot stop test voice");
}

void expectCaptures(int count) {
    // Pulse disconnects are asynchronous, even after the local meter has reset.
    const auto settled = [&] {
        QProcess list;
        list.start("pactl", {"list", "short", "source-outputs"});
        return list.waitForFinished(1000) && !list.exitCode() &&
               list.readAllStandardOutput().count('\n') == count;
    };
    if (!waitFor(settled, 1000))
        qFatal("Expected %d private monitor streams", count);
}
} // namespace

int main(int argc, char **argv) {
    const auto path = qgetenv("MATRIX_METER_TEST_DIR");
    if (path.isEmpty() || qgetenv("PIPEWIRE_RUNTIME_DIR") != path ||
        qgetenv("PULSE_SERVER") != "unix:" + path + "/pulse/native")
        return 77;
    qputenv("QT_FORCE_STDERR_LOGGING", "1");
    QCoreApplication app(argc, argv);
    const QString first = "matrix_participant_" + QString(32, 'a');
    const QString second = "matrix_participant_" + QString(32, 'b');
    for (auto sink : {first, second})
        if (QProcess::execute("pactl", {"load-module", "module-null-sink", "sink_name=" + sink}) != 0)
            qFatal("Cannot create test participant sink");

    QProcess alice, bob, shared;
    play(alice, "123", first, 0);
    play(bob, "456", second, 1);
    // Even a managed identity is insufficient to tap a shared destination.
    play(shared, "789", "meter_before", 0);
    AudioSession audio;
    audio.setMeterView(AudioSession::MeterView::Hidden);
    audio.start();
    QString wanted;
    bool found = false;
    QObject::connect(&audio, &AudioSession::participantSamples, &audio,
                     [&](const QString &id, const float *stereo, int frames) {
                         if (id != wanted || (id != "123" && id != "456"))
                             qFatal("Unexpected participant signal");
                         const int channel = id == "123" ? 0 : 1;
                         for (int i = 0; i < frames; ++i) {
                             if (std::abs(stereo[2 * i + 1 - channel]) > .001f)
                                 qFatal("Wrong participant in EQ monitor");
                             if (std::abs(stereo[2 * i + channel]) > .1f)
                                 found = true;
                         }
                     }, Qt::DirectConnection);

    auto check = [&](QString id, bool expectTone) {
        wanted = id;
        found = false;
        audio.setParticipantMonitor(wanted);
        if (waitFor([&] { return found; }, expectTone ? 2500 : 750) != expectTone)
            qFatal("Unexpected monitor state for %s", qPrintable(id));
        if (!expectTone)
            expectCaptures(0);
    };
    const auto linked = [&](QString id, QString sink) {
        const auto &apps = audio.applications();
        return std::any_of(apps.cbegin(), apps.cend(), [&](const auto &item) {
            return item.node == "fluxer-user-" + id && audio.sinkName(item.sink) == sink;
        });
    };
    check("123", true);
    check("456", true);
    stop(bob);
    // Buffered audio may still arrive until the device list is refreshed.
    if (!waitFor([&] { return !linked("456", second); }))
        qFatal("Disconnected participant still present");
    check("456", false);
    play(bob, "456", second, 1);
    check("456", true);
    check("789", false);
    stop(shared);
    play(shared, "789", first, 1);
    if (!waitFor([&] { return linked("789", first); }))
        qFatal("Missing second input on participant sink");
    check("123", false);
    stop(shared);
    check("123", true);
    check({}, false);

    // Nodes subscribes to both callers, while the EQ follows only its selection.
    auto active = [&](QString id, int channel) {
        const auto meter = audio.participantMeter(id);
        return !meter.offline && std::abs(meter.peaks.level[channel] + 14.f) < 1.f &&
               meter.peaks.hold[1 - channel] < -70.f;
    };
    bool stereo = false;
    QObject::connect(&audio, &AudioSession::metersUpdated, &audio, [&](bool) {
        stereo = active("123", 0) && active("456", 1);
    });
    play(shared, "789", "meter_before", 0);
    if (!waitFor([&] { return linked("789", "meter_before"); }))
        qFatal("Missing shared destination");
    audio.setParticipantMeters({"123", "456", "789", "invalid"});
    audio.setMeterView(AudioSession::MeterView::Nodes);
    if (!waitFor([&] { return stereo; }) || !audio.participantMeter("789").offline)
        qFatal("Independent participant levels missing");
    check("123", true);
    check("456", true);
    expectCaptures(2);

    stop(alice);
    if (!waitFor([&] { return audio.participantMeter("123").offline && active("456", 1); }))
        qFatal("Leaving must clear just one meter");
    play(alice, "123", first, 0);
    if (!waitFor([&] { return stereo; }))
        qFatal("Meter did not resume after rejoining");

    audio.setParticipantMeters({"123"});
    check("456", true);
    if (!audio.participantMeter("456").offline || !active("123", 0))
        qFatal("EQ and meter requests are independent");
    expectCaptures(2);
    audio.setMeterView(AudioSession::MeterView::Hidden);
    check("456", true);
    if (!audio.participantMeter("123").offline)
        qFatal("Hidden meter still active");
    expectCaptures(1);
    check({}, false);
    audio.setMeterView(AudioSession::MeterView::Nodes);
    if (!waitFor([&] { return active("123", 0); }))
        qFatal("Meter did not resume when shown");
    audio.setParticipantMeters({});
    check({}, false);
    stop(alice);
    stop(bob);
    stop(shared);
}
