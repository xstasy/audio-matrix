#pragma once

#include "update_package.h"

class QLockFile;

namespace Updates {
// The original process keeps the single-instance lock until the replacement can start.
bool install(const Installation &update, QLockFile &lock);
bool confirmStartup(const QString &socket, const QString &version);
}
