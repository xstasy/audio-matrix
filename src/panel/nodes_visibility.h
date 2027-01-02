#pragma once

#include <QSettings>
#include <QStringList>

namespace Nodes {
inline bool applicationsGrouped() {
    return QSettings("LocalAudio", "Nodes").value("GroupApplications", true).toBool();
}

inline void setApplicationsGrouped(bool grouped) {
    QSettings("LocalAudio", "Nodes").setValue("GroupApplications", grouped);
}

inline bool participantsGrouped() {
    return QSettings("LocalAudio", "Nodes").value("GroupParticipants", true).toBool();
}

inline void setParticipantsGrouped(bool grouped) {
    QSettings("LocalAudio", "Nodes").setValue("GroupParticipants", grouped);
}

inline QStringList hiddenNodes() {
    return QSettings("LocalAudio", "Nodes").value("Hidden").toStringList();
}

inline void hideNode(const QString &key) {
    auto keys = hiddenNodes();
    if (!key.isEmpty() && !keys.contains(key)) {
        keys.append(key);
        QSettings("LocalAudio", "Nodes").setValue("Hidden", keys);
    }
}

inline void resetHiddenNodes() {
    QSettings("LocalAudio", "Nodes").remove("Hidden");
}
} // namespace Nodes
