#include "audio_session.h"
#include "../src/voice/speech_activity.h"
#include <QCoreApplication>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QThread>

namespace {
template <typename Check> bool waitFor(Check done, int timeout = 3500) {
    QElapsedTimer clock;
    clock.start();
    do {
        QCoreApplication::processEvents();
        if (done())
            return true;
        QThread::msleep(15);
    } while (clock.elapsed() < timeout);
    return false;
}

void record(QProcess &process, const QString &node, bool passive = false) {
    process.start("parec", {"--raw", "--device=voice_out", "--rate=48000", "--channels=1",
                            "--format=s16le", "--latency-msec=30", "--property=node.name=" + node,
                            passive ? "--property=node.passive=true" : "--property=node.passive=false"});
}

void stop(QProcess &process) {
    process.terminate();
    process.waitForFinished(1000);
}

bool receivesSilence(QProcess &process) {
    if (!waitFor([&] { return process.bytesAvailable() > 48000; }))
        return false;
    const auto data = process.readAll();
    return data == QByteArray(data.size(), '\0');
}

bool patch(const QStringList &args) {
    QProcess link;
    link.start("pw-link", args);
    return link.waitForFinished(1000) && link.exitStatus() == QProcess::NormalExit && !link.exitCode();
}

bool indirectRecorderVisible() {
    QProcess pactl;
    pactl.start("pactl", {"-f", "json", "list", "source-outputs"});
    if (!pactl.waitForFinished(1000) || pactl.exitCode())
        return false;
    const auto outputs = QJsonDocument::fromJson(pactl.readAll()).array();
    for (const auto &entry : outputs) {
        const auto output = entry.toObject();
        const auto properties = output["properties"].toObject();
        if (properties["node.name"] == "webrtc")
            return properties.contains("object.serial") && !output["corked"].toBool(true) &&
                   output["source"].toInteger(-1) == AudioSession::noDevice;
    }
    return false;
}

bool checkIndirectCapture(AudioSession &audio) {
    // Leave the middle of the chain disconnected. Both DSP nodes and an
    // uncorked recorder exist, but the recorder cannot hear Voice Mic yet.
    const auto inUse = [&] { return audio.voiceMicInUse(); };
    QProcess call;
    call.start("pw-cat", {"-r", "--raw", "--target", "0", "--rate", "48000", "--channels", "1",
                          "--channel-map", "MONO", "--format", "s16", "-P",
                          "{ node.name = webrtc media.name = \"WEBRTC VoiceEngine\" media.role = Communication }", "-"});
    // WirePlumber can replace the initial port even after a few samples
    // arrive. Require a quarter second of audio and an uncorked stream.
    if (!call.waitForStarted() || !patch({"voice_out:capture_MONO", "ee_sie_reverb:input_MONO"}) ||
        !waitFor([&] {
            if (call.bytesAvailable() >= 24000 && indirectRecorderVisible()) return true;
            if (!call.waitForReadyRead(100))
                patch({"ee_sie_output_level:monitor_MONO", "webrtc:input_MONO"});
            return false;
        })) {
        qWarning() << "Indirect capture did not start" << call.readAllStandardError();
        QProcess::execute("pw-link", {"-iol"});
        return false;
    }
    if (waitFor(inUse, 650)) {
        qWarning() << "Unrelated recorder or DSP alone counted as a Voice Mic consumer";
        return false;
    }
    const QString from = "ee_sie_reverb:monitor_MONO", to = "ee_sie_output_level:input_MONO";
    if (!patch({from, to}) || !waitFor(indirectRecorderVisible) || !waitFor(inUse)) {
        qWarning() << "Missed Voice Mic capture through EasyEffects with an unknown PulseAudio source";
        return false;
    }
    call.readAll(); // Discard the audio captured before the complete route was observed.
    if (!audio.endpoint(AudioSession::microphone).muted || !receivesSilence(call)) {
        qWarning() << "Muted Voice Mic leaked audio or stopped on the indirect path";
        return false;
    }
    if (!patch({"-d", from, to}) || !waitFor([&] { return !inUse(); }) ||
        !patch({from, to}) || !waitFor(inUse)) {
        qWarning() << "Voice Mic usage did not follow DSP link changes";
        return false;
    }
    if (!audio.setMuted(0, false) ||
        !waitFor([&] { return audio.endpoint(0).peaks.level[0] > -55; }) ||
        !audio.setMuted(0, true)) {
        qWarning() << "The Mixer missed speech through a DSP chain";
        return false;
    }
    stop(call);
    if (!waitFor([&] { return !inUse(); })) {
        qWarning() << "DSP chain alone kept Voice Mic in use";
        return false;
    }
    return true;
}
} // namespace

