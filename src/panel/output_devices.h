#pragma once

#include <QMap>
#include <QJsonObject>
#include <QStringList>
#include <optional>

struct OutputDevices {
    QStringList selected;
    QMap<QString, QString> choices;
};

class OutputDeviceClient {
  public:
    std::optional<OutputDevices> list() const;
    QJsonObject formats(const QString &device) const;
    QJsonObject status() const;
    QString configure(const QStringList &arguments) const;
    bool select(int slot, const QString &device) const;
};
