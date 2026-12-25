#pragma once

#include <QMap>
#include <QStringList>
#include <optional>

struct OutputDevices {
    QStringList selected;
    QMap<QString, QString> choices;
};

class OutputDeviceClient {
  public:
    std::optional<OutputDevices> list() const;
    bool select(int slot, const QString &device) const;
};
