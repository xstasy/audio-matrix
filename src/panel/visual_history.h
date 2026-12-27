#pragma once
#include <QDateTime>
#include <QImage>
#include <array>
#include <cstring>

namespace Viz {
// Kept with the session, so switching windows doesn't clear the display.
struct History {
    QImage image;
    qint64 lastTick = -1;
    void clear() {
        image = {};
        lastTick = -1;
    }
    int advance(QSize size, qint64 tick, int extent) {
        if (image.size() != size || tick < lastTick) {
            image = QImage(size, QImage::Format_RGBA8888_Premultiplied);
            image.fill(Qt::transparent);
            lastTick = tick - 1;
        }
        const int count = int(qMin<qint64>(extent, tick - lastTick));
        lastTick = tick;
        return count;
    }
    void timeline(float level, float seconds, qint64 ms) {
        const int count = advance({512, 1}, qint64(ms * .512 / seconds), 512);
        if (!count)
            return;
        auto *p = image.bits();
        std::memmove(p, p + count * 4, (512 - count) * 4);
        std::memset(p + (512 - count) * 4, qRound(level * 255), count * 4);
    }
    void spectrum(const std::array<float, 256> &bins, qint64 ms) {
        const int count = advance({256, 128}, ms * 30 / 1000, 128);
        if (!count)
            return;
        auto *p = image.bits();
        const int stride = image.bytesPerLine();
        std::memmove(p + count * stride, p, (128 - count) * stride);
        for (int i = 0; i < 256; ++i)
            std::memset(p + 4 * i, qRound(bins[i] * 255), 4);
        for (int row = 1; row < count; ++row)
            std::memcpy(p + stride * row, p, stride);
    }
};

inline QString expandClockTokens(QString text, const QDateTime &now) {
    return text.replace("{TIME}", now.toString("HH:mm:ss"))
        .replace("{DATE}", now.toString("yyyy-MM-dd"))
        .replace("{WEEKDAY}", now.toString("dddd"));
}
} // namespace Viz
