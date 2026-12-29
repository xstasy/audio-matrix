#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QString>

namespace Matrix {
bool recoveryEnabled(const QString &key);
void setDiscordPlayerEnabled(bool enabled);

// Shared by setup and the persistent recovery helper. The three originals
// are Qt resources so recovery never depends on a mounted AppImage.
class DiscordA2 {
public:
    enum class Mode { Install, DeferredInstall, Inspect, Automatic, Manual };
    QString check(const QJsonArray &graph, Mode mode);

private:
    QString reconcile(const QJsonArray &graph, Mode mode);
    bool playerMissing_ = false;
    QElapsedTimer retry_;
};
}
