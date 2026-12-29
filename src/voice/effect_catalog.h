#pragma once

#include "ladspa_abi.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QLibrary>
#include <lilv/lilv.h>
#include <memory>
#include <vector>

namespace Effects {
constexpr unsigned Rate = 48000, MaxPorts = 4096, AtomBytes = 131072;

struct Port {
    enum Kind { Audio, Control, Sequence, Unused };
    Kind kind = Unused;
    bool input = false;
    QString symbol, name;
    float minimum = 0, maximum = 1, initial = 0;
    bool toggle = false, integer = false, logarithmic = false;
    QJsonArray choices;
    float value(const QJsonObject &params) const;
};

struct Description {
    QString id, name, format;
    QString uiUri, uiFile, uiBundle;
    std::vector<Port> ports;
    unsigned channels = 0;
    const LilvPlugin *lv2 = nullptr;
    std::shared_ptr<QLibrary> library;
    const ladspa::Descriptor *ladspa = nullptr;
    QJsonObject json() const;
};

Description lookup(const QString &id);
QJsonArray scan();
QJsonArray scanLadspa(const QString &path);
} // namespace Effects
