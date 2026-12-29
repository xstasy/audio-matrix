#pragma once
#include "visual_audio.h"
#include "meter_performance.h"
#include "visual_catalog.h"
#include <QMap>
#include <QSet>
#include <QSettings>
#include <QStringList>

namespace Viz {
enum class TrackStyle { Off, StaticCover, Flying, FlyingCover };

class ShuffleBag {
  public:
    int next(const QStringList &favorites, int currentIndex);
    void reset() { played.clear(); }

  private:
    QSet<int> played;
};

struct Mix {
    QStringList ids{"bus_aux"};
    QMap<QString, float> trim;
    LevelMode mode = LevelMode::Follow;
    QJsonObject save() const;
    static Mix restore(const QJsonObject &);
};

struct TerrainBookmark {
    int seed = 0;
    int landscape = 0;
    float relief = 1.f;
    bool matches(const Look &look) const;
};

class Settings {
  public:
    Settings();
    void select(int index);
    int index() const { return selected; }
    const Visual &visual() const { return catalog().at(selected); }
    Look look;
    QMap<QString, Look> personal;
    bool newTerrainOnOpen = false;
    void generateTerrain();
    const QMap<QString, TerrainBookmark> &terrainBookmarks() const { return bookmarks; }
    bool saveTerrainBookmark(const QString &name);
    bool recallTerrainBookmark(const QString &name);
    bool removeTerrainBookmark(const QString &name);
    bool customMix() const { return own; }
    void setCustomMix(bool active);
    Mix &mix() { return own ? local : global; }
    bool libraryPinned = false, settingsPinned = false;
    TrackStyle trackStyle = TrackStyle::FlyingCover;
    void setTrackStyle(TrackStyle style);
    void toggleTracks();
    QStringList favorites;
    void toggleFavorite(const QString &name);
    void moveFavorite(const QStringList &visible, int from, int to);
    static constexpr int minShuffleInterval = 5, maxShuffleInterval = 3600;
    static constexpr int minShuffleTransitionMs = 1000, maxShuffleTransitionMs = 15000;
    bool shuffle = false;
    int shuffleInterval = 30;
    int shuffleTransitionMs = 5000;
    static constexpr int minFps = 10, maxFps = 1000;
    static constexpr int followSettings = -1, followDisplay = 0;
    int frameRate = followSettings;
    int spectrumBands = 512;
    double targetFps(double display, MeterPerformance performance = {}) const;
    void save();

  private:
    QSettings store{"LocalAudio", "Visualizer"};
    QMap<QString, TerrainBookmark> bookmarks;
    Mix local, global;
    QMap<QString, Mix> overrides;
    TrackStyle lastTrackStyle = TrackStyle::FlyingCover;
    bool own = false;
    int selected = -1;
};
} // namespace Viz