int main(int argc, char **argv) {
    const auto path = qgetenv("MATRIX_SPEECH_TEST_DIR");
    if (path.isEmpty() || qgetenv("PIPEWIRE_REMOTE") != "pipewire-0" ||
        qgetenv("PIPEWIRE_RUNTIME_DIR") != path || qgetenv("XDG_RUNTIME_DIR") != path ||
        qgetenv("PULSE_SERVER") != "unix:" + path + "/pulse/native")
        return 77;
    QCoreApplication app(argc, argv);
    AudioSession audio;
    audio.bindEndpoint(AudioSession::microphone, "voice_out");
    audio.start();
    const auto inUse = [&] { return audio.voiceMicInUse(); };
    if (!waitFor([&] {
            return audio.endpoint(AudioSession::microphone).muted &&
                   audio.hardwareCards().value("alsa_output.fixture", -1) == 17 &&
                   audio.hardwareCards().value("alsa_input.fixture", -1) == 42;
        })) {
        qWarning() << "Missing hardware route or Voice Mic mute" << audio.hardwareCards();
        return 1;
    }
    QProcess meter, passive, first, second;
    record(meter, "matrix_meter_test");
    record(passive, "passive", true);
    if (!waitFor([&] { return meter.bytesAvailable() && passive.bytesAvailable(); }) || waitFor(inUse, 650)) {
        qWarning() << "Meter or passive stream treated as a recorder";
        return 1;
    }
    record(first, "call");
    if (!waitFor(inUse)) {
        qWarning() << "No active Voice Mic consumer";
        return 1;
    }
    auto *activity = voice::speechActivity();
    if (!activity)
        return 1;
    activity->listen(true);
    if (!waitFor([&] { return activity->poll() == voice::SpeechActivity::Speaking; })) {
        qWarning() << "Missing pre-mute speech signal";
        return 1;
    }
    activity->listen(false);
    if (!receivesSilence(first)) {
        qWarning() << "Muted Voice Mic delivered non-silent output or stopped";
        return 1;
    }
    // A native PipeWire client must keep the warning eligible after the
    // original PulseAudio recorder disconnects.
    second.start("pw-cat", {"-r", "--raw", "--target", "voice_out", "--rate", "48000",
                            "--channels", "1", "--format", "s16", "-"});
    if (!waitFor([&] { return second.bytesAvailable() > 4096; })) {
        qWarning() << "Native recorder failed" << second.readAllStandardError();
        return 1;
    }
    stop(first);
    if (waitFor([&] { return !inUse(); }, 650)) {
        qWarning() << "Lost second consumer";
        return 1;
    }
    stop(second);
    if (!waitFor([&] { return !inUse(); })) {
        qWarning() << "Last consumer was not cleared";
        return 1;
    }
    // A second voice_in makes the physical microphone ambiguous. Retain
    // the playback mapping and recover the mic when only one route remains.
    QProcess duplicate;
    record(duplicate, "voice_in");
    const auto hasMic = [&] { return audio.hardwareCards().contains("alsa_input.fixture"); };
    if (!waitFor([&] { return !hasMic(); }) || inUse() ||
        audio.hardwareCards().value("alsa_output.fixture", -1) != 17) {
        qWarning() << "Ambiguous microphone selected" << audio.hardwareCards();
        return 1;
    }
    stop(duplicate);
    if (!waitFor(hasMic)) {
        qWarning() << "Microphone route not restored";
        return 1;
    }
    stop(passive);
    stop(meter);
    return checkIndirectCapture(audio) ? 0 : 1;
}
