#pragma once

#include <QSettings>
#include <algorithm>
#include <cmath>

struct MeterPerformance {
    // Saved in LocalAudio/Display. Keep the numeric values stable.
    enum Level { Low, Medium, High, VeryHigh, Ultra };
    Level level = High;
    int fixedHz = 0;

    static MeterPerformance fromLegacy(int hz) {
        if (hz <= 0) return {};
        hz = std::clamp(hz, 30, 1000);
        if (hz == 30) return {Low};
        if (hz == 60) return {Medium};
        if (hz == 1000) return {Ultra};
        // Other fixed rates stay fixed until the slider moves.
        return {Medium, hz};
    }

    static MeterPerformance load(const QSettings &settings) {
        bool ok = false;
        const int preset = settings.value("meterPerformance").toInt(&ok);
        if (ok && preset >= Low && preset <= Ultra)
            return {Level(preset)};
        return fromLegacy(settings.value("meterRefreshHz").toInt());
    }

    void save(QSettings &settings) const {
        if (fixedHz) {
            settings.setValue("meterRefreshHz", fixedHz);
            settings.remove("meterPerformance");
        } else {
            settings.setValue("meterPerformance", int(level));
            settings.remove("meterRefreshHz");
        }
    }

    static double displayRate(double hz) {
        return std::isfinite(hz) && hz >= 1. ? hz : 60.;
    }

    double targetHz(double displayHz) const {
        if (fixedHz) return fixedHz;
        switch (level) {
        case Low: return 30.;
        case Medium: return 60.;
        case High: return displayRate(displayHz);
        case VeryHigh: return std::min(1000., 2. * displayRate(displayHz));
        case Ultra: return 1000.;
        }
        return displayRate(displayHz);
    }

    bool extraBass() const { return !fixedHz && level >= High; }
};
