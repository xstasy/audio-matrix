#pragma once

#include <QJsonArray>
#include <QRegularExpression>
#include <QStringList>
#include <chrono>

namespace Matrix {

inline const QStringList OutputChannels{QStringLiteral("game"), QStringLiteral("chat"),
                                       QStringLiteral("media"), QStringLiteral("aux")};
inline const QStringList OutputSlotTags{QStringLiteral("maxwell"), QStringLiteral("spdif")};
inline const QString DisconnectedMic = QStringLiteral("matrix_voice_disconnected");

QStringList outputTargets(const QString &config);
QString replaceOutputTargets(const QString &config, const QStringList &targets);
QRegularExpressionMatch microphoneTarget(const QString &config);
bool isHardwareOutput(const QString &name);
bool isHardwareInput(const QString &name);

int outputCommand(const QStringList &args);
int microphoneCommand(const QStringList &args);
int defaultsCommand(const QStringList &args);

QString selectedMicrophone();
void switchMicrophone(const QString &name, bool reload = false);
void disconnectMicrophone();
enum class MicRecovery { WaitForEvent, Retry };
struct MicRecoveryTrace {
    explicit MicRecoveryTrace(const QString &event) : trigger(event) {}
    QString trigger;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    int attempts = 0;
    QString lastWait;
    QString move = QStringLiteral("none");
    void report(const QString &message) const;
    MicRecovery retry(const QString &reason);
};
MicRecovery recoverMicrophone(MicRecoveryTrace &trace, const QJsonArray &snapshot = {});
void restoreStreamBus();

// Nodes holds the microphone lock across its complete cable-edit transaction.
void switchMicrophoneUnlocked(const QString &name, bool reload = false);
void disconnectMicrophoneUnlocked();

} // namespace Matrix
