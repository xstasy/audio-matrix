#include "visual_catalog.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

namespace Viz {
namespace {
struct Category {
    const char *id, *name;
};
constexpr Category categories[] = {{"analytics", "Core Analytics"},
                                   {"wire", "Wire"},
                                   {"lines", "Lines"},
                                   {"particles", "Particles"},
                                   {"spheres", "Spheres"},
                                   {"organic", "Organic"},
                                   {"simulation", "Simulation"},
                                   {"creative", "Creative"},
                                   {"matrix", "Matrix LED"},
                                   {"text", "Text"},
                                   {"space", "Space"},
                                   {"time", "Date and Time"},
                                   {"backgrounds", "Backgrounds"},
                                   {"winamp", "Winamp Tribute"}};
float bounded(const QJsonValue &json, float initial, float min, float max) {
    const double x = json.toDouble(initial);
    return std::isfinite(x) ? std::clamp(float(x), min, max) : initial;
}

QList<Visual> load() {
    QList<Visual> visuals;
    for (auto category : categories) {
        const QString group = QString::fromLatin1(category.id);
        QFile file(":/visuals/" + group + ".json");
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const auto definitions = QJsonDocument::fromJson(file.readAll()).array();
        int index = 0;
        for (const auto &entry : definitions) {
            const auto obj = entry.toObject();
            Visual v;
            v.group = group;
            v.category = QString::fromLatin1(category.name);
            v.index = index++;
            v.name = obj["name"].toString();
#ifndef MATRIX_GOLD_RIVERS
            if (v.name == "Gold Rivers")
                continue;
#endif
            Look base;
            base.color = QColor(obj["color"].toString());
            if (v.name == "Gold Rivers") {
                base.second = QColor("#cf7044");
                base.third = QColor("#c8d8ea");
            }
            base.text = obj["text"].toString();
            const auto controls = obj["controls"].toArray();
            if (v.name.isEmpty() || !base.color.isValid() || controls.size() > maxControls)
                continue;
            for (const auto &c : controls) {
                const auto a = c.toArray();
                if (a.size() < 4)
                    continue;
                base.values[v.controls.size()] = float(a[3].toDouble());
                QStringList options;
                for (const auto &option : a.at(4).toArray())
                    options.append(option.toString());
                v.controls.append({a[0].toString(), float(a[1].toDouble()), float(a[2].toDouble()),
                                   float(a[3].toDouble()), options});
            }
            v.presetNames.append("Default");
            v.presets.append(base);
            const auto presets = obj["presets"].toArray();
            for (const auto &preset : presets) {
                const auto a = preset.toArray();
                if (a.size() < 3)
                    continue;
                v.presetNames.append(a[0].toString());
                v.presets.append(v.restore({{"color", a[1]}, {"values", a[2]}}));
                if (a.size() > 3 && a[3].isString())
                    v.presets.last().text = a[3].toString().left(120);
                if (group == "time" && a[0].toString() == "UTC 24h")
                    v.presets.last().zone = "UTC";
            }
            visuals.append(v);
        }
    }
    return visuals;
}
} // namespace

const QList<Visual> &catalog() {
    static const auto visuals = load();
    return visuals;
}
int findVisual(const QString &name) {
    const auto &all = catalog();
    for (int i = 0; i < all.size(); ++i)
        if (all[i].name == name)
            return i;
    return -1;
}

int Look::landscapeId() const {
    // Auto keeps the original winding channel at seed 42.
    return landscape ? landscape : 1 + (qRound(values[8]) + 2) % 4;
}

QVector4D Look::vortices() const {
    if (vortexOverride)
        return *vortexOverride;
    const int seed = qRound(values[8]);
    const int scene = landscapeId();
    if (seed == 42 && scene == 1)
        return {.34f, .515f, .64f, .34f}; // Original pair of carved pools.

    // Keep one current on either side of the fork. Match the river's
    // centerline in gold/river.glsl, independent of the camera and zoom.
    const float phase = (seed - 42) * 1.731f;
    const auto riverY = [phase, scene](float x) {
        if (scene == 2)
            return .51f - .34f * (x - .5f) + .065f * std::sin(x * 8.f + phase);
        if (scene == 4)
            return .49f + .105f * std::sin(x * 8.f + phase);
        return .53f - .85f * (x - .5f) - .042f * std::sin(18.85f * (x - .485f))
               + .045f * std::sin(phase) * std::sin(9.f * (x - .48f) + phase);
    };
    const float left = .319f + .069f * std::sin(1.31f * phase);
    const float right = .677f + .072f * std::sin(.71f * phase);
    return {left, riverY(left), right, riverY(right)};
}

QJsonObject Look::save() const {
    QJsonArray params, inputs, depths;
    for (int i = 0; i < maxControls; ++i) {
        params.append(values[i]);
        inputs.append(int(drivers[i]));
        depths.append(amounts[i]);
    }
    QJsonObject obj{{"values", params},
                    {"drivers", inputs},
                    {"amounts", depths},
                    {"color", color.name()},
                    {"text", text},
                    {"zone", zone},
                    {"speed", speed},
                    {"zoom", zoom},
                    {"brightness", brightness},
                    {"sensitivity", sensitivity}};
    if (second.isValid() && third.isValid()) {
        obj["second"] = second.name();
        obj["third"] = third.name();
        obj["marbling"] = marbling;
        obj["focusDistance"] = focusDistance;
        obj["aperture"] = aperture;
        obj["cameraTravel"] = cameraTravel;
        obj["landscape"] = landscape;
        obj["relief"] = relief;
        obj["musicReactions"] = musicReactions;
        obj["dropTrigger"] = int(dropTrigger);
        if (vortexOverride) {
            const auto &p = *vortexOverride;
            obj["vortices"] = QJsonArray{p.x(), p.y(), p.z(), p.w()};
        }
    }
    return obj;
}

Look Visual::style(int preset, const QString &message) const {
    auto selected = presets.at(preset);
    // Style presets should not overwrite a custom message. Some looks
    // deliberately supply content of their own, for example Clock Wall.
    if (!presets.first().text.isNull() && selected.text == presets.first().text)
        selected.text = message;
    return selected;
}

Look Visual::restore(const QJsonObject &obj) const {
    auto result = presets.first();
    const auto restoreColor = [&](const QString &key, QColor &color) {
        const QColor saved(obj[key].toString());
        if (saved.isValid())
            color = saved;
    };
    restoreColor("color", result.color);
    if (name == "Gold Rivers") {
        restoreColor("second", result.second);
        restoreColor("third", result.third);
        result.marbling = bounded(obj["marbling"], result.marbling, 0, 1);
        result.focusDistance = bounded(obj["focusDistance"], result.focusDistance, 0, 1);
        result.aperture = bounded(obj["aperture"], result.aperture, 0, 1);
        result.cameraTravel = bounded(obj["cameraTravel"], result.cameraTravel, 0, 1);
        const int landscape = obj["landscape"].toInt();
        if (landscape >= 0 && landscape <= 4)
            result.landscape = landscape;
        result.relief = bounded(obj["relief"], result.relief, 0, 1.5f);
        result.musicReactions = obj["musicReactions"].toBool(result.musicReactions);
        const int trigger = obj["dropTrigger"].toInt(int(result.dropTrigger));
        if (trigger >= int(Driver::None) && trigger <= int(Driver::Right))
            result.dropTrigger = Driver(trigger);
    }
    result.text = obj["text"].toString(result.text).left(120);
    result.zone = obj["zone"].toString().left(128);
    result.speed = bounded(obj["speed"], 1, 0, 3);
    result.zoom = bounded(obj["zoom"], 1, .3f, 3);
    result.brightness = bounded(obj["brightness"], 1, 0, 2);
    result.sensitivity = bounded(obj["sensitivity"], 1, 0, 4);
    const auto params = obj["values"].toArray();
    const auto inputs = obj["drivers"].toArray();
    const auto depths = obj["amounts"].toArray();
    for (int i = 0; i < controls.size(); ++i) {
        const auto &c = controls[i];
        result.values[i] = bounded(params.at(i), c.initial, c.min, c.max);
        const int driver = inputs.at(i).toInt();
        if (driver > 0 && driver <= int(Driver::Right))
            result.drivers[i] = Driver(driver);
        result.amounts[i] = bounded(depths.at(i), 0, -1, 1);
    }
    const auto positions = obj["vortices"].toArray();
    if (name == "Gold Rivers" && positions.size() == 4) {
        auto points = result.vortices();
        for (int i = 0; i < 4; ++i)
            points[i] = bounded(positions.at(i), points[i], 0, 1);
        result.vortexOverride = points;
    }
    return result;
}

float Look::driverValue(Driver source, const Frame &frame) const {
    const float signalsById[] = {0,          frame.level, frame.bass,  frame.mid,
                                 frame.high, frame.beat,  frame.peakL, frame.peakR};
    return std::clamp(signalsById[int(source)] * sensitivity, 0.f, 1.f);
}

float Visual::modulated(int i, const Look &look, const Frame &frame) const {
    const auto &c = controls.at(i);
    const float driver = look.driverValue(look.drivers[i], frame);
    return std::clamp(look.values[i] + (c.max - c.min) * look.amounts[i] * driver, c.min, c.max);
}
} // namespace Viz
