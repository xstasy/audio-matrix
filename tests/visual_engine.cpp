#include "visual_canvas.h"
#include "visual_pool.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QQuickItem>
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
    QImage bands(512, 1, QImage::Format_RGBX8888);
    bands.fill(Qt::black);
    bands.setPixelColor(12, 0, QColor(128, 51, 230));
    bands.setPixelColor(13, 0, QColor(0, 205, 230));
    history.push(bands, 0);
    bands.setPixelColor(12, 0, QColor(255, 64, 255));
    history.push(bands, 34);
    CHECK(history.image.size() == QSize(512, 128));
    CHECK(history.image.pixelColor(13, 1).alpha() == 205);
    CHECK(history.image.pixelColor(12, 0).alpha() == 255);
    CHECK(history.image.pixelColor(12, 1).alpha() == 128);
    CHECK(history.image.pixelColor(12, 2).alpha() == 0);
    CHECK(history.image.pixelColor(12, 0) == QColor(255, 64, 255));
    bands.setPixelColor(12, 0, QColor(77, 34, 240));
    Frame scope;
    scope.waveL[12] = -1.f;
    scope.waveR[12] = .5f;
    history.push(bands, 0, &scope);
    CHECK(history.image.size() == QSize(512, 8) && history.image.pixelColor(12, 0) == QColor(0, 191, 77));
    QImage narrow(512, 1, QImage::Format_RGBX8888);
    narrow.fill(Qt::black);
    narrow.setPixelColor(371, 0, QColor(0, 224, 255)); // isolated 3 kHz note between bar centers
    history.push(poolBars(narrow, 2), 0);
    CHECK(history.image.pixelColor(0, 0).alpha() == 0 && history.image.pixelColor(1, 0).alpha() == 224);
    history.push(poolPitch(narrow, 30, 5222), 0);
    CHECK(history.image.pixelColor(0, 0).alpha() == 224);
    history.push(poolPitch(narrow, 30, 1000), 34);
    CHECK(history.image.pixelColor(0, 0).alpha() == 0);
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
#ifdef MATRIX_GOLD_RIVERS
    CHECK(catalog().size() == 207 && findVisual("Gold Rivers") == findVisual("Splish Splash") + 1);
    const auto &river = catalog().at(findVisual("Gold Rivers"));
    const auto &base = river.presets.first();
    CHECK(base.second.isValid() && base.third.isValid());
    const auto custom = river.restore({{"color", "#128abb"}, {"second", "#a873f5"}, {"third", "#ee9025"},
                                       {"marbling", .25}, {"focusDistance", .125}, {"aperture", .875},
                                       {"cameraTravel", .625}});
    CHECK(custom.color == QColor("#128abb") && custom.second == QColor("#a873f5") && custom.third == QColor("#ee9025"));
    CHECK(custom.marbling == .25f && river.restore(custom.save()).marbling == .25f);
    CHECK(custom.focusDistance == .125f && custom.aperture == .875f);
    CHECK(custom.cameraTravel == .625f);
    CHECK(river.restore(custom.save()).save() == custom.save());
    const auto old = river.restore({{"color", "#d2bc79"}, {"third", "invalid"}});
    CHECK(old.color == QColor("#d2bc79") && old.second == base.second && old.third == base.third);
    CHECK(old.musicReactions && old.dropTrigger == Driver::Beat);
    CHECK(river.restore({{"dropTrigger", -1}}).dropTrigger == Driver::Beat);
    CHECK(river.restore({{"dropTrigger", 99}}).dropTrigger == Driver::Beat);
    auto forces = river.restore({{"musicReactions", false}, {"dropTrigger", int(Driver::Left)}, {"sensitivity", 2}});
    forces.drivers[0] = Driver::Bass;
    forces.amounts[0] = 1;
    const auto savedForces = river.restore(forces.save());
    CHECK(!savedForces.musicReactions && savedForces.dropTrigger == Driver::Left);
    Frame music;
    music.peakL = .25f;
    music.bass = .75f;
    music.beat = 1;
    CHECK(savedForces.driverValue(savedForces.dropTrigger, music) == .5f);
    CHECK(river.modulated(0, savedForces, music) == river.controls.first().max);
    forces.dropTrigger = Driver::None;
    const auto noDrops = river.restore(forces.save());
    CHECK(noDrops.dropTrigger == Driver::None && noDrops.driverValue(noDrops.dropTrigger, music) == 0);
    CHECK(base.marbling == .78f && old.marbling == base.marbling);
    CHECK(river.restore({{"marbling", -1}}).marbling == 0);
    CHECK(river.restore({{"marbling", 3}}).marbling == 1);
    CHECK(river.restore({{"marbling", "invalid"}}).marbling == base.marbling);
    CHECK(base.focusDistance == .78f && old.focusDistance == base.focusDistance);
    CHECK(base.aperture == .58f && old.aperture == base.aperture);
    CHECK(base.cameraTravel == .36f && old.cameraTravel == base.cameraTravel);
    CHECK(river.restore({{"cameraTravel", -1}}).cameraTravel == 0);
    CHECK(river.restore({{"cameraTravel", 2}}).cameraTravel == 1);
    CHECK(river.restore({{"cameraTravel", "invalid"}}).cameraTravel == base.cameraTravel);
    const auto near = river.restore({{"focusDistance", -2}, {"aperture", 2}});
    const auto far = river.restore({{"focusDistance", 2}, {"aperture", -2}});
    CHECK(near.focusDistance == 0 && near.aperture == 1);
    CHECK(far.focusDistance == 1 && far.aperture == 0);
    const auto invalidLens = river.restore({{"focusDistance", "invalid"}, {"aperture", "invalid"}});
    CHECK(invalidLens.focusDistance == base.focusDistance && invalidLens.aperture == base.aperture);
    CHECK(old.landscape == 0 && old.landscapeId() == 1 && old.relief == 1);
    CHECK(river.restore({{"landscape", 5}}).landscape == 0);
    CHECK(river.restore({{"landscape", -1}}).landscape == 0);
    CHECK(river.restore({{"relief", -2}}).relief == 0);
    CHECK(river.restore({{"relief", 2}}).relief == 1.5f);
    CHECK(river.restore({{"relief", "invalid"}}).relief == 1);
    const auto delta = river.restore({{"landscape", 3}, {"relief", 1.25}});
    CHECK(delta.landscapeId() == 3 && delta.relief == 1.25f);
    CHECK(river.restore(delta.save()).save() == delta.save());
    CHECK(!old.vortexOverride && base.vortices() == QVector4D(.34f, .515f, .64f, .34f));
    auto placement = base;
    const int sequence[] = {3, 4, 1, 2};
    for (int seed = 0; seed < 1000; ++seed) {
        placement.values[8] = seed;
        CHECK(placement.landscapeId() == sequence[seed % 4]);
        for (int landscape = 1; landscape <= 4; ++landscape) {
            auto forced = placement;
            forced.landscape = landscape;
            CHECK(forced.landscapeId() == landscape);
            const auto points = forced.vortices();
            CHECK(points.x() > .2f && points.x() < .4f && points.z() > .6f && points.z() < .8f);
            if (placement.landscapeId() == landscape)
                CHECK(points == placement.vortices());
            for (int i : {0, 2}) {
                const float x = points[i], y = points[i + 1];
                CHECK(y > 0 && y < 1);
                if (landscape == 1 && seed != 42)
                    CHECK(std::abs(y - (.53f - .85f * (x - .5f))) < .088f);
                if (landscape == 2)
                    CHECK(std::abs(y - (.51f - .34f * (x - .5f))) < .066f);
                if (landscape == 4)
                    CHECK(std::abs(y - .49f) < .106f);
            }
        }
    }
    CHECK(!placement.save().contains("vortices"));
    CHECK(river.restore(placement.save()).vortices() == placement.vortices());
    placement.vortexOverride = QVector4D(.11f, .32f, .78f, .91f);
    const auto pinned = river.restore(placement.save());
    CHECK(pinned.vortexOverride && pinned.vortices() == placement.vortices());
    placement.values[8] = 7;
    CHECK(placement.vortices() == pinned.vortices());
    const auto limited = river.restore({{"vortices", QJsonArray{-1, .5, 2, "invalid"}}});
    CHECK(limited.vortices() == QVector4D(0, .5f, 1, base.vortices().w()));
    CHECK(!river.restore({{"vortices", QJsonArray{.25, .5}}}).vortexOverride);
