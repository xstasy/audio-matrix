#pragma once

#include "nodes.h"
#include <QJsonObject>

namespace Matrix {
bool patchHelper(const QJsonObject &props);
struct PublishedBus {
    quint32 id, inputs, monitors;
};
void checkNewBusPorts(const QHash<QString, PublishedBus> &buses);
enum class PatchState { Complete, NeedsLinks, NeedsPorts, WaitingForIdle };
PatchState patchState(const QJsonArray &objects, qint64 source, qint64 target, const QString &media);
bool cleanPatchConverters(const QJsonArray &objects);
} // namespace Matrix
