#include "output_devices.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QStandardPaths>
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

QJsonObject OutputDeviceClient::formats(const QString &device) const {
    QProcess process;
    process.start(helperPath(), {"formats", "info", device});
    if (!process.waitForFinished(4000) || process.exitCode()) return {};
    return QJsonDocument::fromJson(process.readAllStandardOutput()).object();
}

QJsonObject OutputDeviceClient::status() const {
    QFile file(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/audio-matrix-formats.json");
    if (!file.open(QIODevice::ReadOnly) || QFileInfo(file).lastModified().secsTo(QDateTime::currentDateTime()) > 8)
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString OutputDeviceClient::configure(const QStringList &arguments) const {
    QProcess process;
    process.start(helperPath(), QStringList{"formats"} + arguments);
    if (!process.waitForFinished(6000)) return "The output service did not respond.";
    if (process.exitStatus() == QProcess::NormalExit && !process.exitCode()) return {};
    const auto message = QString::fromUtf8(process.readAllStandardError()).trimmed();
    return message.isEmpty() ? "Could not change playback settings." : message;
}
