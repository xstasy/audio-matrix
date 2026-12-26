#pragma once

#include <QSettings>
#include <QStringList>

namespace Nodes {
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
