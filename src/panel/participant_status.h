#pragma once

#include "../participant_profile.h"
#include <QSysInfo>
#include <csignal>

namespace ParticipantStatus {
inline QDir directory() {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return QDir(base + "/audio-matrix-participants");
}

// A service crash can leave a status record behind. Only show details of
// the current caller, even when a previous call used the same display name.
inline QJsonObject read(const QFileInfo &info) {
    const auto id = info.completeBaseName();
    if (ParticipantProfile::path(id).isEmpty() || info.isSymLink() || !info.isFile() || info.size() > 65536)
        return {};
    QFile file(info.filePath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto peer = QJsonDocument::fromJson(file.read(65536)).object();
    const int pid = peer["pid"].toInt();
    if (peer["id"] != id || pid < 1 || ::kill(pid, 0) != 0)
        return {};
    return peer;
}

// Check the active Electron profile, not the installed launcher or our
// always-running broker. The standard Fluxer build has no participant writer.
inline bool clientAvailable() {
    const auto config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const auto lock = QFileInfo(config + "/fluxer-audio-matrix/SingletonLock").symLinkTarget();
    const auto owner = QFileInfo(lock).fileName();
    const auto host = QSysInfo::machineHostName() + '-';
    if (owner.startsWith(host)) {
        const int pid = owner.mid(host.size()).toInt();
        if (pid > 0) {
            const auto exe = QFileInfo(QString("/proc/%1/exe").arg(pid)).symLinkTarget();
            if (!exe.isEmpty()) {
                const QFileInfo writer(QFileInfo(exe).dir(), "resources/fluxer-participant");
                if (writer.isFile() && writer.isExecutable())
                    return true;
            }
        }
    }
    // Portable or third-party clients may use a different profile directory.
    // A live v1 caller also proves participant support.
    for (const auto &info : directory().entryInfoList({"*.json"}, QDir::Files | QDir::NoSymLinks))
        if (!read(info).isEmpty())
            return true;
    return false;
}
} // namespace ParticipantStatus
