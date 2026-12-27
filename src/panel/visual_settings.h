#pragma once
#include "visual_audio.h"
#include "visual_catalog.h"
#include <QMap>
#include <QSettings>
#include <QStringList>

namespace Viz {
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
    void save();

  private:
    QSettings store{"LocalAudio", "Visualizer"};
    Mix local, global;
    QMap<QString, Mix> overrides;
    bool own = false;
    int selected = -1;
};
} // namespace Viz
