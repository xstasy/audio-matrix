#pragma once

#include "../participant_profile.h"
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
} // namespace ParticipantStatus
