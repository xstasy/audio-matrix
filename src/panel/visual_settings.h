#pragma once
#include "visual_audio.h"
#include "meter_performance.h"
#include "visual_catalog.h"
#include <QMap>
#include <QSettings>
#include <QStringList>

namespace Viz {
enum class TrackStyle { Off, StaticCover, Flying, FlyingCover };

struct Mix {
    QStringList ids{"bus_aux"};
    QMap<QString, float> trim;
    LevelMode mode = LevelMode::Follow;
    QJsonObject save() const;
    static Mix restore(const QJsonObject &);
};

class Settings {
  public:
    Settings();
    void select(int index);
    int index() const { return selected; }
    const Visual &visual() const { return catalog().at(selected); }
    Look look;
    QMap<QString, Look> personal;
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
    static constexpr int minFps = 10, maxFps = 1000;
    static constexpr int followSettings = -1, followDisplay = 0;
    int frameRate = followSettings;
    int spectrumBands = 512;
    double targetFps(double display, MeterPerformance performance = {}) const;
    void save();

  private:
    QSettings store{"LocalAudio", "Visualizer"};
    Mix local, global;
    QMap<QString, Mix> overrides;
    TrackStyle lastTrackStyle = TrackStyle::FlyingCover;
    bool own = false;
    int selected = -1;
};
} // namespace Viz
