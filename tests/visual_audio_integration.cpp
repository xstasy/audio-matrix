// Only run via meter_integration.sh or muted_speech.sh on their private graph.
#include "audio_session.h"
#include <QCoreApplication>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
using namespace Viz;

template<class Check> bool waitFor(Check ready, int timeout = 3500) {
    QElapsedTimer clock;
    clock.start();
    do {
        QCoreApplication::processEvents();
        if (ready()) return true;
        QThread::msleep(10);
    } while (clock.elapsed() < timeout);
    return false;
}

bool play(QProcess &process, QString sink, int hz) {
    // Add a distinct tone on the front pair to each surround sink. The
    // fixture plays a third tone on their rear/side channels throughout.
    process.start("pacat", {"--playback", "--raw", "--device=" + sink, "--rate=48000", "--channels=2",
                            "--format=float32le", "--latency-msec=50"});
    if (!process.waitForStarted()) return false;
    std::vector<float> data(48000 * 2 * 15);
    for (size_t i = 0; i < data.size(); i += 2)
        data[i] = data[i + 1] = .25 * std::sin(M_PI * i * hz / 48000.);
    return process.write(reinterpret_cast<char *>(data.data()), data.size() * sizeof(float)) > 0;
}

float db(const Frame &f, int hz) {
    const int row = std::lround((f.bands - 1) * std::log10(hz / 20.) / 3);
    return 80 * (std::max(f.left[row], f.right[row]) - 1);
}

bool playbacks() {
    AudioSession session;
    session.setMeterView(AudioSession::MeterView::Hidden); // Detached view only
    session.bindEndpoint(1, "meter_before");
    session.bindEndpoint(2, "meter_after");
    session.start();
    QProcess low, high;
    if (!play(low, "meter_before", 375) || !play(high, "meter_after", 3000)) return false;
    const QList<Input> mix{{1}, {2}};
    session.setVisualInputs(mix, LevelMode::Follow);
    auto fail = [&](const char *why) {
        const auto frame = session.visualFrame();
        qWarning() << why << db(frame, 375) << db(frame, 3000)
                   << session.endpoint(1).muted << session.endpoint(1).volume
                   << session.endpoint(1).peaks.level[0] << session.endpoint(2).peaks.level[0]
                   << low.readAllStandardError() << high.readAllStandardError();
        return false;
    };
    auto values = [&](float a, float b) {
        const auto f = session.visualFrame();
        return std::abs(db(f, 375) - a) < 1 && std::abs(db(f, 3000) - b) < 1;
    };
    if (!waitFor([&] {
            auto f = session.visualFrame();
            return db(f, 375) > -35 && db(f, 3000) > -35;
        })) return fail("Missing tones");
    auto settle = [&] { waitFor([&] { session.visualFrame(); return false; }, 600); };
    settle();
    const auto ref = session.visualFrame();
    const float a = db(ref, 375), b = db(ref, 3000);
    for (int count : bandCounts) {
        session.setVisualInputs(mix, LevelMode::Follow, count);
        if (session.visualFrame().bands != count || !values(a, b))
            return fail("Changing fidelity lost the active two-source mix");
    }
    if (!session.setVolume(1, -120) || !session.setVolume(2, -120))
        return fail("Could not set gains");
    settle();
    if (!values(a - 12, b - 12)) return fail("Follow did not apply the fader once");
    session.setVisualInputs(mix, LevelMode::Independent);
    settle();
    if (!values(a, b)) return fail("Independent failed to compensate");
    if (!session.setVolume(1, 0) || !session.setVolume(2, 0)) return fail("Could not restore gains");
    settle();
    if (!values(a, b)) return fail("Independent changed with the faders");
    session.setVisualInputs({{1}, {2, -6}}, LevelMode::Independent);
    settle();
    if (!values(a, b - 6)) return fail("Visual trim did not change one input");
    if (!session.setMuted(1, true) || !values(-80, b - 6)) return fail("Mute left stale samples");
    settle();
    if (!session.setMuted(1, false) || !waitFor([&] { return values(a, b - 6); }) ||
        !session.setVolume(1, -240))
        return fail("Cannot prepare normalization");
    session.setVisualInputs(mix, LevelMode::Normalize);
    if (!waitFor([&] {
            const auto f = session.visualFrame();
            return db(f, 375) > -25 && std::abs(db(f, 375) - db(f, 3000)) < 1;
        }))
        return fail("The quiet source did not catch up");
    if (session.endpoint(1).volume >= session.endpoint(2).volume)
        return fail("Visual levels changed the audio mix");
    session.reserveOutput(1, true);
    if (session.visualAvailable(1) || db(session.visualFrame(), 375) > -79)
        return fail("Reserved device retained samples");
    session.bindEndpoint(2, "not_present");
    if (session.visualAvailable(2) || session.visualFrame().level != 0)
        return fail("Offline source still active");
    session.reserveOutput(1, false);
    if (!waitFor([&] { return session.visualFrame().level > .1; }))
        return fail("Reserved device did not recover");
    session.setVisualInputs({}, LevelMode::Follow);
    low.terminate();
    high.terminate();
    low.waitForFinished(1000);
    high.waitForFinished(1000);
    return session.visualFrame().level == 0;
}

