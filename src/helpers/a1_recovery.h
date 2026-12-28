#pragma once

#include <QString>

namespace Matrix {
class A1Recovery {
public:
    explicit A1Recovery(const QString &asound = "/proc/asound") : asound_(asound) {}

    // Both times are CLOCK_MONOTONIC. A zero delay ends recovery for this login.
    int poll(qint64 loginMs, qint64 nowMs);

private:
    QString asound_;
};
} // namespace Matrix
