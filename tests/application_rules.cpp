#include "routing_model.h"

#include <QCoreApplication>
#include <QTemporaryDir>

using namespace AppRouting;
using namespace MatrixLayout;

#define CHECK(value)                                                                                         \
    do {                                                                                                     \
        if (!(value))                                                                                        \
            qFatal("Failed: %s", #value);                                                                    \
    } while (false)

int main(int argc, char **argv) {
    QTemporaryDir work;
    CHECK(work.isValid());
    qputenv("XDG_CONFIG_HOME", work.path().toUtf8());
    QCoreApplication app(argc, argv);

    Application stream{};
    stream.name = "Firefox";
    stream.node = "firefox-2";
    stream.binary = "firefox";
    stream.serial = "942";
    stream.title = "Team Call · weekly sync";
    const QJsonObject general{{"app", "firefox"}, {"bus", "media"}};
    const QJsonObject call{{"app", "Firefox"}, {"title", "Call"}, {"bus", "aux"}};
    const QJsonObject team{{"binary", "FIREFOX"}, {"title", "team call"}, {"bus", "chat"}};
    const QJsonObject tie{{"binary", "Firefox"}, {"title", "team call"}, {"bus", "media"}};
    const QJsonArray rules{general, call, team, tie};
    CHECK(winner(rules, stream) == 2);
    CHECK(winner({tie, team}, stream) == 0);
    stream.title = "Another call";
    CHECK(winner(rules, stream) == 1);
    for (const QString &title : {"", "Playback", "Audio Stream", "New tab"}) {
        stream.title = title;
        CHECK(winner(rules, stream) == 0);
    }
    stream.title = "Audio Stream";
    CHECK(winner({QJsonObject{{"title", "Stream"}}}, stream) == -1);
    stream.binary = "GAME.EXE";
    stream.name = "Windows Game";
    CHECK(winner({general, QJsonObject{{"binary", "game.exe"}}}, stream) == 1);
    CHECK(winner(rules, stream) == -1);
    CHECK(playbackBus({}, stream).isEmpty());
    Application fluxer{};
    fluxer.name = "Fluxer";
    fluxer.binary = "fluxer";
    fluxer.title = "Playback";
    fluxer.node = fluxer.name;
    const QJsonArray moved{QJsonObject{{"source", "fluxer-playback:Fluxer"}, {"connected", true},
                                      {"target", R"(["audio","sink","bus_media","","",""])"}}};
    CHECK(savedOverride(moved, fluxer));
    fluxer.node = "fluxer-user-123";
    CHECK(!savedOverride(moved, fluxer));
    fluxer.node = fluxer.name;
    CHECK(!savedOverride(moved, stream));
    CHECK(playbackBus({}, fluxer) == "chat");
    CHECK(playbackBus(QJsonObject{{"bus", "aux"}}, fluxer) == "aux");
    fluxer.explicitTarget = true;
    CHECK(playbackBus({}, fluxer).isEmpty());
    fluxer.explicitTarget = false;
    fluxer.binary = "chrome";
    CHECK(!savedOverride(moved, fluxer));
    CHECK(playbackBus({}, fluxer).isEmpty());
    fluxer.binary.clear();
    CHECK(playbackBus({}, fluxer) == "chat");
    QJsonObject saved{{"source", R"(["audio","app","firefox-2","Firefox"])"}};
    CHECK(savedOverride({saved}, stream));
    saved["sourceId"] = "input:123";
    CHECK(!savedOverride({saved}, stream));
    saved["sourceId"] = "input:942";
    CHECK(savedOverride({saved}, stream));

    auto config = load();
    CHECK(config.buses.size() == 4 && config.a1 && config.a2);
    const QSet<QString> shared{"game", "media"};
    CHECK(needsConsent(config, shared, "chat", "game"));
    CHECK(!needsConsent(config, shared, "chat", "aux"));
    CHECK(!needsConsent(config, shared, "game", "media"));
    config.a2 = false;
    CHECK(!needsConsent(config, shared, "chat", "game"));
    config.rules = rules;

    // A stale screen-share patch does not override a normal playback rule.
    saved["connected"] = false;
    saved["target"] = R"(["audio","sink","fluxer-direct-capture-321-2","","",""])";
    CHECK(!savedOverride({saved}, stream));
    auto capture = saved;
    capture["target"] = R"(["audio","consumer","fluxer-direct-capture-321-2-stream","Fluxer","",""])";
    capture["connected"] = true;
    CHECK(!savedOverride({saved, capture}, stream));
    saved["target"] = R"(["audio","sink","bus_chat","","",""])";
    CHECK(savedOverride({capture, saved}, stream));
    saved["target"] = R"(["audio","sink","fluxer-direct-capture-321-2-extra","","",""])";
    CHECK(savedOverride({saved}, stream));

    auto bus = config.newBus();
    bus.name = "Podcasts";
    bus.icon = "Headphones";
    bus.color = "#64afcc";
    config.buses.insert(2, bus);
    CHECK(save(config));
    CHECK(toJson(load()) == toJson(config));
    CHECK(load().buses[2].slot == 4 && load().buses[3].slot == 2);
    config.buses.swapItemsAt(2, 4);
    config.buses[4].name = "Interviews";
    CHECK(save(config));
    CHECK(load().buses[4].endpoint() == bus.endpoint());
    auto invalid = config;
    invalid.buses[1].name = "Edited Chat";
    CHECK(!save(invalid));
    invalid = config;
    invalid.buses[4].name = "aUx";
    CHECK(!save(invalid));
    invalid = config;
    invalid.buses[4].slot = 0;
    CHECK(!save(invalid));
    CHECK(toJson(load()) == toJson(config));
    QFile damaged(path());
    CHECK(damaged.open(QIODevice::WriteOnly));
    damaged.write("{truncated");
    damaged.close();
    const auto minimal = load();
    CHECK(!minimal.a1 && !minimal.a2 && minimal.buses.size() == 2);
    CHECK(!save(minimal));
    CHECK(damaged.open(QIODevice::ReadOnly) && damaged.readAll() == "{truncated");
    return 0;
}
