#pragma once

#include <QSettings>

class FilterSettings {
  public:
    QVariant value(const QString &node, const QString &key, const QVariant &fallback = {}) const;
    void setValue(const QString &node, const QString &key, const QVariant &value);
    bool sync();
    bool routeMuted(const QString &node) const;
    bool apply(const QString &node) const;
    bool crossfade(const QString &left, const QString &right, int output, int position);
    void resetCrossfade();
    void restore() const;

  private:
    QString fadedRoute;
    double fadeGain = 1.;
    QSettings settings{QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Mixer"};
};