#else
    CHECK(catalog().size() == 206 && findVisual("Gold Rivers") == -1);
#endif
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
            CHECK(look.second.isValid() == (v.name == "Gold Rivers"));
            CHECK(look.third.isValid() == (v.name == "Gold Rivers"));
            const auto stored = look.save();
            CHECK(stored.contains("second") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("third") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("marbling") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("focusDistance") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("aperture") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("cameraTravel") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("landscape") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("relief") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("musicReactions") == (v.name == "Gold Rivers"));
            CHECK(stored.contains("dropTrigger") == (v.name == "Gold Rivers"));
            for (int i = 0; i < v.controls.size(); ++i) {
                const auto &c = v.controls[i];
                CHECK(c.options.isEmpty() || (c.min == 0 && c.max + 1 == c.options.size()));
                CHECK(c.max > c.min && look.values[i] >= c.min && look.values[i] <= c.max);
            }
            CHECK(v.restore(stored).save() == stored);
        }
    }
    CHECK(groups.size() == 14);
    CHECK(seen.contains("Oscilloscope") && seen.contains("Timeline"));
    CHECK(!seen.contains("Visual Source") && !seen.contains("Title Cards") && !seen.contains("Arcade"));
    const auto &analyzer = catalog()[findVisual("Spectrum Analyzer")];
    auto look = analyzer.restore({{"speed", 42}, {"brightness", -12}});
    CHECK(look.speed == 3 && look.brightness == 0);
    Frame frame;
    if (qEnvironmentVariableIsSet("MATRIX_VISUAL_TEST_BANDS")) {
        frame.bands = qEnvironmentVariableIntValue("MATRIX_VISUAL_TEST_BANDS");
        CHECK(validBandCount(frame.bands));
    }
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
    for (int i = 0; i < frame.bands; ++i) {
        const double position = 511. * i / (frame.bands - 1);
        frame.left[i] = .43 + .34 * std::sin(position * .12);
        frame.right[i] = .28 + .24 * std::cos(position * .08);
    }
    for (int i = 0; i < 512; ++i) {
        frame.waveL[i] = .34 * std::sin(i * .05);
        frame.waveR[i] = .29 * std::cos(i * .04);
    }
    qInfo() << catalog().size() << "visuals";
    if (!render)
        return 0;
    Canvas::configureGraphics();
    Canvas canvas(nullptr, &history);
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
    // Equal level, beat, waveform and stereo peaks. Only the pitches change.
    Frame low = frame, high = frame;
    for (int i = 0; i < frame.bands; ++i) {
        const float x = float(i) / (frame.bands - 1);
        low.left[i] = low.right[i] = qBound(0.f, .94f - 2.f * qAbs(x - .23f), .94f);
        high.left[i] = high.right[i] = qBound(0.f, .94f - 2.f * qAbs(x - .77f), .94f);
    }
    auto sampleScene = [&](const Visual &v, const Frame &input) {
        history.discard();
        canvas.present(v, v.presets.first(), input, 3.7f);
        app.processEvents();
        return canvas.grabFramebuffer().convertToFormat(QImage::Format_RGB32);
    };
    const auto &tunnel = catalog().at(findVisual("Data Tunnel"));
    // Check GPU compositing across two styles of the same shader and
    // across different shaders. Only the animation time is held still.
    // The outgoing scene must react to the new high note during the fade.
    auto stillTunnel = tunnel.presets.first();
    stillTunnel.speed = 0;
    const auto outgoingHigh = sampleScene(tunnel, high);
    Canvas other(nullptr, &history);
    for (const auto &next : {QString("Text Rays"), QString("Galaxy")}) {
        name = "Transition to " + next;
        const auto &destination = catalog().at(findVisual(next));
        const auto incoming = sampleScene(destination, high);
        const auto outgoingLow = sampleScene(tunnel, low);
        CHECK(incoming != outgoingHigh && outgoingLow != outgoingHigh);
        canvas.beginTransition(500, tunnel, stillTunnel);
        CHECK(canvas.transitioning());
        QThread::msleep(250);
        if (next == "Galaxy") {
            // Reparenting must preserve progress without sharing GPU nodes.
            other.takeTransitionFrom(&canvas);
            CHECK(!canvas.transitioning() && other.transitioning());
            canvas.takeTransitionFrom(&other);
            CHECK(!other.transitioning() && canvas.transitioning());
        }
        const auto middle = sampleScene(destination, high);
        CHECK(middle.size() == incoming.size() && middle.size() == outgoingHigh.size());
        CHECK(canvas.rootObject()->childItems().size() == 1);
        const qreal weight = canvas.rootObject()->childItems().first()->opacity();
        CHECK(weight > .2 && weight < .6);
        int distinct = 0;
        for (int y = 0; y < middle.height(); y += 7) {
            for (int x = 0; x < middle.width(); x += 7) {
                const QRgb a = outgoingHigh.pixel(x, y), b = incoming.pixel(x, y), mixed = middle.pixel(x, y);
                for (int shift : {0, 8, 16}) {
                    const int before = (a >> shift) & 255, after = (b >> shift) & 255;
                    const int actual = (mixed >> shift) & 255;
                    CHECK(qAbs(actual - (weight * before + (1 - weight) * after)) < 3);
                    distinct += qAbs(actual - before) > 10 && qAbs(actual - after) > 10;
                }
            }
        }
        CHECK(distinct > 100);
        if (next == "Galaxy")
            canvas.finishTransition();
        else
            QThread::msleep(260);
        const auto settled = sampleScene(destination, high);
        CHECK(!canvas.transitioning() && canvas.rootObject()->childItems().isEmpty());
        CHECK(settled.size() == incoming.size());
        // OpenGL can round a few fragments differently after blending.
        // Check every pixel and reject even a faint residual across the frame.
        int rounded = 0;
        for (int y = 0; y < settled.height(); ++y) {
            for (int x = 0; x < settled.width(); ++x) {
                const QRgb a = settled.pixel(x, y), b = incoming.pixel(x, y);
                if (a == b)
                    continue;
                ++rounded;
                CHECK(qAbs(qRed(a) - qRed(b)) <= 1 && qAbs(qGreen(a) - qGreen(b)) <= 1 &&
                      qAbs(qBlue(a) - qBlue(b)) <= 1);
            }
        }
        CHECK(rounded * 1000 < settled.width() * settled.height());
    }
    canvas.beginTransition(0, tunnel, stillTunnel);
    CHECK(!canvas.transitioning());
    Frame narrowA, narrowB;
    narrowA.left[370] = narrowB.left[371] = 1.f;
    // These neighbors used to collapse to exactly the same GPU value.
    CHECK(sampleScene(tunnel, narrowA) != sampleScene(tunnel, narrowB));
    for (int count : bandCounts) {
        Frame input{count};
        input.right[count - 1] = 1.f;
        input.waveL[511] = -1.f;
        const auto &waterfall = catalog().at(findVisual("Waterfall"));
        CHECK(!sampleScene(waterfall, input).isNull());
        CHECK(history.image.size() == QSize(count, 128));
        CHECK(history.image.pixelColor(count - 1, 0) == QColor(0, 255, 255));
        CHECK(history.image.pixelColor(count - 2, 0).alpha() == 0);
        CHECK(!sampleScene(catalog().at(findVisual("Oscilloscope")), input).isNull());
        CHECK(history.image.size() == QSize(qMax(count, 512), 8));
        CHECK(history.image.pixelColor(511, 0).red() == 0);
        CHECK(history.image.pixelColor(count - 1, 0).blue() == 255);
        // Exercise a live texture resize and an isolated pitch beyond band 512.
        const auto edge = sampleScene(tunnel, input);
        input.right[count - 1] = 0;
        input.right[count * 3 / 4] = 1;
        CHECK(edge != sampleScene(tunnel, input));
    }
    int reactive = 0;
    for (const auto &v : catalog()) {
        name = v.name;
        if (v.group != "analytics" || name == "Spectrum" || name == "Spectrum Analyzer") {
            const auto a = sampleScene(v, low);
            const auto b = sampleScene(v, high);
            CHECK(!a.isNull() && a.size() == b.size());
            if (a != b)
                ++reactive;
            else
                fprintf(stderr, "No frequency difference in first preset: %s\n", qPrintable(name));
            if (name == "Data Tunnel" && !path.isEmpty()) {
                CHECK(a.save(path + "/tunnel-low.png"));
                CHECK(b.save(path + "/tunnel-high.png"));
            }
        }
        history.discard();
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
    fprintf(stderr, "%d different default renders in the pitch comparison\n", reactive);
    CHECK(reactive >= 190);
    fprintf(stderr, "Rendered %d looks in %lld ms, %d blank at %d bands\n", rendered, (long long)elapsed.elapsed(),
            empty, frame.bands);
    CHECK(empty == 0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (qEnvironmentVariableIsSet("MATRIX_VISUAL_CHECK_TIMING")) {
        // Run separately from grabFramebuffer, which forces a synchronous
        // render and would conceal extra delay in normal widget updates.
        QEventLoop loop;
        QChronoTimer timer(std::chrono::nanoseconds(4166667));
        timer.setTimerType(Qt::PreciseTimer);
        const auto &galaxy = catalog().at(findVisual("Galaxy"));
        Frame detailed{4096};
        int ticks = 0, frames = 0;
        QObject::connect(canvas.quickWindow(), &QQuickWindow::afterRendering, &loop, [&] { ++frames; });
        QObject::connect(&timer, &QChronoTimer::timeout, &loop, [&] {
            detailed.left[(ticks * 31) % detailed.bands] = .9f;
            canvas.present(galaxy, galaxy.presets.first(), detailed, float(++ticks) / 240);
        });
        timer.start();
        QTimer::singleShot(500, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        loop.exec();
        fprintf(stderr, "240 Hz check: %d timer ticks, %d rendered frames in 500 ms\n", ticks, frames);
        CHECK(ticks > 90 && frames * 10 >= ticks * 8);
    }
#endif
}
