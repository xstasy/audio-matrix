#pragma once
#include "visual_frame.h"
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
    std::array<float, 2> pitchRange{};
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
    void push(const QImage &spectrum, qint64 ms, const Frame *wave = nullptr, float sensitivity = 1.f,
              bool liveRow = false) {
        const int height = wave ? 8 : 128;
        const int width = wave ? qMax(spectrum.width(), int(wave->waveL.size())) : spectrum.width();
        const int count = advance({width, height}, ms * (wave ? 60 : 30) / 1000, height);
        if (!count && !liveRow)
            return;
        auto *p = image.bits();
        const int stride = image.bytesPerLine();
        if (count)
            std::memmove(p + count * stride, p, (height - count) * stride);
        const auto *src = spectrum.constBits();
        const auto sample = [sensitivity](float v) {
            return qRound((.5f + .5f * qBound(-1.f, sensitivity * v, 1.f)) * 255.f);
        };
        for (int i = 0; i < width; ++i) {
            const int peak = i < spectrum.width() ? qMax(src[4*i], src[4*i+1]) : 0;
            if (wave) {
                *p++ = i < int(wave->waveL.size()) ? sample(wave->waveL[i]) : 128;
                *p++ = i < int(wave->waveR.size()) ? sample(wave->waveR[i]) : 128;
            } else {
                *p++ = src[4*i];
                *p++ = src[4*i+1];
            }
            *p++ = peak;
            *p++ = wave ? 255 : peak;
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
