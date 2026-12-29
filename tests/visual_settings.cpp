#include "visual_settings.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QTemporaryDir>

#define CHECK(x)                                                                                                  \
    do {                                                                                                          \
        if (!(x)) {                                                                                               \
            qCritical() << #x << __LINE__;                                                                        \
            return 1;                                                                                             \
        }                                                                                                         \
    } while (false)
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
    QSettings::setPath(QSettings::NativeFormat, QSettings::SystemScope, dir.path());
    using namespace Viz;
    {
        Settings s;
        CHECK(s.mix().ids == QStringList{"bus_aux"});
        CHECK(!s.shuffle && s.shuffleInterval == 30 && s.shuffleTransitionMs == 5000);
        CHECK(s.spectrumBands == 512);
        CHECK(s.frameRate == Viz::Settings::followSettings);
        CHECK(s.targetFps(144) == 144);
        CHECK(s.targetFps(144, {MeterPerformance::Low}) == 30);
        CHECK(s.targetFps(144, {MeterPerformance::Medium}) == 60);
        CHECK(s.targetFps(144, {MeterPerformance::VeryHigh}) == 288);
        CHECK(s.targetFps(144, {MeterPerformance::Ultra}) == 1000);
        CHECK(s.targetFps(144, MeterPerformance::fromLegacy(83)) == 83);
        const MeterPerformance manual{MeterPerformance::VeryHigh, 0, 165};
        CHECK(s.targetFps(144, manual) == 165);
        s.frameRate = Settings::followDisplay;
        CHECK(s.targetFps(143.99) == 143.99 && s.targetFps(0) == 60);
        CHECK(s.targetFps(143.99, manual) == 165);
        s.frameRate = 137;
        CHECK(s.targetFps(144, manual) == 137);
        s.spectrumBands = 2048;
        s.select(0);
        s.mix().ids << "bus_media";
        s.mix().mode = LevelMode::Independent;
        s.mix().trim["bus_media"] = -11;
        s.select(1);
        CHECK(s.mix().ids.size() == 2);
        s.setCustomMix(true);
        s.mix().ids = {"bus_media", "voice_out"};
        s.look = s.visual().presets.last();
        s.look.speed = 1.75f;
        s.personal["Evening / test"] = s.look;
        s.select(0);
        CHECK(!s.customMix() && s.mix().ids.contains("bus_aux"));
        s.select(1);
        CHECK(s.mix().ids.contains("voice_out"));
        CHECK(s.spectrumBands == 2048);
        s.libraryPinned = true;
        s.save();
    }
    Settings s;
    CHECK(s.frameRate == 137 && s.targetFps(60) == 137);
    CHECK(s.spectrumBands == 2048);
    CHECK(s.index() == 1 && s.libraryPinned && s.customMix());
    CHECK(s.mix().ids == QStringList{"bus_media"});
    CHECK(s.look.speed == 1.75f && s.personal["Evening / test"].save() == s.look.save());
    s.setCustomMix(false);
    CHECK(s.mix().ids.size() == 2 && s.mix().mode == LevelMode::Independent);
    CHECK(s.mix().trim["bus_media"] == -11);
    s.mix().ids << "voice_out";
    s.save();
    Settings restored;
    CHECK(!restored.customMix() && !restored.mix().ids.contains("voice_out"));

    CHECK(restored.favorites.isEmpty());
    const QStringList initial{"Galaxy", "Oscilloscope", "Supernova", "Wormhole"};
    {
        ShuffleBag bag;
        const int a = findVisual(initial.at(0)), b = findVisual(initial.at(1)), c = findVisual(initial.at(2));
        CHECK(bag.next({}, -1) == -1);
        CHECK(bag.next({"Galaxy", "Galaxy", "Unknown visual"}, b) == -1);
        CHECK(bag.next({"Galaxy", "Unknown visual", "Oscilloscope"}, a) == b);
        CHECK(bag.next({"Galaxy", "Oscilloscope"}, b) == a);
        // Adding a favorite to a completed pair lets it play before either repeats.
        CHECK(bag.next(initial.mid(0, 3), a) == c);
        CHECK(bag.next({"Galaxy", "Supernova"}, c) == a);
        CHECK(bag.next({"Supernova"}, a) == -1);
        CHECK(bag.next(initial, -1) >= 0);

        bag.reset();
        int current = a;
        auto stars = initial;
        for (int round = 0; round < 24; ++round) {
            QSet<int> remaining;
            for (const auto &name : stars)
                remaining.insert(findVisual(name));
            for (int draw = 0; draw < stars.size(); ++draw) {
                const auto next = bag.next(stars, current);
                CHECK(next != current && remaining.remove(next));
                current = next;
                stars.move(0, stars.size() - 1);
            }
            CHECK(remaining.isEmpty());
        }
    }
    for (const auto &name : initial)
        restored.toggleFavorite(name);
    restored.toggleFavorite("Unknown visual");
    CHECK(restored.favorites == initial);
    restored.moveFavorite({"Galaxy", "Supernova", "Wormhole"}, 0, 2);
    const QStringList reordered{"Supernova", "Oscilloscope", "Wormhole", "Galaxy"};
    CHECK(restored.favorites == reordered);
    restored.moveFavorite({"Galaxy", "Supernova"}, 0, 1);
    restored.moveFavorite({"Supernova", "Unknown visual"}, 0, 1);
    restored.moveFavorite(restored.favorites, -1, 1);
    restored.moveFavorite(restored.favorites, 0, 4);
    CHECK(restored.favorites == reordered && restored.index() == 1);
    restored.shuffle = true;
    restored.shuffleInterval = 47;
    restored.shuffleTransitionMs = 2750;
    restored.save();

    Settings browser;
    CHECK(browser.favorites == reordered);
    CHECK(browser.shuffle && browser.shuffleInterval == 47 && browser.shuffleTransitionMs == 2750);
    browser.select(findVisual("Galaxy"));
    CHECK(browser.shuffle && browser.shuffleInterval == 47 && browser.shuffleTransitionMs == 2750);
    browser.moveFavorite(browser.favorites, 3, 0);
    browser.toggleFavorite("Oscilloscope");
    CHECK(browser.favorites == QStringList({"Galaxy", "Supernova", "Wormhole"}));
    browser.toggleFavorite("Supernova");
    browser.toggleFavorite("Wormhole");
    browser.save();
    CHECK(Settings().favorites == QStringList{"Galaxy"});
    browser.toggleFavorite("Galaxy");
    browser.save();
    CHECK(Settings().favorites.isEmpty());

    QSettings store("LocalAudio", "Visualizer");
    browser.shuffle = false;
    browser.shuffleInterval = 5;
    browser.shuffleTransitionMs = 1000;
    browser.save();
    Settings shortest;
    CHECK(!shortest.shuffle && shortest.shuffleInterval == 5 && shortest.shuffleTransitionMs == 1000);
    browser.shuffleInterval = 3600;
    browser.shuffleTransitionMs = 15000;
    browser.save();
    Settings longest;
    CHECK(longest.shuffleInterval == 3600 && longest.shuffleTransitionMs == 15000);
    store.setValue("shuffle", "invalid");
    CHECK(!Settings().shuffle);
    for (auto invalid : {"", "invalid", "4", "3601", "4294967301"}) {
        store.setValue("shuffleInterval", invalid);
        CHECK(Settings().shuffleInterval == 30 && Settings().shuffleTransitionMs == 15000);
    }
    for (auto invalid : {"invalid", "0", "999", "15001"}) {
        store.setValue("shuffleTransitionMs", invalid);
        CHECK(Settings().shuffleTransitionMs == 5000);
    }
    for (int bands : bandCounts) {
        browser.spectrumBands = bands;
        browser.save();
        CHECK(Settings().spectrumBands == bands);
    }
    for (int invalid : {-1, 0, 32, 257, 8192}) {
        store.setValue("spectrumBands", invalid);
        CHECK(Settings().spectrumBands == 512);
    }
    store.setValue("favorites", QStringList{"Wormhole", "Unknown visual", "Galaxy", "Wormhole"});
    CHECK(Settings().favorites == QStringList({"Wormhole", "Galaxy"}));
    store.setValue("visual", "Unknown visual");
    const QByteArray retained = R"({"active":{"speed":2.75}})";
    store.setValue("looks/Unknown visual", retained);
    Settings unavailable;
    CHECK(unavailable.visual().name == "Galaxy");
    unavailable.save();
    CHECK(store.value("visual").toString() == "Galaxy");
    CHECK(store.value("looks/Unknown visual").toByteArray() == retained);
    CHECK(store.value("favorites").toStringList() == QStringList({"Wormhole", "Galaxy"}));
    store.remove("trackStyle");
    store.remove("lastTrackStyle");
    store.setValue("showNowPlaying", false);
    Settings legacy;
    CHECK(legacy.trackStyle == TrackStyle::Off);
    legacy.toggleTracks();
    CHECK(legacy.trackStyle == TrackStyle::FlyingCover);
    for (auto style : {TrackStyle::StaticCover, TrackStyle::FlyingCover, TrackStyle::Flying}) {
        browser.setTrackStyle(style);
        browser.save();
        store.remove("lastTrackStyle"); // Existing visible setups have only the active style.
        Settings visible;
        CHECK(visible.trackStyle == style);
        visible.toggleTracks();
        CHECK(visible.trackStyle == TrackStyle::Off);
        visible.save();
        Settings hidden;
        CHECK(hidden.trackStyle == TrackStyle::Off);
        hidden.toggleTracks();
        CHECK(hidden.trackStyle == style);
    }
    // Choosing Off in the settings menu should remember even an unsaved style change.
    browser.setTrackStyle(TrackStyle::StaticCover);
    browser.setTrackStyle(TrackStyle::Off);
    browser.save();
    Settings hidden;
    CHECK(hidden.trackStyle == TrackStyle::Off);
    hidden.toggleTracks();
    CHECK(hidden.trackStyle == TrackStyle::StaticCover);
    for (int invalid : {-1, 0, 99}) {
        store.setValue("lastTrackStyle", invalid);
        Settings fallback;
        CHECK(fallback.trackStyle == TrackStyle::Off);
        fallback.toggleTracks();
        CHECK(fallback.trackStyle == TrackStyle::FlyingCover);
    }
