#include "filter_settings.h"
#include "../layout.h"

#include <QProcess>
#include <algorithm>
#include <cmath>

QVariant FilterSettings::value(const QString &node, const QString &key, const QVariant &fallback) const {
    return settings.value(node + '/' + key, fallback);
}

void FilterSettings::setValue(const QString &node, const QString &key, const QVariant &value) {
    settings.setValue(node + '/' + key, value);
}

bool FilterSettings::sync() {
    settings.sync();
    return settings.status() == QSettings::NoError;
}

bool FilterSettings::routeMuted(const QString &node) const {
    const bool defaultMuted = node.endsWith("_stream_in") && node != "bus_game_stream_in" && node != "bus_media_stream_in";
    return value(node, "routeMuted", defaultMuted).toBool();
}

void FilterSettings::resetCrossfade() {
    // If the faded route was retired, there is no control left to restore.
    const auto route = fadedRoute;
    fadedRoute.clear();
    fadeGain = 1.;
    if (route.isEmpty()) return;
    const auto layout = MatrixLayout::load();
    for (const auto &bus : layout.buses)
        for (int output : {0, 1})
            if (layout.enabled(output) && bus.send(output) == route) {
                apply(route);
                return;
            }
}

// Only the side opposite the thumb needs attenuation. Never persist it as a mute.
bool FilterSettings::crossfade(const QString &left, const QString &right, int output, int position) {
    const QString target = position == 0 ? QString{} :
        (position < 0 ? right : left) + (output ? "_spdif_in" : "_maxwell_in");
    const double gain = 1. - std::abs(std::clamp(position, -100, 100)) / 100.;
    if (target == fadedRoute && gain == fadeGain)
        return true;

    if (!fadedRoute.isEmpty() && target != fadedRoute) {
        const QString previous = fadedRoute;
        fadedRoute.clear();
        if (!apply(previous)) {
            fadedRoute = previous;
            return false;
        }
        fadeGain = 1.;
    }
    if (target.isEmpty())
        return true;

    fadedRoute = target;
    fadeGain = gain;
    if (apply(target))
        return true;
    // Keep track of the route so a reset can retry restoring it.
    fadeGain = 1.;
    return false;
}

bool FilterSettings::apply(const QString &node) const {
    QStringList params;
    if (node.startsWith("bus_")) {
        const double gain = routeMuted(node) ? 0. : (node == fadedRoute ? fadeGain : 1.);
        params << "\"pre:Mult\"" << QString::number(gain, 'f', 7);
    }

    // Read the same immediate keys as the original QSettings group.
    const QString prefix = node + '/';
    for (const QString &path : settings.allKeys()) {
        if (!path.startsWith(prefix))
            continue;
        QString key = path.mid(prefix.size());
        if (key.contains('/') || key.startsWith("b") || key == "preamp" || key == "routeMuted")
            continue;
        params << ('"' + key.replace('_', ':') + '"')
               << QString::number(settings.value(path).toDouble(), 'f', 7);
    }

    if (params.isEmpty())
        return true;

    QProcess process;
    process.start("pw-cli", {"set-param", node, "Props", "{ params = [ " + params.join(' ') + " ] }"});
    return process.waitForFinished(2000) && process.exitCode() == 0 &&
           process.readAllStandardError().isEmpty();
}

void FilterSettings::restore() const {
    const auto config = MatrixLayout::load();
    apply("voice_in");
    for (const auto &bus : config.buses)
        for (int slot = 0; slot < 3; ++slot)
            if (config.enabled(slot)) apply(bus.send(slot));
}
