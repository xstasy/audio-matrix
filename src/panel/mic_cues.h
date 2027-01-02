#pragma once
#include "../voice/cue_control.h"
#include "../cue_profile.h"
#include "filter_settings.h"
#include <QJsonDocument>
namespace cues {
inline Settings restoreMic(const FilterSettings &store) {
    const auto json = store.value("voice_in", "cues/config").toByteArray();
    Settings s = decode(QJsonDocument::fromJson(json).object());
    if (auto c = control())
        c->publish(s);
    return s;
}
inline void saveMic(FilterSettings &store, const Settings &s) {
    store.setValue("voice_in", "cues/config", QJsonDocument(encode(s)).toJson(QJsonDocument::Compact));
    store.sync();
    if (auto c = control())
        c->publish(s);
}
} // namespace cues
