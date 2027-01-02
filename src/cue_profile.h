#pragma once
#include "voice/cue_processor.h"
#include <QJsonArray>
#include <QJsonObject>
namespace cues {
inline QJsonObject encode(const Settings &s) {
    QJsonArray db;
    for (int v : s.db)
        db.append(v);
    return {{"enabled", s.enabled},
            {"model", int(s.model)},
            {"background", int(s.background)},
            {"strong", s.strong},
            {"overlap", int(s.overlap)},
            {"buffered", s.buffered},
            {"selected", int(s.selected)},
            {"db", db}};
}
inline Settings decode(const QJsonObject &p) {
    Settings s;
    s.enabled = p["enabled"].toBool();
    s.strong = p["strong"].toBool();
    s.buffered = p["buffered"].toBool();
    auto field = [&](const char *name, int max, int fallback = 0) {
        int v = p[name].toInt(-1);
        return v >= 0 && v <= max ? v : fallback;
    };
    s.model = Model(field("model", int(Model::Fp16)));
    s.background = Filter(field("background", 2, 1));
    s.overlap = Overlap(field("overlap", 2));
    s.selected = field("selected", (1 << Count) - 1, s.selected);
    auto db = p["db"].toArray();
    for (int i = 0; i < Count; ++i) {
        int v = db.at(i).toInt(1);
        if (v >= Settings::Mute && v <= 0)
            s.db[i] = v;
    }
    return s;
}
} // namespace cues
