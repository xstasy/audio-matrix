#include "meter_engine.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QThread>
#include <cmath>
#include <cstdio>

namespace {
using namespace MatrixMeters;
const QStringList channels{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};

bool matches(const Snapshot &s, int count, int cut, bool muted) {
    if (s.channels != channels.mid(0, count) || s.rate != 48000 || s.reading.gap)
        return false;
    // A 1 kHz sine at -20 dBFS on just RR (5.1) or SR (7.1). The 1.5 LU
    // surround weighting is lost if this monitor goes through a downmix.
    if (muted)
        return s.status == "Muted" && s.reading.truePeak < -120 && s.reading.momentary < -100;
    return s.status == "Live" && std::abs(s.reading.momentary + 21.5 + cut) < .2 &&
           std::abs(s.reading.truePeak + 20 + cut) < .2;
}

bool check(Engine &meter, int cut, bool muted) {
    QElapsedTimer timer;
    timer.start();
    for (;;) {
        const auto states = meter.snapshot();
        const auto a = states.value("A0"), b = states.value("A1");
        const bool ok = matches(a, 6, cut, muted) && matches(b, 8, cut, muted);
        if (ok || timer.elapsed() >= 4000) {
            for (const auto &s : {a, b})
                std::fprintf(stderr, "%s (%s) %u Hz, %.2f LUFS, %.2f dBTP\n",
                             qPrintable(s.channels.join(",")), qPrintable(s.status), s.rate,
                             s.reading.momentary, s.reading.truePeak);
            return ok;
        }
        QThread::msleep(25);
    }
}

bool setBoth(const QString &command, const QString &value) {
    for (const auto *name : {"meter_before", "meter_after"})
        if (QProcess::execute("pactl", {command, name, value}) != 0)
            return false;
    return true;
}
} // namespace

int main(int argc, char **argv) {
    // This harness is invoked by meter_integration.sh only.
    const auto path = qgetenv("MATRIX_METER_TEST_DIR");
    if (path.isEmpty() || qgetenv("PIPEWIRE_RUNTIME_DIR") != path ||
        qgetenv("PULSE_SERVER") != "unix:" + path + "/pulse/native")
        return 77;
    QCoreApplication app(argc, argv);
    MatrixMeters::Engine meter;
    meter.monitor({{"A0", {"meter_before", 0}}, {"A1", {"meter_after", 1}}});
    if (!check(meter, 0, false))
        return 1;
    // An absolute PA volume sets every speaker, including surrounds. Both
    // monitor types must register the same 6 dB attenuation exactly once.
    if (!setBoth("set-sink-volume", "52057") || !check(meter, 6, false))
        return 1;
    if (!setBoth("set-sink-mute", "1") || !check(meter, 6, true))
        return 1;
    if (!setBoth("set-sink-mute", "0") || !check(meter, 6, false))
        return 1;
}
