#pragma once
#include "visual_frame.h"

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVector4D>
#include <array>
#include <optional>

namespace Viz {
constexpr int maxControls = 16;
enum class Driver { None, Level, Bass, Mid, High, Beat, Left, Right };
struct Control {
    QString name;
    float min, max, initial;
    QStringList options;
};
struct Look {
    QColor color;
    QColor second, third; // Extra liquid paints, invalid for single-color visuals.
    float marbling = .78f;
    float focusDistance = .78f, aperture = .58f, cameraTravel = .36f;
    int landscape = 0;
    float relief = 1;
    bool musicReactions = true;
    Driver dropTrigger = Driver::Beat;
    int landscapeId() const;
    std::optional<QVector4D> vortexOverride;
    QVector4D vortices() const;
    QString text;
    QString zone;
    float speed = 1, zoom = 1, brightness = 1, sensitivity = 1;
    std::array<float, maxControls> values{}, amounts{};
    std::array<Driver, maxControls> drivers{};
    float driverValue(Driver source, const Frame &) const;
    QJsonObject save() const;
};
struct Visual {
    QString name, category, group;
    int index = 0;
    QList<Control> controls;
    QStringList presetNames;
    QList<Look> presets;
    Look style(int preset, const QString &message) const;
    Look restore(const QJsonObject &) const;
    float modulated(int control, const Look &, const Frame &) const;
};
const QList<Visual> &catalog();
int findVisual(const QString &name);
} // namespace Viz
