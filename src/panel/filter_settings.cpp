#include "filter_settings.h"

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
    const bool defaultMuted = node == "bus_chat_stream_in" || node == "bus_aux_stream_in";
    return value(node, "routeMuted", defaultMuted).toBool();
}

bool FilterSettings::apply(const QString &node) const {
    QStringList params;
    if (node.startsWith("bus_")) {
        const double db = std::clamp(value(node, "preamp", 0).toDouble(), -24., 12.);
        const double gain = routeMuted(node) ? 0. : std::pow(10., db / 20.);
        params << "\"pre:Mult\"" << QString::number(gain, 'f', 7);
    }

    // Read the same immediate keys as the original QSettings group.
    const QString prefix = node + '/';
    for (const QString &path : settings.allKeys()) {
        if (!path.startsWith(prefix))
            continue;
        QString key = path.mid(prefix.size());
        if (key.contains('/') || key == "preamp" || key == "routeMuted")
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
    for (const QString &node : settings.childGroups())
        apply(node);
    for (const QString &channel : QStringList{"game", "chat", "media", "aux"})
        apply("bus_" + channel + "_stream_in");
}
