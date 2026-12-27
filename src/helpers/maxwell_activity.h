#pragma once

#include <QJsonArray>

namespace Maxwell {
// A single, complete pw-dump snapshot taken immediately before recovery.
bool safeToReset(const QJsonArray &graph);
}
