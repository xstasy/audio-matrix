#pragma once

#include <QSettings>

class FilterSettings {
  public:
    QVariant value(const QString &node, const QString &key, const QVariant &fallback = {}) const;
    void setValue(const QString &node, const QString &key, const QVariant &value);
    bool sync();
    bool routeMuted(const QString &node) const;
    bool apply(const QString &node) const;
    void restore() const;

  private:
    QSettings settings{QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Mixer"};
};
