#pragma once

#include "nodes.h"
#include <QJsonObject>

namespace Matrix {
bool patchHelper(const QJsonObject &props);
bool patchComplete(const QJsonArray &objects, qint64 source, qint64 target, const QString &media);
bool cleanPatchConverters(const QJsonArray &objects);
} // namespace Matrix
