#include "visual_canvas.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>
#include <cmath>

using namespace Viz;
#define CHECK(x)                                                                                                  \
    do {                                                                                                          \
        if (!(x)) {                                                                                               \
            qCritical() << name << #x << __LINE__;                                                                \
            return 1;                                                                                             \
        }                                                                                                         \
    } while (false)

int main(int argc, char **argv) {
    const bool render = argc > 1 && QByteArray(argv[1]) == "--render";
    if (render && !qEnvironmentVariableIsSet("DISPLAY") && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY"))
        return 77;
    if (!render)
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QString name;
    History history;
    std::array<float, 256> bands{};
    bands[12] = .5f;
    history.spectrum(bands, 0);
    bands[12] = 1.f;
    history.spectrum(bands, 34);
    CHECK(history.image.pixelColor(12, 0).alpha() == 255);
    CHECK(history.image.pixelColor(12, 1).alpha() == 128);
    CHECK(history.image.pixelColor(12, 2).alpha() == 0);
    history.timeline(.75f, 10.f, 1000);
    CHECK(history.image.size() == QSize(512, 1) && history.image.pixelColor(511, 0).alpha() == 191);
    CHECK(expandClockTokens("{TIME} {DATE} {WEEKDAY}", QDateTime(QDate(2026, 1, 1), QTime(12, 0))) ==
          "12:00:00 2026-01-01 Thursday");
    CHECK(!catalog().isEmpty());
    QSet<QString> seen;
    for (const auto &v : catalog()) {
        name = v.name;
        CHECK(!seen.contains(name));
        seen.insert(name);
        CHECK(QFile::exists(":/visuals/" + v.group + ".frag.qsb"));
        CHECK(v.controls.size() <= maxControls);
        CHECK(v.presets.size() > 1 && v.presetNames.size() == v.presets.size());
        CHECK(catalog()[findVisual(name)].name == name);
        if (v.name == "Scrolling Text") {
            const auto wall = v.presetNames.indexOf("Clock Wall");
            CHECK(wall > 0 && v.presets[wall].text == "{TIME}");
        }
        if (v.name == "Fluidic Time") {
            const auto utc = v.presetNames.indexOf("UTC 24h");
            CHECK(utc > 0 && v.presets[utc].zone == "UTC" && v.presets.first().zone.isEmpty());
        }
        for (const auto &look : v.presets) {
            CHECK(look.color.isValid());
            for (int i = 0; i < v.controls.size(); ++i) {
                const auto &c = v.controls[i];
                CHECK(c.max > c.min && look.values[i] >= c.min && look.values[i] <= c.max);
            }
            CHECK(v.restore(look.save()).save() == look.save());
        }
    }
    CHECK(seen.contains("Oscilloscope") && seen.contains("Timeline"));
    CHECK(!seen.contains("Visual Source") && !seen.contains("Title Cards") && !seen.contains("Arcade"));
    const auto &analyzer = catalog()[findVisual("Spectrum Analyzer")];
    auto look = analyzer.restore({{"speed", 42}, {"brightness", -12}});
    CHECK(look.speed == 3 && look.brightness == 0);
    Frame frame;
    frame.bass = .8f;
    frame.mid = .46f;
    frame.high = .39f;
    frame.beat = .7f;
    frame.level = .61f;
    frame.peakL = .55f;
    frame.peakR = .73f;
    look.drivers[0] = Driver::Bass;
    look.amounts[0] = 1;
    CHECK(analyzer.modulated(0, look, frame) == analyzer.controls[0].max);
    for (int i = 0; i < 512; ++i) {
        frame.left[i] = .43 + .34 * std::sin(i * .12);
        frame.right[i] = .28 + .24 * std::cos(i * .08);
        frame.waveL[i] = .34 * std::sin(i * .05);
        frame.waveR[i] = .29 * std::cos(i * .04);
    }
    qInfo() << catalog().size() << "visuals";
    if (!render)
        return 0;
    Canvas::configureGraphics();
    Canvas canvas;
    canvas.resize(480, 270);
    canvas.setWindowTitle("Audio Matrix isolated render test");
    canvas.show();
    for (int i = 0; i < 10; ++i) {
        app.processEvents();
        QThread::msleep(10);
    }
    fprintf(stderr, "Graphics API %d, %lld scenes\n",
            int(canvas.quickWindow()->rendererInterface()->graphicsApi()), (long long)catalog().size());
    QElapsedTimer elapsed;
    elapsed.start();
    const QString path = qEnvironmentVariable("MATRIX_VISUAL_TEST_IMAGES");
    int empty = 0;
    for (const auto &v : catalog()) {
        name = v.name;
        canvas.present(v, v.presets.first(), frame, 3.7f);
        app.processEvents();
        const QImage image = canvas.grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        CHECK(!image.isNull());
        int lo = 255, hi = 0;
        for (int y = 0; y < image.height(); y += 2) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); x += 2) {
                const int tone = qGray(row[x]);
                lo = qMin(lo, tone);
                hi = qMax(hi, tone);
            }
        }
        if (hi - lo < 4) {
            qWarning() << name << "flat" << lo << hi;
            ++empty;
        }
        if (!path.isEmpty())
            CHECK(image.save(path + "/" + v.group + QString::number(v.index) + ".png"));
    }
    fprintf(stderr, "Rendered %lld scenes in %lld ms, %d blank\n", (long long)catalog().size(),
            (long long)elapsed.elapsed(), empty);
    CHECK(empty == 0);
}
