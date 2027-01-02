#include "../src/helpers/maxwell_activity.h"
#include <QtTest>

namespace {
QJsonObject node(int id, QString name, QString media, QString state = "running", QJsonObject props = {}) {
    props["node.name"] = name;
    if (!media.isEmpty())
        props["media.class"] = media;
    return {{"id", id}, {"type", "PipeWire:Interface:Node"},
            {"info", QJsonObject{{"state", state}, {"props", props}}}};
}

QJsonObject link(int id, int from, int to, QString state = "active") {
    return {{"id", id}, {"type", "PipeWire:Interface:Link"},
            {"info", QJsonObject{{"state", state}, {"output-node-id", from}, {"input-node-id", to}}}};
}

QJsonArray idle() {
    return {QJsonObject{{"id", 0}, {"type", "PipeWire:Interface:Core"},
                        {"info", QJsonObject{{"cookie", 4200000000LL}}}},
            node(1, "Dummy-Driver", {}, "suspended", {{"node.driver", true}}),
            node(2, "voice_out", "Audio/Source", "idle"),
            node(3, "alsa_output.fixture", "Audio/Sink", "suspended"),
            QJsonObject{{"id", 4}, {"type", "PipeWire:Interface:Metadata"}}};
}
} // namespace

class MaxwellActivityTest : public QObject {
    Q_OBJECT
  private slots:
    void incomplete() {
        QVERIFY(Maxwell::safeToReset(idle()));
        QVERIFY(!Maxwell::safeToReset({}));
        QVERIFY(!Maxwell::safeToReset({idle().first()}));
        QVERIFY(!Maxwell::safeToReset({idle().at(2)}));
        auto missingCookie = idle();
        missingCookie[0] = QJsonObject{{"id", 0}, {"type", "PipeWire:Interface:Core"}};
        QVERIFY(!Maxwell::safeToReset(missingCookie));
        for (const auto &bad : {QJsonObject{}, node(2, "duplicate", "Audio/Sink"),
                                node(8, "app", "Stream/Input/Audio", "unknown"), node(8, "app", {}),
                                link(8, 2, 999), link(8, 2, 3, "negotiating")}) {
            auto graph = idle();
            graph.append(bad);
            QVERIFY(!Maxwell::safeToReset(graph));
        }
    }

    void processingAndMeters() {
        auto graph = idle();
        graph << node(5, "voice_in", "Stream/Input/Audio")
              << node(6, "matrix_meter_voice_out", "Stream/Input/Audio")
              << node(7, "bus_game_maxwell_in", "Stream/Input/Audio")
              << node(8, "bus_chat_spdif_in", "Stream/Input/Audio")
              << node(9, "bus_media_stream_in", "Stream/Input/Audio")
              << node(10, "matrix_discord_clock", "Stream/Output/Audio")
              << node(11, "ee_sie_reverb", {}, "running",
                      {{"media.role", "DSP"}, {"node.group", "ee_source_group"}})
              << node(12, "easyeffects_source", "Audio/Source")
              << node(22, "matrix_mic_return", "Stream/Input/Audio")
              << link(23, 12, 22)
              << node(13, "pavucontrol", "Stream/Input/Audio", "running", {{"media.name", "Peak detect"}})
              << node(14, "music", "Stream/Output/Audio")
              << node(20, "ee_sie_level_meter", {}, "running",
                      {{"media.role", "DSP"}, {"node.group", "ee_source_group"}})
              << link(15, 2, 11) << link(16, 11, 20) << link(21, 20, 12) << link(17, 2, 6);
        QVERIFY(Maxwell::safeToReset(graph));
        graph << link(18, 12, 19) << node(19, "recorder", "Stream/Input/Audio", "idle");
        QVERIFY(!Maxwell::safeToReset(graph));
    }

    void recordingsAndCalls() {
        for (const auto &busy : {
                 node(5, "recorder", "Stream/Input/Audio"),
                 node(5, "monitor", "Stream/Input/Audio", "running",
                      {{"node.passive", true}, {"stream.monitor", true}, {"mute", true}}),
                 node(5, "discord_capture", "Stream/Input/Audio", "suspended"),
                 node(5, "share", "Stream/Input/Audio", "idle", {{"application.name", "discord_capture"}}),
                 node(5, "WEBRTC VoiceEngine", "Stream/Output/Audio"),
                 node(5, "WEBRTC VoiceEngine", "Stream/Input/Audio", "suspended"),
                 node(5, "browser", "Stream/Output/Audio", "running", {{"media.role", "Communication"}}),
                 node(5, "client", "Stream/Output/Audio", "running", {{"media.role", "phone"}}),
                 node(5, "webcam", "Stream/Input/Video")}) {
            auto graph = idle();
            graph << busy;
            QVERIFY(!Maxwell::safeToReset(graph));
        }
        auto paused = idle();
        paused << node(5, "recorder", "Stream/Input/Audio", "idle") << link(6, 2, 5, "paused");
        QVERIFY(Maxwell::safeToReset(paused));
        paused << node(7, "mpv", "Stream/Output/Audio", "idle") << link(8, 7, 3, "init");
        QVERIFY(Maxwell::safeToReset(paused));
        paused << link(9, 2, 5, "init");
        QVERIFY(!Maxwell::safeToReset(paused));
    }

    void previewAndShare() {
        auto graph = idle();
        graph << node(5, "kwin_wayland", "Video/Source") << node(6, "plasmashell", "Stream/Input/Video")
              << link(7, 5, 6);
        QVERIFY(Maxwell::safeToReset(graph));
        // The same KWin node can serve the desktop preview and a real share.
        graph << node(8, "Discord", "Stream/Input/Video") << link(9, 5, 8);
        QVERIFY(!Maxwell::safeToReset(graph));
    }
};
QTEST_GUILESS_MAIN(MaxwellActivityTest)
#include "maxwell_activity.moc"
