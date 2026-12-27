#pragma once

#include "../layout.h"
#include <QRegularExpression>
#include <QSettings>

namespace OutputIcons {
inline const QStringList &choices() {
    static const auto names = [] {
        QStringList result{"Auto", "Headphones", "Speakers", "Stream"};
        for (const auto &name : MatrixLayout::icons())
            if (!result.contains(name))
                result.append(name);
        return result;
    }();
    return names;
}

inline QString preference(const QSettings &settings, const QString &device) {
    const auto name = settings.value(device + "/outputIcon");
    if (name.isValid())
        return choices().contains(name.toString()) ? name.toString() : QStringLiteral("Auto");
    // The original numeric preference also determined spatial defaults. Keep it intact.
    switch (settings.value(device + "/icon").toInt()) {
    case 1: return QStringLiteral("Headphones");
    case 2: return QStringLiteral("Speakers");
    default: return QStringLiteral("Auto");
    }
}

inline QString resolve(const QString &device, const QString &choice) {
    if (choice != "Auto")
        return choice;
    if (device == "bus_stream")
        return QStringLiteral("Stream");
    static const QRegularExpression headphones("maxwell|headphone|headset|arctis|gamebuds",
                                              QRegularExpression::CaseInsensitiveOption);
    return device.contains(headphones) ? QStringLiteral("Headphones") : QStringLiteral("Speakers");
}
} // namespace OutputIcons
