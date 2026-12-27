#pragma once

#include <QImage>
#include <cmath>

namespace Viz {
// Spectrum rows contain measured left and right levels and an artistic response
// in RGB order. Pool once per row so every input band can reach an LED.
inline QImage poolBars(const QImage &spectrum, int bands) {
    if (spectrum.isNull() || bands < 1)
        return {};
    QImage bars(bands, 1, QImage::Format_RGBX8888);
    bars.fill(Qt::black);
    auto *out = bars.bits();
    const auto *in = spectrum.constBits();
    const int last = qMax(1, spectrum.width() - 1);
    for (int i = 0; i < spectrum.width(); ++i) {
        const int bar = qMin(bands - 1, i * bands / last);
        for (int c = 0; c < 3; ++c)
            out[4 * bar + c] = qMax(out[4 * bar + c], in[4 * i + c]);
    }
    return bars;
}

inline QImage poolPitch(const QImage &spectrum, float lowHz, float highHz) {
    if (spectrum.isNull())
        return {};
    const auto index = [bins = spectrum.width()](float hz) {
        return (bins - 1) * std::log10(qBound(20.f, hz, 20000.f) / 20.) / 3.;
    };
    const double low = index(qMin(lowHz, highHz)), high = index(qMax(lowHz, highHz));
    int first = int(std::ceil(low)), last = int(std::floor(high));
    // A very narrow pitch range can fall entirely between two bin centers.
    if (first > last)
        first = last = qRound((low + high) * .5);
    int peak = 0, winner = first;
    const auto *in = spectrum.constBits();
    for (int i = first; i <= last; ++i) {
        const int power = qMax(in[4 * i], in[4 * i + 1]);
        if (power > peak) {
            peak = power;
            winner = i;
        }
    }
    // History stores max(R,G) in alpha. Encode pitch in the signed difference
    // so linear filtering blends adjacent pitches in proportion to their level.
    const double pitch = high > low ? qBound(0., (winner - low) / (high - low), 1.) : .5;
    const int offset = qRound(peak * (2. * pitch - 1.));
    QImage row(1, 1, QImage::Format_RGBX8888);
    auto *out = row.bits();
    out[0] = peak - qMax(0, offset);
    out[1] = peak + qMin(0, offset);
    out[2] = peak;
    out[3] = 255;
    return row;
}
} // namespace Viz
