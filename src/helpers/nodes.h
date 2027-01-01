#pragma once

#include <QHash>
#include <QJsonArray>
#include <QSet>
#include <QStringList>
#include <chrono>
#include <functional>
#include <optional>

namespace Matrix {
using NodePair = QPair<qint64, qint64>;
using NodePairs = QSet<NodePair>;

struct SavedRoutePolicy {
    using Clock = std::chrono::steady_clock;
    struct Failure {
        int attempt = 0;
        std::optional<Clock::time_point> due;
        QString message;
    };
    QSet<QString> seen, ambiguous;
    QHash<QString, Clock::time_point> lastRemove;
    QHash<QString, Failure> failures;
    std::optional<Clock::time_point> retryAt;
    QString lastWarning;
};

using BeforeReconcile = std::function<void(const QJsonArray &, const NodePairs &)>;
void synchronizeRoutes(SavedRoutePolicy &policy, const BeforeReconcile &beforeReconcile = {});
void recoverVoiceRecorders(SavedRoutePolicy &policy, const QJsonArray &objects);
int watchNodes(const QStringList &args);
// The graph transaction holds Nodes.lock until the returned undo has expired.
std::function<void()> transferBus(const QString &oldName, const QString &newName);
NodePairs connections(const QJsonArray &objects, NodePairs *unconfirmed = nullptr);
QJsonArray editLinks(const QJsonArray &objects, qint64 source, qint64 target = 0,
                     qint64 old = 0, const QString &media = QStringLiteral("audio"), bool *createdLinks = nullptr);
} // namespace Matrix