int activeMics() {
    QProcess pactl;
    pactl.start("pactl", {"-f", "json", "list", "source-outputs"});
    if (!pactl.waitForFinished(1000) || pactl.exitCode()) return -1;
    auto outputs = QJsonDocument::fromJson(pactl.readAllStandardOutput());
    if (!outputs.isArray()) return -1;
    int count = 0;
    for (auto output : outputs.array()) {
        const auto props = output.toObject()["properties"].toObject();
        if (props["node.name"] == "matrix_meter_voice_out" && !props["node.passive"].toVariant().toBool())
            ++count;
    }
    return count;
}

bool microphone() {
    AudioSession session;
    session.bindEndpoint(0, "voice_out");
    session.setMeterView(AudioSession::MeterView::Hidden);
    session.start();
    if (!waitFor([&] { return session.visualAvailable(0); }) || activeMics() != 0)
        return false;
    using View = AudioSession::MeterView;
    const auto live = [&] {
        return activeMics() == 1 && session.endpoint(0).peaks.level[0] > -55 && !session.voiceMicInUse();
    };
    const auto idle = [&] { return activeMics() == 0; };
    session.setMeterView(View::Mixer);
    if (!session.endpoint(0).muted || waitFor([&] { return !idle(); }, 250)) return false;
    if (!session.setMuted(0, false) || !waitFor(live) || session.visualFrame().level != 0) {
        qWarning() << "Visible Mixer did not meter an idle mic independently of calls";
        return false;
    }
    session.setMeterView(View::Hidden);
    if (!waitFor(idle)) return false;
    session.setMeterView(View::Mixer);
    if (!waitFor(live)) return false;
    session.setMeterView(View::Nodes);
    // Nodes meters existing calls passively. Let the source settle into IDLE.
    if (!waitFor(idle) || waitFor([&] { return session.voiceMicInUse(); }, 1800) || !idle())
        return false;
    QProcess recorder;
    recorder.setStandardOutputFile(QProcess::nullDevice());
    recorder.start("parec", {"--raw", "--device=voice_out", "--property=node.name=direct_call"});
    const bool metered = recorder.waitForStarted() &&
        waitFor([&] { return session.voiceMicInUse() && session.endpoint(0).peaks.level[0] > -55; }) &&
        idle();
    session.setMeterView(View::Mixer);
    const bool callVisible = waitFor([&] { return session.voiceMicInUse() && activeMics() == 1; });
    recorder.terminate();
    recorder.waitForFinished(1000);
    if (!metered || !callVisible || !waitFor(live)) {
        qWarning() << "Voice Mic did not follow the external call across views";
        return false;
    }
    if (!session.setMuted(0, true) || !waitFor(idle) || !session.setMuted(0, false) || !waitFor(live))
        return false;
    // Rebinding Voice Mic must resume metering without opening another tab.
    session.bindEndpoint(0, {});
    if (!waitFor(idle)) return false;
    session.bindEndpoint(0, "voice_out");
    if (!waitFor(live)) return false;
    session.setVisualInputs({{0}}, LevelMode::Follow);
    if (!waitFor([&] { return live() && session.visualFrame().level > .01; })) return false;
    session.setMeterView(View::Editor);
    if (activeMics() != 1) return false;
    session.setVisualInputs({}, LevelMode::Follow);
    if (!waitFor(idle) || !session.setMuted(0, true)) return false;
    session.setMeterView(View::Hidden);
    session.setVisualInputs({{0}}, LevelMode::Follow);
    if (!waitFor([&] { return activeMics() == 1; }) || session.voiceMicInUse() ||
        !session.endpoint(0).muted || session.visualFrame().level != 0) {
        qWarning() << "Idle Voice Mic did not activate silently";
        return false;
    }
    if (!session.setMuted(0, false) || !waitFor([&] { return session.visualFrame().level > .01; }) ||
        session.voiceMicInUse() || !session.setMuted(0, true) || session.visualFrame().level != 0) {
        qWarning() << "Processed Voice Mic did not follow mute";
        return false;
    }
    session.setMeterView(View::Nodes);
    QProcess call;
    call.start("parec", {"--raw", "--device=voice_out", "--property=node.name=call"});
    if (!call.waitForStarted() || !waitFor([&] { return session.voiceMicInUse(); })) return false;
    call.terminate();
    call.waitForFinished(1000);
    if (!waitFor([&] { return !session.voiceMicInUse(); }) || activeMics() != 1 ||
        session.visualFrame().level != 0) {
        qWarning() << "Visualizer counted as an external recorder or leaked speech";
        return false;
    }
    session.setVisualInputs({{1}}, LevelMode::Follow);
    if (!waitFor([&] { return activeMics() == 0; })) return false;
    session.setVisualInputs({{0}}, LevelMode::Follow);
    if (!waitFor([&] { return activeMics() == 1; })) return false;
    session.setVisualInputs({}, LevelMode::Follow);
    return waitFor([&] { return activeMics() == 0; });
}
} // namespace

int main(int argc, char **argv) {
    const auto speech = qgetenv("MATRIX_SPEECH_TEST_DIR");
    const auto path = speech.isEmpty() ? qgetenv("MATRIX_METER_TEST_DIR") : speech;
    if (path.isEmpty() || qgetenv("PIPEWIRE_RUNTIME_DIR") != path ||
        qgetenv("PULSE_SERVER") != "unix:" + path + "/pulse/native")
        return 77;
    qputenv("QT_FORCE_STDERR_LOGGING", "1");
    QCoreApplication app(argc, argv);
    return (speech.isEmpty() ? playbacks() : microphone()) ? 0 : 1;
}
