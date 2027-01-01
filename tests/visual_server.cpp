#include "visual_server.h"
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>
#include <cmath>
#undef NDEBUG
#include <cassert>

static QJsonObject receive(QLocalSocket &socket, QByteArray *body = nullptr) {
    auto wait = [&](int n) {
        for (int i = 0; i < 200 && socket.bytesAvailable() < n; ++i)
            QTest::qWait(2);
        assert(socket.bytesAvailable() >= n);
    };
    wait(4);
    int size = qFromLittleEndian<quint32>(socket.read(4).constData());
    assert(size > 0 && size < 65536);
    wait(size);
    auto h = QJsonDocument::fromJson(socket.read(size)).object();
    int bytes = h["bytes"].toInt(-1);
    assert(bytes >= 0);
    wait(bytes);
    auto data = socket.read(bytes);
    if (body)
        *body = data;
    return h;
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    AudioSession audio;
    const auto path = dir.filePath("socket");
    VisualServer server(audio, path);
    auto subscribe = [&](QLocalSocket &c, QByteArray source, QByteArray feeds) {
        c.connectToServer(path);
        assert(c.waitForConnected(100));
        c.write("{\"version\":1,\"op\":\"subscribe\",\"source\":\"" + source + "\",\"feeds\":[" + feeds +
                "]}\n");
        c.flush();
    };
    // The worker processes several blocks independently of the display clock.
    MusicCues worker;
    std::array<float, 12000> silence{};
    worker.submit({silence.data(), 6000, 48000, true});
    for (int i = 0; i < 200 && worker.latest(1125)["status"] != "ready"; ++i)
        QTest::qWait(1);
    const auto quiet = worker.latest(1125);
    assert(quiet["status"] == "ready" && quiet["guitar"].toObject()["present"] == false);
    assert(quiet["vocals"].toObject()["attackMs"] == 0);
    // Sparse bass-only kicks drive the beat, not the guitar hand.
    for (int block = 0; block < 15; ++block) {
        for (int i = 0; i < 6000; ++i) {
            const int n = (block * 6000 + i) % 24000;
            silence[2 * i] = silence[2 * i + 1] =
                .54f * std::sin(2 * M_PI * 85 * n / 48000.) * std::exp(-n / 1920.);
        }
        const auto end = 1125 + 125 * (block + 1);
        worker.submit({silence.data(), 6000, 48 * (end - 125), false});
        for (int i = 0; i < 200 && worker.latest(end)["cueMs"].toInteger() < end - 64; ++i)
            QTest::qWait(1);
        const auto next = worker.latest(end);
        assert(next["status"] == "ready" && next["guitar"].toObject()["attackMs"] == 0);
    }
    worker.reset();
    assert(worker.latest(1125)["status"] == "warming");
    QLocalSocket aux, media, mix, bad;
    audio.sampleSharingChanged(false);
    QLocalSocket denied;
    subscribe(denied, "media", "\"pcm\"");
    assert(receive(denied)["error"] == "sample sharing disabled");
    subscribe(bad, "voice_out", "\"beat\"");
    assert(receive(bad).contains("error"));
    subscribe(aux, "aux", "\"levels\",\"spectrum\"");
    subscribe(media, "media", "\"beat\",\"levels\",\"guitar\",\"vocals\"");
    subscribe(mix, "mix", "\"levels\"");
    receive(aux);
    receive(media);
    receive(mix);
    std::array<float, 1920> samples{};
    for (int i = 0; i < 960; ++i)
        samples[2 * i] = samples[2 * i + 1] = .1f * std::sin(i * .01f);
    audio.busSamples(1, samples.data(), 960, {1, 1}, .2f, true);
    QByteArray payload;
    auto a = receive(aux, &payload);
    assert(a["level"].toDouble() > 0 && payload.size() == 512 * 8);
    assert(!a.contains("bpm"));
    auto m = receive(media);
    assert(m["recognition"] == "warming" && !m.contains("waveFrames"));
    assert(m["source"] == "media" && m["level"].toDouble() == 0 && m.contains("bpm"));
    assert(receive(mix)["level"].toDouble() > 0);
    audio.busReset(1);
    assert(receive(aux)["level"].toDouble() == 0 && receive(mix)["level"].toDouble() == 0);
    audio.sampleSharingChanged(true);
    QLocalSocket raw;
    subscribe(raw, "aux", "\"levels\",\"waveform\",\"pcm\"");
    receive(raw);
    // Switch the panel's own capture and meters off and on. The external
    // client stays connected to the same Aux signal throughout.
    QJsonObject previous;
    for (bool visible : {true, false, true}) {
        audio.setMeterView(visible ? AudioSession::MeterView::Nodes : AudioSession::MeterView::Hidden);
        audio.setVisualInputs(visible ? QList<Viz::Input>{{1}} : QList<Viz::Input>{}, Viz::LevelMode::Follow);
        for (auto &sample : samples) sample *= .5f;
        audio.busSamples(1, samples.data(), 960, {1, 1}, 1, true);
        const auto header = receive(raw, &payload);
        assert(header["waveFrames"] == 512 && header["frames"] == 960);
        assert(payload.size() == (512 + 960) * 8 &&
               !memcmp(payload.data() + 4096, samples.data(), sizeof(samples)));
        if (!previous.isEmpty()) {
            assert(header["sequence"].toInteger() == previous["sequence"].toInteger() + 1);
            assert(header["timeMs"].toInteger() >= previous["timeMs"].toInteger());
            assert(header["gap"] == false && header["first"].toInteger() == previous["first"].toInteger() + 960);
        }
        previous = header;
    }
    assert(receive(raw)["frames"] == 0);
    audio.sampleSharingChanged(false);
    assert(receive(raw).contains("event"));
    const auto revoked = receive(raw);
    assert(revoked["bytes"] == 0 && revoked.contains("level"));
}
