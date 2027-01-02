#include "../src/participant_profile.h"
#include "../src/cue_profile.h"
#include "effect_host.h"
#include "participant_dsp.h"
#include "participant_deep.h"
#include "rnnoise_delay.h"
#include <QCoreApplication>
#include <QProcess>
#include <QThread>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <sys/resource.h>
#include <thread>

#define CHECK(value)                                                                                         \
    do {                                                                                                     \
        if (!(value))                                                                                        \
            qFatal("%s:%d: %s", __FILE__, __LINE__, #value);                                                 \
    } while (false)

namespace {
QJsonObject plugin(const QString &id, const QString &key, double value, char uid) {
    return {{"id", id},
            {"uid", QString(32, QLatin1Char(uid))},
            {"enabled", true},
            {"params", QJsonObject{{key, value}}}};
}
struct Block {
    std::array<float, 480> l, r;
    void play(ParticipantDsp &dsp, float x = .4f) {
        l.fill(x);
        r.fill(-x * .5f);
        dsp.process(l.data(), r.data(), l.size());
    }
    void verify(float left, float right) const {
        for (size_t i = 0; i < l.size(); ++i) {
            CHECK(std::abs(l[i] - left) < 1e-5);
            CHECK(std::abs(r[i] - right) < 1e-5);
        }
    }
};
void vocalCues() {
    ParticipantDsp alice, bob;
    auto profile = ParticipantProfile::defaults();
    CHECK(bob.configure(profile));
    cues::Settings settings;
    settings.enabled = settings.buffered = true;
    settings.model = cues::Model::Q4;
    settings.selected = 0;
    settings.background = cues::Filter::Off;
    profile["vocalCues"] = cues::encode(settings);
    profile["denoise"] = "rnnoise"; // Kept for older services, overridden here.
    CHECK(alice.configure(profile));
    Block b;
    for (int i = 0; i < 8; ++i) {
        b.play(alice);
        b.verify(0, 0);
        b.play(bob);
        b.verify(.4f, -.2f);
    }
    settings.db[cues::Sneeze] = -25;
    profile["vocalCues"] = cues::encode(settings);
    CHECK(alice.configure(profile));
    b.play(alice);
    b.verify(.4f, -.2f);
    alice.resetCues();
    b.play(alice);
    b.verify(0, 0);
    alice.process(b.l.data(), b.r.data(), b.l.size(), false);
    for (int i = 0; i < 8; ++i) {
        b.play(alice, 0);
        b.verify(0, 0);
    }
    profile["vocalCues"] = "broken";
    profile["muted"] = true;
    CHECK(alice.configure(profile) && alice.cueModel() == -1);
}
void mutedRnnoise() {
    // A pulse in the final muted frame must never emerge after unmute,
    // including when it passes through the extra Vocal Cues buffer.
    for (bool buffered : {false, true}) {
        ParticipantDsp dsp;
        auto profile = ParticipantProfile::defaults();
        cues::Settings settings;
        settings.enabled = true;
        settings.buffered = buffered;
        settings.background = cues::Filter::Rnnoise;
        settings.selected = 0;
        profile["vocalCues"] = cues::encode(settings);
        CHECK(dsp.configure(profile));
        Block b{};
        b.l[0] = .5f;
        b.r[0] = -.5f;
        dsp.process(b.l.data(), b.r.data(), b.l.size(), false);
        const unsigned delay = voice::rnnoiseDelayFrames() + (buffered ? settings.extraMs() / 10 : 0);
        for (unsigned i = 0; i < delay; ++i) {
            b.play(dsp, 0);
            b.verify(0, 0);
        }
    }
}
void filters() {
    ParticipantDsp alice, bob;
    auto p = ParticipantProfile::defaults();
    CHECK(bob.configure(p));
    // The last mute/fader belongs to the routing service, outside these effects.
    p["volume"] = -6;
    p["muted"] = true;
    CHECK(alice.configure(p));
    Block b;
    b.play(alice);
    b.verify(.4f, -.2f);
    p["eq"] = true;
    p["preamp"] = -6.02059991;
    CHECK(alice.configure(p));
    b.play(alice);
    b.verify(.2f, -.1f);
    b.play(bob);
    b.verify(.4f, -.2f);
    p["eq"] = false;
    p["gate"] = true;
    CHECK(alice.configure(p));
    b.play(alice, .0001f);
    b.verify(0, 0);
    p["gate"] = false;
    p["limiter"] = true;
    p["ceiling"] = -6.02059991;
    CHECK(alice.configure(p));
    b.play(alice, 1);
    b.verify(.5f, -.5f);
    p["limiter"] = false;
    p["compressor"] = true;
    CHECK(alice.configure(p));
    for (int i = 0; i < 50; ++i)
        b.play(alice, .9f);
    CHECK(b.l.back() > 0 && b.l.back() < .25f);
    p["compressor"] = false;
    p["normalize"] = true;
    CHECK(alice.configure(p));
    b.play(alice);
    CHECK(b.l[0] == 0 && b.l[300] > .3f);
    p["normalize"] = false;
    for (const auto *mode : {"rnnoise", "deep"}) {
        p["denoise"] = mode;
        CHECK(alice.configure(p));
        CHECK(alice.warnings().isEmpty() == (p["denoise"] == "rnnoise"));
        b.play(alice);
        b.verify(0, 0);
        for (int i = 0; i < 8; ++i)
            b.play(alice);
        CHECK(std::all_of(b.l.begin(), b.l.end(), [](float x) { return std::isfinite(x); }));
    }
    // Caller denoising must never initialize the microphone's shared settings.
    CHECK(!QFile::exists(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/matrix-eq-v7"));
    p["ratio"] = 0;
    CHECK(!alice.configure(p));
}
void checkIdleWorker(const char *name) {
    // The synthetic plugin has no threads. The old half-millisecond poll
    // caused about 270 voluntary switches during this quiet interval.
    rusage before{}, after{};
    CHECK(getrusage(RUSAGE_SELF, &before) == 0);
    QThread::msleep(150);
    CHECK(getrusage(RUSAGE_SELF, &after) == 0);
    const auto switches = after.ru_nvcsw - before.ru_nvcsw;
    std::fprintf(stderr, "%s idle switches in 150 ms: %ld\n", name, long(switches));
    CHECK(switches < 40);
}
void microphoneDenoising(const char *path) {
    qputenv("AUDIO_MATRIX_DEEP_PATH", path);
    qputenv("MATRIX_TEST_DEEP_MONO", "1");
    {
        Deep mic("");
        for (int i = 0; i < 400 && !mic.running; ++i)
            QThread::msleep(5);
        CHECK(mic.running);
        checkIdleWorker("Voice Mic");
        // Queue several frames at once, then wake the same worker again.
        float input[480]{};
        for (unsigned batch = 0; batch < 2; ++batch) {
            for (unsigned i = 0; i < 8; ++i) {
                input[0] = float(batch * 8 + i + 1);
                mic.frame(input);
            }
            for (int i = 0; i < 400 && mic.done != mic.write; ++i)
                QThread::msleep(5);
            CHECK(mic.done == (batch + 1) * 8);
            for (unsigned i = 0; i < 8; ++i)
                CHECK(mic.output[i][0] == float(batch * 8 + i + 1) / 32768.f);
        }
    }
    qunsetenv("MATRIX_TEST_DEEP_MONO");
}
void stereoDenoising(const char *path) {
    qputenv("AUDIO_MATRIX_DEEP_PATH", path);
    const auto marker = qgetenv("XDG_RUNTIME_DIR") + "/simulate-deep-failure";
    qputenv("MATRIX_TEST_DEEP_EXIT", marker);
    ParticipantDsp dsp;
    auto p = ParticipantProfile::defaults();
    auto waitForEngine = [&](bool ready) {
        for (int i = 0; i < 400 && dsp.warnings().isEmpty() != ready; ++i)
            QThread::msleep(5);
        CHECK(dsp.warnings().isEmpty() == ready);
    };
    Block block;
    auto checkStereo = [&] {
        for (int i = 0; i < 60; ++i) {
            block.play(dsp);
            if (i > 12 && std::abs(block.l.back() - .4f) < 1e-5f) {
                block.verify(.4f, -.2f);
                return;
            }
            QThread::msleep(6);
        }
        CHECK(false);
    };
    for (int cycle = 0; cycle < 2; ++cycle) {
        p["denoise"] = "rnnoise";
        CHECK(dsp.configure(p));
        block.play(dsp);
        p["denoise"] = "deep";
        CHECK(dsp.configure(p));
        waitForEngine(true);
        if (!cycle)
            checkIdleWorker("Caller");
        checkStereo();
        if (!cycle) {
            QFile trigger(QString::fromLocal8Bit(marker));
            CHECK(trigger.open(QIODevice::WriteOnly));
            trigger.close();
            block.play(dsp);
            waitForEngine(false);
            CHECK(!trigger.exists());
            CHECK(dsp.warnings().join(" ").contains("RNNoise"));
            // Still processing on the original DSP, without a profile edit.
            for (int i = 0; i < 6; ++i) {
                block.play(dsp);
                for (float sample : block.l)
                    CHECK(std::isfinite(sample));
            }
            waitForEngine(true);
            checkStereo();
        }
        p["denoise"] = "off";
        CHECK(dsp.configure(p) && dsp.warnings().isEmpty());
    }
    qunsetenv("MATRIX_TEST_DEEP_EXIT");
}
void inserts(const QString &helper) {
    const QString lv2Id = "lv2:urn:matrix:test:multiply", ladspaId = "ladspa:9821:matrix_test_add";
    QProcess scanner;
    scanner.start(helper, {"--scan"});
    CHECK(scanner.waitForFinished(30000) && scanner.exitCode() == 0);
    QSet<QString> available;
    for (QJsonValue item : QJsonDocument::fromJson(scanner.readAllStandardOutput()).array())
        available.insert(item["id"].toString());
    CHECK(available.contains(lv2Id));
    CHECK(available.contains(ladspaId));

    ParticipantDsp alice, bob;
    auto p = ParticipantProfile::defaults();
    auto multiply = plugin(lv2Id, "gain", .5, 'a');
    auto add = plugin(ladspaId, "2", .1, 'b');
    p["plugins"] = QJsonArray{multiply, add};
    CHECK(alice.configure(p));
    CHECK(alice.warnings().isEmpty());
    multiply["uid"] = QString(32, 'c');
    add["uid"] = QString(32, 'd');
    p["plugins"] = QJsonArray{add, multiply};
    CHECK(bob.configure(p));
    Block b;
    b.play(alice);
    b.verify(.3f, 0);
    b.play(bob);
    b.verify(.25f, -.05f);
    multiply["params"] = QJsonObject{{"gain", 2}};
    p["plugins"] = QJsonArray{add, multiply};
    CHECK(bob.configure(p));
    b.play(bob);
    b.verify(1, -.2f);
    multiply["enabled"] = false;
    auto missing = plugin("lv2:urn:matrix:test:missing", "p", 1, 'e');
    p["plugins"] = QJsonArray{add, multiply, missing};
    CHECK(bob.configure(p) && bob.warnings().size() == 1);
    b.play(bob);
    b.verify(.5f, -.1f);
    add["params"] = QJsonObject{{"2", 1}}; // Emits NaN. Fail dry.
    p["plugins"] = QJsonArray{add};
    CHECK(bob.configure(p));
    b.play(bob);
    b.verify(.4f, -.2f);
    CHECK(bob.warnings().size() == 1);
    b.play(alice);
    b.verify(.3f, 0);

    // Apply changes concurrently with a live audio callback.
    std::atomic<bool> stop{false};
    std::thread audio([&] {
        while (!stop) {
            b.play(alice);
            CHECK(std::isfinite(b.l[0]));
        }
    });
    p = ParticipantProfile::defaults();
    for (int i = 0; i < 2000; ++i) {
        p["eq"] = bool(i % 2);
        p["preamp"] = i % 10;
        CHECK(alice.configure(p));
    }
    stop = true;
    audio.join();
    b.play(alice);
    CHECK(std::abs(b.l[0] - .4f * std::pow(10.f, 9.f / 20)) < 1e-5);
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 2 && app.arguments().at(1) == "--caller-denoiser")
        return ParticipantDeep::serve();
    CHECK(argc == 4);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
    qputenv("AUDIO_MATRIX_DEEP_PATH", (tmp.path() + "/missing.so").toUtf8());
    qputenv("LADSPA_PATH", argv[1]);
    qputenv("LV2_PATH", QFileInfo(argv[1]).absolutePath().toUtf8());
    filters();
    vocalCues();
    mutedRnnoise();
    inserts(argv[2]);
    stereoDenoising(argv[3]);
    microphoneDenoising(argv[3]);
}
