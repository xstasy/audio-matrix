#pragma once
#include "../eq_presets.h"
#include "filter_settings.h"

namespace eq {
inline QString node(int i) {
    return i == 12 ? "voice_in"
                   : "bus_" + QStringList{"game", "chat", "media", "aux"}[i / 3] + "_" +
                         QStringList{"maxwell", "spdif", "stream"}[i % 3] + "_in";
}
inline Curve readCurve(FilterSettings &s, const QString &key) {
    Curve c = flat();
    auto get = [&](QString k, double d) { return s.value(key, "eq/" + k, d).toDouble(); };
    c.count = std::clamp(int(get("count", c.count)), 1, N);
    c.db = std::clamp(get("db", s.value(key, "preamp", 0).toDouble()), -24., 12.);
    c.bypass = get("off", 0);
    for (int i = 0; i < c.count; i++) {
        auto p = QString::number(i) + "/";
        auto &b = c.b[i];
        const double legacyGain = s.value(key, QString("b%1_Gain").arg(i), 0).toDouble();
        b.hz = std::clamp(get(p + "hz", b.hz), 20., 20000.);
        b.q = std::clamp(get(p + "q", b.q), .1, 12.);
        b.type = std::clamp(int(get(p + "type", b.type)), Peak, LowCut);
        b.gain = b.type == LowCut ? 0 : std::clamp(get(p + "gain", legacyGain), -12., 12.);
    }
    return c;
}
inline void writeCurve(FilterSettings &s, const QString &key, const Curve &c) {
    auto put = [&](QString k, double v) { s.setValue(key, "eq/" + k, v); };
    put("count", c.count);
    put("db", c.db);
    put("off", c.bypass);
    for (int i = 0; i < c.count; i++) {
        const auto &b = c.b[i];
        const auto p = QString::number(i) + "/";
        put(p + "hz", b.hz);
        put(p + "gain", b.gain);
        put(p + "q", b.q);
        put(p + "type", b.type);
    }
}
inline Curve load(FilterSettings &s, int id) {
    return readCurve(s, node(id));
}
inline void writeSettings(FilterSettings &s, int id, const Curve &c) {
    writeCurve(s, node(id), c);
}

// Names and preset curves live below a separate group. Only direct control
// keys of live nodes may be forwarded to PipeWire by FilterSettings::apply.
class Presets {
    FilterSettings &settings;
    const bool mic;
    const QString group;
    QString key(const QString &name) const { return group + "/" + QString::fromLatin1(name.toUtf8().toHex()); }
    QStringList personal() const { return settings.value(group, "names").toStringList(); }

  public:
    Presets(FilterSettings &s, bool microphone)
        : settings(s), mic(microphone), group(mic ? "eqPresets/mic" : "eqPresets/playback") {}
    QStringList names() const {
        QStringList names{"Flat"};
        if (mic)
            names << "Recommended" << "Walkie Talkie";
        return names + personal();
    }
    bool isPersonal(const QString &name) const { return personal().contains(name); }
    Curve get(const QString &name) const {
        if (mic && name == "Recommended")
            return recommended();
        if (mic && name == "Walkie Talkie")
            return walkieTalkie();
        return isPersonal(name) ? readCurve(settings, key(name)) : flat();
    }
    bool available(const QString &name) const {
        const QStringList reserved{"Flat", "Recommended", "Walkie Talkie", "Custom"};
        return !name.isEmpty() && name.size() <= 64 && name == name.trimmed() &&
               !reserved.contains(name, Qt::CaseInsensitive) && !personal().contains(name, Qt::CaseInsensitive);
    }
    bool store(const QString &name, Curve curve, bool update) {
        auto names = personal();
        if (update ? !isPersonal(name) : !available(name))
            return false;
        if (!update) {
            names.append(name);
            settings.setValue(group, "names", names);
        }
        curve.bypass = 0;
        writeCurve(settings, key(name), curve);
        return settings.sync();
    }
};
} // namespace eq
