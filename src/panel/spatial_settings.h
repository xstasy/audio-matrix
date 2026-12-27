#pragma once
#include "../eq.h"
#include "filter_settings.h"
#include <QFile>
#include <QStringList>
#include <array>
#include <mysofa.h>
#include <utility>
#include <vector>

namespace spatial {
struct Head {
    int length = 0, error = 0;
    MYSOFA_EASY *data = mysofa_open(
        QFile::encodeName(qEnvironmentVariable("AUDIO_MATRIX_SOFA",
            QStringLiteral("/usr/share/libmysofa/MIT_KEMAR_normal_pinna.sofa"))).constData(),
        48000, &length, &error);
    ~Head() {
        if (data)
            mysofa_close(data);
    }
};
inline Head &head() {
    static Head h;
    return h;
}
inline const QStringList names = {"Front left", "Front right", "Center",    "Subwoofer",
                                  "Rear left",  "Rear right",  "Side left", "Side right"};
inline const QStringList labels = {"FL", "FR", "C", "LFE", "RL", "RR", "SL", "SR"};
struct Position {
    int angle, distance;
};
using Layout = std::array<Position, 8>;
inline Layout defaults(int angle = 35, int radius = 65) {
    return {{{-angle, radius},
             {angle, radius},
             {0, radius},
             {180, radius},
             {-145, radius},
             {145, radius},
             {-90, radius},
             {90, radius}}};
}
inline int pairIndex(int i) { return i < 2 ? 0 : i < 4 ? -1 : i < 6 ? 1 : 2; }
inline std::pair<int, int> angleRange(int i) {
    constexpr std::pair<int, int> limits[] = {{-52, -26},   {26, 52},   {0, 0},      {180, 180},
                                              {-154, -128}, {128, 154}, {-101, -79}, {79, 101}};
    return limits[i];
}
struct Settings {
    bool enabled = false, speaker = false;
    int tuning = 50;
    Layout layout = defaults();
    int distance = layout[0].distance;
    std::array<int, 8> offsets{};
    std::array<bool, 3> linked{true, true, true};
    bool fullUpmix = false;

    bool isLinked(int i) const {
        int pair = pairIndex(i);
        return pair >= 0 && linked[pair];
    }
    void setDistance(int overall) {
        distance = std::clamp(overall, 0, 100);
        for (int i = 0; i < 8; ++i)
            layout[i].distance = std::clamp(distance + offsets[i], 0, 100);
    }
    void mirror(int i) {
        if (isLinked(i)) {
            offsets[i ^ 1] = offsets[i];
            layout[i ^ 1] = {-layout[i].angle, layout[i].distance};
        }
    }
    void setLinked(int i, bool link) {
        const int pair = pairIndex(i);
        if (pair < 0)
            return;
        linked[pair] = link;
        mirror(i);
    }
    void setPosition(int i, int angle, int radius) {
        const auto range = angleRange(i);
        layout[i].angle = std::clamp(angle, range.first, range.second);
        radius = std::clamp(radius, 0, 100);
        // An angle-only edit at the travel limit must retain the hidden offset.
        if (layout[i].distance != radius) {
            offsets[i] = radius - distance;
            layout[i].distance = radius;
        }
        mirror(i);
    }
    void reset() { *this = Settings{enabled, speaker}; }
};
inline Settings readSettings(FilterSettings &s, const QString &key, int id) {
    auto get = [&](QString name, int fallback) {
        bool ok = false;
        int value = s.value(key, "spatial/" + name, fallback).toInt(&ok);
        return ok ? value : fallback;
    };
    Settings v;
    v.enabled = get("enabled", 0) != 0;
    v.speaker = get("speaker", id % 3 != 0) != 0;
    v.fullUpmix = get("fullUpmix", 0) != 0;
    v.tuning = std::clamp(get("tuning", 50), 0, 100);
    v.setDistance(get("distance", get("FL/distance", 65)));
    // Pre-editor configurations can contain stale per-channel values.
    if (get("layoutVersion", 0) == 1) {
        for (int i = 0; i < 8; ++i) {
            const auto range = angleRange(i);
            v.layout[i].angle =
                std::clamp(get(labels[i] + "/angle", v.layout[i].angle), range.first, range.second);
            v.offsets[i] = std::clamp(get(labels[i] + "/offset", 0), -100, 100);
        }
        v.setDistance(v.distance);
        for (int i : {0, 4, 6})
            v.setLinked(i, get(labels[i] + "/linked", 1) != 0);
    }
    return v;
}
inline void writeSettings(FilterSettings &s, const QString &key, const Settings &v) {
    auto put = [&](const QString &name, int value) { s.setValue(key, "spatial/" + name, value); };
    put("enabled", v.enabled);
    put("speaker", v.speaker);
    put("fullUpmix", v.fullUpmix);
    put("tuning", v.tuning);
    put("distance", v.distance);
    for (int i = 0; i < 8; ++i) {
        put(labels[i] + "/angle", v.layout[i].angle);
        put(labels[i] + "/offset", v.offsets[i]);
    }
    for (int i : {0, 4, 6})
        put(labels[i] + "/linked", v.isLinked(i));
    put("layoutVersion", 1);
}
} // namespace spatial

#include "spatial_kernel.h"

namespace spatial {
inline Kernel send(int id, const Settings &v) {
    auto k = makeKernel(v);
    if (auto b = eq::shared(); b && id >= 0 && id < eq::PlaybackRoutes) {
        auto &slot = b->spatialSlots[id];
        unsigned seq = eq::read(slot.seq);
        __atomic_store_n(&slot.seq, seq | 1u, __ATOMIC_SEQ_CST);
        slot.kernel = k;
        __atomic_store_n(&slot.seq, (seq | 1u) + 1, __ATOMIC_RELEASE);
    }
    return k;
}
inline std::array<float, 8> takePeaks(int id) {
    if (auto b = eq::shared(); b && id >= 0 && id < eq::PlaybackRoutes)
        return b->spatialMeters[id].take();
    return {};
}
} // namespace spatial
