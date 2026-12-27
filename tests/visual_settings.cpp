#include "visual_settings.h"
#include <QCoreApplication>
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
        CHECK(s.spectrumBands == 512);
        CHECK(s.frameRate == Viz::Settings::followSettings);
        CHECK(s.targetFps(144) == 144);
        CHECK(s.targetFps(144, {MeterPerformance::Low}) == 30);
        CHECK(s.targetFps(144, {MeterPerformance::Medium}) == 60);
        CHECK(s.targetFps(144, {MeterPerformance::VeryHigh}) == 288);
        CHECK(s.targetFps(144, {MeterPerformance::Ultra}) == 1000);
        CHECK(s.targetFps(144, MeterPerformance::fromLegacy(83)) == 83);
        s.frameRate = 0;
        CHECK(s.targetFps(143.99) == 143.99 && s.targetFps(0) == 60);
        s.frameRate = 137;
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
    restored.save();

    Settings browser;
    CHECK(browser.favorites == reordered);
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
}
