#include "output_devices.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QVariant>

namespace {
QString helperPath() { return QCoreApplication::applicationDirPath() + "/audio-matrix-helper"; }
} // namespace

std::optional<OutputDevices> OutputDeviceClient::list() const {
    QProcess process;
    process.start(helperPath(), {"outputs"});
    if (!process.waitForFinished(4000) || process.exitStatus() != QProcess::NormalExit ||
        process.exitCode() != 0)
        return std::nullopt;

    const auto data = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    OutputDevices output;
    output.selected = data["selected"].toVariant().toStringList();
    if (output.selected.size() != 2)
        return std::nullopt;

    const auto devices = data["devices"].toObject();
    for (auto item = devices.begin(); item != devices.end(); ++item)
        output.choices.insert(item.key(), item.value().toString());
    return output;
}

bool OutputDeviceClient::select(int slot, const QString &device) const {
    QProcess process;
    process.start(helperPath(), {"outputs", QString::number(slot), device});
    return process.waitForFinished(-1) && process.exitStatus() == QProcess::NormalExit &&
           process.exitCode() == 0;
}
