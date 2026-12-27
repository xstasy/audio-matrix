#pragma once
#include <QDateTime>
#include <QImage>
#include <QMap>
#include <array>
#include <cstring>
#include <cmath>

namespace Viz {
// Kept with the session, so switching windows doesn't clear the display.
struct History {
    struct Peak {
        qint64 since = 0;
        float amplitude = 0;
        float held(float value, float holdMs, float decayDb, qint64 now) {
            const auto age = now - since;
            const float previous = amplitude * std::pow(10.f, -qMax(0.f, float(age) - holdMs) * decayDb / 20000.f);
            if (age < 0 || value >= previous) {
                amplitude = value;
                since = now;
                return value;
            }
            return previous;
        }
    };
    Peak left, right;
    QMap<int, QString> sources;
    void track(const QMap<int, QString> &current) {
        if (current == sources)
            return;
        sources = current;
        discard();
    }
    void resetMeter(int index) {
        if (sources.contains(index))
            discard();
    }
    void discard() {
        left = {};
        right = {};
        clear();
    }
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
    void timeline(float level, float leftPeak, float rightPeak, float seconds, qint64 ms) {
        const int count = advance({512, 1}, qint64(ms * .512 / seconds), 512);
        if (!count)
            return;
        auto *p = image.bits();
        std::memmove(p, p + count * 4, (512 - count) * 4);
        for (int i = (512 - count) * 4; i < 512 * 4; i += 4) {
            p[i] = qRound(leftPeak * 255);
            p[i + 1] = qRound(rightPeak * 255);
            p[i + 2] = qRound(level * 255);
            p[i + 3] = 255;
        }
    }
    // RG holds separate channels. Spectrum rows store the larger
    // magnitude in alpha, waveform rows store signed amplitudes around 128.
    using Bin = std::array<float, 3>;
    void push(const std::array<Bin, 256> &bins, qint64 ms, bool wave = false) {
        const int height = wave ? 8 : 128;
        const int count = advance({256, height}, ms * (wave ? 60 : 30) / 1000, height);
        if (!count)
            return;
        auto *p = image.bits();
        const int stride = image.bytesPerLine();
        std::memmove(p + count * stride, p, (height - count) * stride);
        for (const auto &bin : bins) {
            const auto sample = [wave](float v) { return qRound((wave ? .5f + .5f * v : v) * 255.f); };
            *p++ = sample(bin[0]);
            *p++ = sample(bin[1]);
            *p++ = qRound(bin[2] * 255);
            *p++ = wave ? 255 : qRound(bin[2] * 255);
        }
        for (int row = 1; row < count; ++row)
            std::memcpy(image.scanLine(row), image.constScanLine(0), stride);
    }
};

inline QString expandClockTokens(QString text, const QDateTime &now) {
    return text.replace("{TIME}", now.toString("HH:mm:ss"))
        .replace("{DATE}", now.toString("yyyy-MM-dd"))
        .replace("{WEEKDAY}", now.toString("dddd"));
}
} // namespace Viz
