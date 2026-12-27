#include "visual_canvas.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QChronoTimer>
#include <QTimer>
#endif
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
    history.track({{0, "voice_out"}, {1, "bus_aux"}});
    std::array<History::Bin, 256> bands{};
    bands[12] = {.5f, .2f, .5f};
    history.push(bands, 0);
    bands[12] = {1.f, .25f, 1.f};
    history.push(bands, 34);
    CHECK(history.image.pixelColor(12, 0).alpha() == 255);
    CHECK(history.image.pixelColor(12, 1).alpha() == 128);
    CHECK(history.image.pixelColor(12, 2).alpha() == 0);
    CHECK(history.image.pixelColor(12, 0) == QColor(255, 64, 255));
    bands[12] = {-1.f, .5f, .3f};
    history.push(bands, 0, true);
    CHECK(history.image.size() == QSize(256, 8) && history.image.pixelColor(12, 0) == QColor(0, 191, 77));
    history.timeline(.75f, .25f, .5f, 10.f, 1000);
    CHECK(history.image.size() == QSize(512, 1) && history.image.pixelColor(511, 0) == QColor(64, 128, 191));
    CHECK(history.left.held(1, 500, 20, 1000) == 1);
    CHECK(history.left.held(.2f, 500, 20, 1400) == 1);
    CHECK(qAbs(history.left.held(0, 500, 20, 2500) - .1f) < .001f);
    CHECK(history.left.held(.4f, 500, 20, 2600) == .4f);
    history.track({{0, "voice_out"}, {1, "bus_aux"}});
    history.resetMeter(2);
    CHECK(!history.image.isNull());
    history.resetMeter(0);
    CHECK(history.image.isNull() && history.left.amplitude == 0);
    history.push(bands, 100);
    history.track({{1, "bus_aux"}});
    CHECK(history.image.isNull());
    history.push(bands, 110);
    history.track({});
    CHECK(history.image.isNull());
    CHECK(expandClockTokens("{TIME} {DATE} {WEEKDAY}", QDateTime(QDate(2026, 1, 1), QTime(12, 0))) ==
          "12:00:00 2026-01-01 Thursday");
    CHECK(catalog().size() == 206);
    QSet<QString> groups;
    QSet<QString> seen;
    for (const auto &v : catalog()) {
        name = v.name;
        CHECK(!seen.contains(name));
        seen.insert(name);
        groups.insert(v.group);
        CHECK(QFile::exists(":/visuals/" + v.group + ".frag.qsb"));
        CHECK(v.controls.size() <= maxControls);
        CHECK(v.presets.size() > 1 && v.presetNames.size() == v.presets.size());
        CHECK(catalog()[findVisual(name)].name == name);
        if (v.name == "Scrolling Text") {
            const auto wall = v.presetNames.indexOf("Clock Wall");
            CHECK(wall > 0 && v.style(wall, "Message").text == "{TIME}");
            CHECK(v.style(1, "Message").text == "Message");
            CHECK(v.presets.first().text != "Message");
        }
        if (v.name == "Fluidic Time") {
            const auto utc = v.presetNames.indexOf("UTC 24h");
            CHECK(utc > 0 && v.presets[utc].zone == "UTC" && v.presets.first().zone.isEmpty());
        }
        for (const auto &preset : v.presetNames) {
            CHECK(!preset.contains("Arcade", Qt::CaseInsensitive));
            CHECK(!preset.contains("Pinball", Qt::CaseInsensitive));
        }
        for (const auto &look : v.presets) {
            CHECK(look.color.isValid());
            for (int i = 0; i < v.controls.size(); ++i) {
                const auto &c = v.controls[i];
                CHECK(c.options.isEmpty() || (c.min == 0 && c.max + 1 == c.options.size()));
                CHECK(c.max > c.min && look.values[i] >= c.min && look.values[i] <= c.max);
            }
            CHECK(v.restore(look.save()).save() == look.save());
        }
    }
    CHECK(groups.size() == 14);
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
    int empty = 0, rendered = 0;
    const bool all = qEnvironmentVariableIsSet("MATRIX_VISUAL_ALL_PRESETS");
    // Hold motion and audio constant so only the title layer changes.
    const auto &equations = catalog().at(findVisual("Flying Equations"));
    const QRect leftArea(64, 190, 155, 72), rightArea(261, 190, 155, 72);
    auto drawTitles = [&](const QStringList &titles) {
        canvas.setFlyingTitle(0, titles.value(0), leftArea);
        canvas.setFlyingTitle(1, titles.value(1), rightArea);
        canvas.present(equations, equations.presets.first(), frame, 3.7f);
        app.processEvents();
        return canvas.grabFramebuffer().convertToFormat(QImage::Format_RGB32);
    };
    const auto plain = drawTitles({});
    const QString one = "Summer Tides\nAfter Hours", two = "Evening Signal\nNight Drive";
    const auto single = drawTitles({one});
    const auto pair = drawTitles({one, two});
    CHECK(!single.isNull() && !pair.isNull() && single != plain && pair != single);
    auto confined = [&](const QImage &before, const QImage &after, QRect bounds) {
        const auto scale = qreal(after.width()) / canvas.width();
        const QRect region =
            QRectF(QPointF(bounds.topLeft()) * scale, QSizeF(bounds.size()) * scale).toAlignedRect();
        int count = 0;
        for (int y = 0; y < after.height(); ++y) {
            for (int x = 0; x < after.width(); ++x) {
                if (before.pixel(x, y) == after.pixel(x, y))
                    continue;
                if (!region.contains(x, y))
                    return false;
                ++count;
            }
        }
        return count > 100;
    };
    CHECK(confined(plain, single, leftArea));
    CHECK(confined(single, pair, rightArea));
    CHECK(confined(plain, drawTitles({QString(512, 'W')}), leftArea));
    CHECK(drawTitles({"Summer Tides\nNew song"}) != single);
    CHECK(drawTitles({"New artist\nAfter Hours"}) != single);
    CHECK(drawTitles({one, "Another title"}) != pair);
    // Isolate the animation from the shader's own motion and compare two phases.
    auto dark = equations.presets.first();
    dark.brightness = 0;
    auto titleAt = [&](float time) {
        canvas.present(equations, dark, frame, time);
        app.processEvents();
        return canvas.grabFramebuffer().convertToFormat(QImage::Format_RGB32);
    };
    canvas.setFlyingTitle(1, {}, {});
    const auto start = titleAt(0);
    CHECK(confined(start, titleAt(3.2f), leftArea));
    // Measure the glyphs themselves at the same phase and display scale.
    // A larger clip rectangle alone must not pass the fullscreen size check.
    canvas.setFlyingTitle(0, {}, {});
    const auto black = titleAt(3.2f);
    auto titleBounds = [&](int height) {
        const QRect area(16, 12, 448, height);
        canvas.setFlyingTitle(0, "Dawn\nPulse", area);
        const auto image = titleAt(3.2f);
        QRect ink;
        if (!confined(black, image, area))
            return ink;
        for (int y = 0; y < image.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                if (qGray(row[x]) >= 64)
                    ink |= QRect(x, y, 1, 1);
        }
        return ink;
    };
    const auto compact = titleBounds(112);
    const auto large = titleBounds(240);
    CHECK(!compact.isEmpty());
    CHECK(large.width() >= 1.75 * compact.width() && large.height() >= 1.75 * compact.height());
    CHECK(drawTitles({}) == plain);
    if (!path.isEmpty()) {
        CHECK(single.save(path + "/flying-single.png"));
        CHECK(pair.save(path + "/flying-pair.png"));
    }
    for (const auto &v : catalog()) {
        for (int preset = 0; preset < (all ? v.presets.size() : 1); ++preset) {
            name = v.name + "/" + v.presetNames[preset];
            canvas.present(v, v.presets[preset], frame, 3.7f);
            ++rendered;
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
                fprintf(stderr, "Flat frame %s %d-%d\n", qPrintable(name), lo, hi);
                ++empty;
            }
            if (!path.isEmpty() && !preset)
                CHECK(image.save(path + "/" + v.group + QString::number(v.index) + ".png"));
        }
    }
    fprintf(stderr, "Rendered %d looks in %lld ms, %d blank\n", rendered, (long long)elapsed.elapsed(), empty);
    CHECK(empty == 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (qEnvironmentVariableIsSet("MATRIX_VISUAL_CHECK_TIMING")) {
        // Run separately from grabFramebuffer, which forces a synchronous
        // render and would conceal extra delay in normal widget updates.
        QEventLoop loop;
        QChronoTimer timer(std::chrono::nanoseconds(4166667));
        timer.setTimerType(Qt::PreciseTimer);
        const auto &galaxy = catalog().at(findVisual("Galaxy"));
        int ticks = 0, frames = 0;
        QObject::connect(canvas.quickWindow(), &QQuickWindow::afterRendering, &loop, [&] { ++frames; });
        QObject::connect(&timer, &QChronoTimer::timeout, &loop,
                         [&] { canvas.present(galaxy, galaxy.presets.first(), frame, float(++ticks) / 240); });
        timer.start();
        QTimer::singleShot(500, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        loop.exec();
        fprintf(stderr, "240 Hz check: %d timer ticks, %d rendered frames in 500 ms\n", ticks, frames);
        CHECK(ticks > 90 && frames * 10 >= ticks * 8);
    }
#endif
}