#ifdef MATRIX_GOLD_RIVERS
    constexpr int seed = 8;
    const int rivers = findVisual("Gold Rivers"), galaxy = findVisual("Galaxy");
    CHECK(rivers >= 0 && galaxy >= 0);
    Settings terrain;
    terrain.select(galaxy);
    const auto originalGalaxy = terrain.look.save();
    CHECK(!terrain.saveTerrainBookmark("Delta"));
    terrain.select(rivers);
    CHECK(terrain.terrainBookmarks().isEmpty());
    CHECK(!terrain.saveTerrainBookmark("   "));
    terrain.look.landscape = 0;
    for (int n : {0, 1, 2, 3, 998, 999}) {
        terrain.look.values[seed] = n;
        const int profile = terrain.look.landscapeId();
        terrain.generateTerrain();
        CHECK(terrain.look.values[seed] >= 0 && terrain.look.values[seed] <= 999);
        CHECK(terrain.look.landscape == 0 && terrain.look.landscapeId() != profile);
    }
    terrain.look.landscape = 3;
    terrain.look.relief = 1.5f;
    const int prior = qRound(terrain.look.values[seed]);
    terrain.generateTerrain();
    CHECK(terrain.look.values[seed] != prior && terrain.look.landscapeId() == 3 && terrain.look.relief == 1.5f);
    terrain.look.values[seed] = 0;
    CHECK(terrain.saveTerrainBookmark(" Delta "));
    CHECK(terrain.terrainBookmarks().value("Delta").matches(terrain.look));
    terrain.look.relief = 0.f;
    CHECK(!terrain.terrainBookmarks().value("Delta").matches(terrain.look));
    terrain.look.landscape = 0;
    terrain.look.values[seed] = 999;
    CHECK(terrain.saveTerrainBookmark("Ice / shelf"));
    CHECK(terrain.newTerrainOnOpen);
    terrain.personal["Delta"] = terrain.look;
    terrain.look.color = QColor("#882244");
    terrain.look.third = QColor("#88ee11");
    terrain.look.focusDistance = .26f;
    terrain.look.aperture = .37f;
    terrain.look.values[1] = 1.7f;
    terrain.look.drivers[1] = Driver::Bass;
    terrain.look.amounts[1] = .38f;
    terrain.save();

    Settings recalled;
    CHECK(recalled.terrainBookmarks().size() == 2);
    CHECK(!recalled.recallTerrainBookmark("Missing") && recalled.newTerrainOnOpen);
    auto expected = terrain.look;
    expected.values[seed] = 0;
    expected.landscape = 3;
    expected.relief = 1.5f;
    CHECK(recalled.recallTerrainBookmark("Delta") && !recalled.newTerrainOnOpen);
    CHECK(recalled.look.save() == expected.save());
    CHECK(recalled.personal.value("Delta").save() == terrain.personal.value("Delta").save());
    CHECK(recalled.recallTerrainBookmark("Ice / shelf") && recalled.look.values[seed] == 999);
    CHECK(recalled.look.landscape == 0 && recalled.look.relief == 0.f);
    CHECK(recalled.saveTerrainBookmark("Delta"));
    CHECK(recalled.removeTerrainBookmark("Ice / shelf") && !recalled.removeTerrainBookmark("Missing"));
    recalled.select(galaxy);
    CHECK(recalled.terrainBookmarks().isEmpty() && !recalled.recallTerrainBookmark("Delta"));
    CHECK(recalled.look.save() == originalGalaxy);
    recalled.save();
    CHECK(!QJsonDocument::fromJson(store.value("looks/Galaxy").toByteArray()).object().contains("terrainBookmarks"));
    recalled.select(rivers);
    CHECK(recalled.terrainBookmarks().size() == 1 && recalled.terrainBookmarks().value("Delta").matches(terrain.look));

    auto data = QJsonDocument::fromJson(store.value("looks/Gold Rivers").toByteArray()).object();
    data["terrainBookmarks"] = QJsonObject{
        {"  ", 0}, {"negative", -1}, {"large", 1000}, {"fraction", 5.5}, {"string", "4"}, {"Valid", 83},
        {"Unknown", QJsonObject{{"seed", 2}, {"landscape", 5}, {"relief", 1.}}},
        {"Too high", QJsonObject{{"seed", 3}, {"landscape", 4}, {"relief", 2.}}}};
    store.setValue("looks/Gold Rivers", QJsonDocument(data).toJson());
    Settings clean;
    clean.select(rivers);
    CHECK(clean.terrainBookmarks().size() == 1 && clean.recallTerrainBookmark("Valid"));
    CHECK(clean.look.values[seed] == 83 && clean.look.landscape == 1 && clean.look.relief == 1.f);
    clean.save();
    CHECK(Settings().terrainBookmarks().value("Valid").matches(clean.look));
#endif
}
