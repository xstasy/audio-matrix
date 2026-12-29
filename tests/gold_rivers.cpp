#include "visual_canvas.h"
#include "visual_paint.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QQuickWindow>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace Viz;
constexpr int terrainSeed = 8;
constexpr int shadows = 9;
constexpr int stepsPerSecond = 60;

// Replay the same audio at every output size. The first kick is at 0.5 s.
// Leave 1.5 s of silence at the end of each eight-second phrase.
Frame signalAt(int step) {
    Frame f{};
    const int n = step % 480;
    if (n < 30 || n >= 390)
        return f;
    const float t = n / float(stepsPerSecond);
    f.beat = std::exp(-.28f * (n % 30));
    f.bass = .24f + .66f * std::exp(-.11f * (n % 30));
    f.mid = .43f + .22f * std::sin(3.5f * t);
    f.high = .18f + .43f * std::exp(-.29f * (n % 15));
    f.level = (f.bass + f.mid + f.high) / 3.f;
    f.peakL = f.level * (.8f + .2f * std::sin(2 * t));
    f.peakR = f.level * (.8f - .2f * std::sin(2 * t));
    f.bpm = 120;
    f.beatPhase = (n % 30) / 30.f;
    f.tempoConfidence = 1;
    for (int i = 0; i < f.bands; ++i) {
        const float energy = i < f.bands / 3 ? f.bass : (i < 2 * f.bands / 3 ? f.mid : f.high);
        const float pan = .24f * std::sin(.1f * i + 2 * t);
        f.left[i] = energy * (.75f + pan);
        f.right[i] = energy * (.75f - pan);
    }
    return f;
}

bool hasDetail(const QImage &image) {
    if (image.isNull())
        return false;
    int lo = 255, hi = 0;
    for (int y = 0; y < image.height(); y += 2) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); x += 2) {
            const int luma = qGray(line[x]);
            lo = std::min(lo, luma);
            hi = std::max(hi, luma);
        }
    }
    return hi - lo >= 12;
}

// Count changed pixels, ignoring single-step rounding differences.
double changed(const QImage &a, const QImage &b) {
    if (a.isNull() || b.size() != a.size())
        return 0;
    int count = 0;
    for (int y = 0; y < a.height(); ++y) {
        const auto *p = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const auto *q = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (std::abs(qRed(p[x]) - qRed(q[x])) > 2 || std::abs(qGreen(p[x]) - qGreen(q[x])) > 2 ||
                std::abs(qBlue(p[x]) - qBlue(q[x])) > 2)
                ++count;
        }
    }
    return 100. * count / (a.width() * a.height());
}

bool expose(Canvas &canvas, QSize size) {
    QWidget *window = canvas.window();
    window->setWindowTitle("Gold Rivers render check");
    window->setWindowFlag(Qt::FramelessWindowHint);
    window->setAttribute(Qt::WA_ShowWithoutActivating);
    window->resize(size);
    canvas.setFixedSize(size);
    window->show();
    canvas.show();
    QElapsedTimer wait;
    wait.start();
    while (!window->windowHandle()->isExposed()) {
        if (wait.elapsed() > 5000) {
            qCritical() << "Timed out exposing Gold Rivers window";
            return false;
        }
        QApplication::processEvents();
        QThread::msleep(5);
    }
    QApplication::processEvents();
    return true;
}

bool resizeCanvas(Canvas &canvas, QSize logical) {
    canvas.setFixedSize(logical);
    canvas.update();
    QElapsedTimer wait;
    wait.start();
    QSize pixels;
    while (wait.elapsed() < 5000) {
        QApplication::processEvents();
        const QSize expected = logical * canvas.devicePixelRatioF();
        pixels = canvas.grabFramebuffer().size();
        if (canvas.size() == logical && qAbs(pixels.width()-expected.width()) <= 1 &&
            qAbs(pixels.height()-expected.height()) <= 1)
            return true;
        QThread::msleep(5);
    }
    fprintf(stderr, "Resize to %d x %d timed out at widget %d x %d, framebuffer %d x %d\n",
            logical.width(), logical.height(), canvas.width(), canvas.height(), pixels.width(), pixels.height());
    return false;
}

bool checkSize(const Canvas &canvas, QSize requested, QSize actual) {
    const auto scale = canvas.devicePixelRatioF();
    const QSize field = canvas.goldFieldSize();
    const QSize output = canvas.goldOutputSize();
    if (output != actual) {
        qCritical() << "Gold Rivers color buffer" << output << "differs from framebuffer" << actual;
        return false;
    }
    fprintf(stderr, "Terrain and paint %d x %d, default 16:9 view %.0f x %.0f texels\n",
            field.width(), field.height(), .70*field.width(), .70*field.height());
    if (field.isEmpty() || field.width() % 8 || field.height() % 8 || field.width()*9 != field.height()*16)
        return false;
    // Opt into a native-coverage assertion on machines with a 4K-capable GPU.
    if (qEnvironmentVariableIsSet("MATRIX_GOLD_NATIVE") &&
        .70*field.width() < qMin(requested.width(), qRound(requested.height()*16./9.))) {
        fprintf(stderr, "Terrain and paint are being enlarged at default zoom\n");
        return false;
    }
    fprintf(stderr, "Gold Rivers framebuffer %d x %d px, requested %d x %d px, scale %.3f, backend %s\n",
            actual.width(), actual.height(), requested.width(), requested.height(), scale,
            canvas.quickWindow()->rendererInterface()->graphicsApi() == QSGRendererInterface::Vulkan ? "Vulkan" :
            canvas.quickWindow()->rendererInterface()->graphicsApi() == QSGRendererInterface::OpenGL ? "OpenGL" : "other");
    // Widget sizes are integers in logical pixels. Scaling back to physical
    // pixels can move either edge by up to half a logical pixel.
    const int tolerance = scale <= 1 ? 0 : int(std::ceil(scale * .5));
    if (actual.isEmpty() || std::abs(actual.width() - requested.width()) > tolerance ||
        std::abs(actual.height() - requested.height()) > tolerance) {
        qCritical() << "Unexpected Gold Rivers framebuffer size";
        return false;
    }
    return true;
}

// A queued update can still be pending when grabFramebuffer() runs. Wait for
// this step's draw first, including after a geometry or device-scale change.
QImage renderStep(Canvas &canvas, const Visual &scene, const Look &look, const Frame &input, int step) {
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(canvas.quickWindow(), &QQuickWindow::afterRendering, &loop, &QEventLoop::quit,
                     Qt::QueuedConnection);
    canvas.present(scene, look, input, step / float(stepsPerSecond));
    deadline.start(5000);
    loop.exec();
    if (!deadline.isActive()) {
        fprintf(stderr, "Timed out rendering step %d\n", step);
        return {};
    }
    // A resize notification and a widget draw can be delivered in opposite
    // orders. Retry only stale-size readbacks, keeping time and input fixed.
    auto image = canvas.grabFramebuffer();
    const auto expected = canvas.size() * canvas.devicePixelRatioF();
    while (deadline.isActive() && (qAbs(image.width() - expected.width()) > 1 ||
                                   qAbs(image.height() - expected.height()) > 1)) {
        canvas.present(scene, look, input, step / float(stepsPerSecond));
        loop.exec();
        image = canvas.grabFramebuffer();
    }
    return image;
}

int exercise(Canvas &canvas, const Visual &scene, Look look, QSize requested) {
    auto sample = [&](Canvas &target, int step, const Frame &f) {
        return renderStep(target, scene, look, f, step).convertToFormat(QImage::Format_RGB32);
    };
    // Replay the same seed and timestamps in silence. Before the first kick
    // the two runs should agree within the renderer's numerical noise.
    QImage quietBefore, quietAfter;
    {
        QWidget quietHost;
        Canvas silent(&quietHost);
        if (!expose(silent, canvas.size()) || !resizeCanvas(silent, canvas.size()))
            return 1;
        for (int i = 0; i <= 54; ++i) {
            quietAfter = sample(silent, i, {});
            if (i == 29)
                quietBefore = quietAfter;
        }
        if (!silent.goldSupported()) {
            qCritical() << "Gold Rivers failed while rendering the silent control";
            return 1;
        }
    }
    const auto first = sample(canvas, 0, {});
    if (!checkSize(canvas, requested, first.size()))
        return 1;
    QImage before, driven;
    for (int i = 1; i <= 54; ++i) {
        driven = sample(canvas, i, signalAt(i));
        if (i == 29)
            before = driven;
    }
    if (before.size() != quietBefore.size() || driven.size() != quietAfter.size()) {
        fprintf(stderr, "Control dimensions %d x %d do not match driven dimensions %d x %d\n",
                quietAfter.width(), quietAfter.height(), driven.width(), driven.height());
        return 1;
    }
    const auto released = sample(canvas, 55, {});
    QImage coast;
    for (int i = 56; i <= 78; ++i)
        coast = sample(canvas, i, {});
    // Hold time and all inputs fixed while switching the shadow setting.
    look.values[shadows] = 0;
    const auto unshadowed = sample(canvas, 78, {});
    look.values[shadows] = 1;
    const auto shadowed = sample(canvas, 78, {});
    const double noise = changed(before, quietBefore);
    const double response = changed(driven, quietAfter);
    const double movement = changed(first, driven);
    const double residual = changed(released, coast);
    const double shade = changed(unshadowed, shadowed);
    fprintf(stderr, "Changed pixels: baseline %.3f%%, beat %.3f%%, motion %.3f%%, coast %.3f%%, shadows %.3f%%\n",
            noise, response, movement, residual, shade);
    if (!hasDetail(first) || !hasDetail(before) || !hasDetail(quietBefore) || !hasDetail(quietAfter) ||
        !hasDetail(driven) || !hasDetail(released) || !hasDetail(coast) || !hasDetail(unshadowed) ||
        !hasDetail(shadowed) || response < noise + .01 || movement < .01 || residual < .01 || shade < .01) {
        qCritical() << "Expected nonblank frames, audio response, continuing motion and a visible shadow response";
        return 1;
    }

    // A detached window owns a different graphics device. Move the live
    // simulation there and back without letting the simulation clock advance.
    const auto continuous = [&](const char *action, const QImage &image) {
        const double delta = changed(shadowed, image);
        fprintf(stderr, "Changed pixels after %s: %.3f%%\n", action, delta);
        if (image.size() != shadowed.size() || !hasDetail(image) || delta > .1) {
            qCritical() << "Lost simulation continuity after" << action;
            return false;
        }
        return true;
    };
    {
        QWidget detachedHost;
        Canvas detached(&detachedHost);
        if (!expose(detached, canvas.size()) || !resizeCanvas(detached, canvas.size()))
            return 1;
        detached.takeTransitionFrom(&canvas);
        if (!continuous("detach", sample(detached, 78, {})) || !detached.goldSupported())
            return 1;
        canvas.takeTransitionFrom(&detached);
        if (!continuous("dock", sample(canvas, 78, {})))
            return 1;
    }

    // Reveal terrain beyond the padded 16:9 view, then recover the same
    // particles and lighting in the original view.
    const QSize original = canvas.size();
    const QSize wide(original.width(), qRound(original.width() * 9. / 32.));
    if (!resizeCanvas(canvas, wide))
        return 1;
    const auto expanded = sample(canvas, 78, {});
    if (!checkSize(canvas, wide * canvas.devicePixelRatioF(), expanded.size()))
        return 1;
    const int edge = expanded.width() / 8;
    if (!hasDetail(expanded.copy(0, 0, edge, expanded.height())) ||
        !hasDetail(expanded.copy(expanded.width() - edge, 0, edge, expanded.height()))) {
        qCritical() << "Expected terrain detail along both sides of the ultrawide view";
        return 1;
    }
    if (!resizeCanvas(canvas, original))
        return 1;
    if (!continuous("resize", sample(canvas, 78, {})))
        return 1;

    // Each paint contributes independently. Changing the colors at a fixed
    // instant must leave the shape and positions of both sheets intact.
    const auto originalLook = look;
    for (auto *color : {&look.color, &look.second, &look.third}) {
        *color = QColor("#04fda3");
        const auto dyed = sample(canvas, 78, {});
        if (!hasDetail(dyed) || changed(shadowed, dyed) < .1) {
            fprintf(stderr, "A liquid paint channel was missing\n");
            return 1;
        }
        look = originalLook;
    }
    if (!continuous("recoloring", sample(canvas, 78, {})))
        return 1;
    look.marbling = 0.f;
    if (changed(shadowed, sample(canvas, 78, {})) < .1) {
        qCritical() << "Marbling had no visible effect";
        return 1;
    }
    look = originalLook;
    if (!continuous("adjusting marbling", sample(canvas, 78, {})))
        return 1;

    look.cameraTravel = 0.f;
    const auto fixed = sample(canvas, 78, {});
    look.cameraTravel = 1.f;
    if (changed(fixed, sample(canvas, 78, {})) < 1.) {
        qCritical() << "Camera travel left the landscape stationary";
        return 1;
    }
    look = originalLook;
    if (!continuous("returning the camera", sample(canvas, 78, {})))
        return 1;

    // Rack focus without advancing the paint. Closing the aperture must
    // remove any dependence on the focus plane, including on the flecks.
    {
        const auto lens = [&](float focus, float aperture) {
            look.focusDistance = focus;
            look.aperture = aperture;
            return sample(canvas, 78, {});
        };
        const auto sharpGlass = lens(0.f, 0.f);
        const auto sharpBed = lens(1.f, 0.f);
        if (!hasDetail(sharpGlass) || sharpGlass != sharpBed) {
            qCritical() << "Focus changed the frame with the aperture closed";
            return 1;
        }
        const auto glass = lens(0.f, 1.f);
        const auto bed = lens(1.f, 1.f);
        const double focusDelta = changed(glass, bed);
        fprintf(stderr, "Changed pixels after shifting focus at full aperture: %.3f%%\n", focusDelta);
        if (!hasDetail(glass) || !hasDetail(bed) || focusDelta < .1) {
            qCritical() << "Expected distinct glass and riverbed focus at full aperture";
            return 1;
        }
    }
    look = originalLook;
    if (!continuous("restoring focus and aperture", sample(canvas, 78, {})))
        return 1;
    look.values[terrainSeed] += 1;
    const auto regenerated = sample(canvas, 78, {});
    const double terrain = changed(shadowed, regenerated);
    fprintf(stderr, "Changed pixels after terrain seed change: %.3f%%\n", terrain);
    if (!hasDetail(regenerated) || terrain < 1.) {
        qCritical() << "Expected new terrain after changing the seed";
        return 1;
    }
    // Each profile has its own geometry, circulation and particle inlets.
    auto previous = regenerated;
    for (int id = 1; id <= 4; ++id) {
        look.landscape = id;
        look.relief = id == 2 ? 0.f : 1.f;
        const auto start = sample(canvas, 79, {});
        auto end = start;
        for (int tick = 80; tick <= 90; ++tick)
            end = sample(canvas, tick, signalAt(tick));
        if (!hasDetail(start) || !hasDetail(end) || changed(start, end) < .1 ||
            (id > 1 && changed(start, previous) < 3.)) {
            qCritical() << "Missing independent scene or motion for landscape" << id;
            return 1;
        }
        previous = start;
    }
    return 0;
}

int capture(Canvas &canvas, const Visual &scene, const Look &look, QSize requested, const QDir &dir, int steps,
            int stride) {
    if (!dir.mkpath(".") || !dir.entryList({"frame-*.png"}, QDir::Files).isEmpty()) {
        qCritical() << "Choose a writable directory without existing frame-*.png files" << dir.path();
        return 1;
    }
    // Exports advance in fixed steps and wait for PNG writes. Keep the
    // full-sized render target behind a small, clearly labelled progress
    // window so a slow export can't be mistaken for live playback.
    QLabel progress(canvas.window());
    progress.setAutoFillBackground(true);
    progress.setAlignment(Qt::AlignCenter);
    progress.setGeometry(canvas.window()->rect());
    progress.show();
    const int count = 1 + (steps - 1) / stride;
    int output = 0;
    QSize pixels;
    for (int i = 0; i < steps; ++i) {
        if (i % stride == 0)
            progress.setText(QString("Gold Rivers · Offline capture\n%1 × %2  ·  Frame %3 of %4")
                                 .arg(requested.width()).arg(requested.height()).arg(output + 1).arg(count));
        const auto image = renderStep(canvas, scene, look, signalAt(i), i);
        if (image.isNull() || !canvas.goldSupported()) {
            fprintf(stderr, "Gold Rivers capture failed at step %d, supported %d\n", i, canvas.goldSupported());
            return 1;
        }
        if (!i) {
            pixels = image.size();
            if (!checkSize(canvas, requested, pixels))
                return 1;
        } else if (image.size() != pixels) {
            fprintf(stderr, "Gold Rivers changed resolution at step %d to %d x %d\n", i, image.width(), image.height());
            return 1;
        }
        if (i % stride)
            continue;
        const auto path = dir.filePath(QString("frame-%1.png").arg(output++, 6, 10, QChar('0')));
        if (!image.save(path, "PNG", 95)) {
            qCritical() << "Failed to save" << path;
            return 1;
        }
    }
    fprintf(stderr, "Saved %d PNGs at %.3f fps in %s\n", output, double(stepsPerSecond) / stride, qPrintable(dir.path()));
    return 0;
}

// Wait for each actual widget render. A framebuffer grab would force a
// synchronous redraw and hide scheduling delays. This measures Qt callbacks,
// not compositor presentation or isolated GPU execution time.
int benchmark(Canvas &canvas, const Visual &scene, Look look, QSize requested) {
    constexpr int warmup = 60, samples = 180;
    // Verify the target before connecting any timing callbacks.
    if (!checkSize(canvas, requested, renderStep(canvas, scene, look, {}, 0).size()) || !canvas.goldSupported())
        return 1;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(canvas.quickWindow(), &QQuickWindow::afterRendering, &loop, &QEventLoop::quit, Qt::QueuedConnection);
    QElapsedTimer timer;
    for (int lighting : {0, 1}) {
        look.values[shadows] = lighting;
        std::vector<double> intervals;
        double total = 0;
        timer.start();
        for (int n = 0; n < warmup + samples; ++n) {
            const int step = lighting * (warmup + samples) + n;
            canvas.present(scene, look, signalAt(n), step / float(stepsPerSecond));
            timeout.start(5000);
            loop.exec();
            if (!timeout.isActive() || !canvas.goldSupported()) {
                qCritical() << "Gold Rivers failed to render or timed out at step" << step;
                return 1;
            }
            timeout.stop();
            const double ms = timer.nsecsElapsed() / 1.e6;
            timer.restart();
            if (n >= warmup) {
                intervals.push_back(ms);
                total += ms;
            }
        }
        std::sort(intervals.begin(), intervals.end());
        fprintf(stderr, "Shadows %s, %d intervals, %.1f fps, median %.2f ms, p95 %.2f ms, max %.2f ms\n",
                lighting ? "on" : "off", samples, samples * 1000 / total, intervals[samples / 2],
                intervals[samples * 95 / 100 - 1], intervals.back());
    }
    return 0;
}
} // namespace

int main(int argc, char **argv) {
    if (!qEnvironmentVariableIsSet("DISPLAY") && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) {
        qWarning() << "Gold Rivers requires a graphical session";
        return 77;
    }
    QApplication app(argc, argv);
    QCommandLineParser args;
    args.addHelpOption();
    args.addOptions({{"capture", "Save numbered PNGs in this directory.", "directory"},
                     {"palette", "Liquid paint palette in Settings order (1-6).", "number", "1"},
                     {"landscape", "1 channel, 2 flat sheet, 3 delta, 4 suspended gold.", "number"},
                     {"seed", "Use this terrain seed (0-999).", "number"},
                     {"focus", "Focus distance from the glass (0) to the bed (1).", "distance"},
                     {"aperture", "Depth of field blur from off (0) to maximum (1).", "amount"},
                     {"benchmark", "Measure widget render intervals with shadows off and on."},
                     {"width", "Target width in physical pixels.", "width"},
                     {"height", "Target height in physical pixels.", "height"},
                     {"frames", "Number of 1/60 s simulation steps for capture.", "count", "480"},
                     {"stride", "Save every Nth step in capture mode.", "N", "2"}});
    args.process(app);
    const bool bench = args.isSet("benchmark"), save = args.isSet("capture");
    const auto dimension = [&](const QString &key, int fallback) {
        return args.isSet(key) ? args.value(key).toInt() : fallback;
    };
    const int width = dimension("width", bench ? 3840 : save ? 1920 : 640);
    const int height = dimension("height", bench ? 2160 : save ? 1080 : 360);
    const int steps = args.value("frames").toInt(), stride = args.value("stride").toInt();
    if ((bench && save) || width < 1 || height < 1 || width > 8192 || height > 8192 || steps < 1 || stride < 1 ||
        (save && args.value("capture").isEmpty()))
        args.showHelp(2);
    const int index = Viz::findVisual("Gold Rivers");
    if (index < 0 || Viz::catalog().at(index).controls.size() <= shadows ||
        Viz::catalog().at(index).controls.at(terrainSeed).name != "Terrain seed" ||
        Viz::catalog().at(index).controls.at(shadows).name != "Shadows" || Viz::catalog().at(index).presets.isEmpty()) {
        qCritical() << "Missing Gold Rivers or its terrain and shadow controls";
        return 1;
    }
    const auto &scene = Viz::catalog().at(index);
    auto look = scene.presets.first();
    const auto paints = Viz::paintPalettes(look);
    const int palette = args.value("palette").toInt();
    if (palette < 1 || palette > paints.size())
        args.showHelp(2);
    paints.at(palette - 1).apply(look);
    for (const auto &name : {QString("seed"), QString("landscape")}) {
        if (!args.isSet(name))
            continue;
        bool ok;
        const int n = args.value(name).toInt(&ok);
        if (!ok || (name == "seed" ? n < 0 || n > 999 : n < 1 || n > 4))
            args.showHelp(2);
        if (name == "seed")
            look.values[terrainSeed] = n;
        else
            look.landscape = n;
    }
    const auto lensOption = [&](const QString &name, float &value) {
        if (!args.isSet(name))
            return;
        bool ok = false;
        const float input = args.value(name).toFloat(&ok);
        if (!ok || !std::isfinite(input) || input < 0.f || input > 1.f)
            args.showHelp(2);
        value = input;
    };
    lensOption("focus", look.focusDistance);
    lensOption("aperture", look.aperture);
    Viz::Canvas::configureGraphics();
    // Exercise an embedded canvas, just like the panel. The compositor owns
    // the outer window geometry but does not constrain the test framebuffer.
    QWidget host;
    Viz::Canvas canvas(&host);
    // A Wayland surface receives its fractional scale when it is mapped.
    if (!expose(canvas, QSize(640, 360)))
        return 1;
    const qreal scale = canvas.devicePixelRatioF();
    const QSize logical(qRound(width / scale), qRound(height / scale));
    host.resize(save ? QSize(400, 84) : logical);
    if (!resizeCanvas(canvas, logical))
        return 1;
    if (!canvas.goldSupported()) {
        qWarning() << "Gold Rivers requires a graphics backend with compute support";
        return 77;
    }
    const QSize requested(width, height);
    if (bench)
        return benchmark(canvas, scene, look, requested);
    if (save)
        return capture(canvas, scene, look, requested, QDir(args.value("capture")), steps, stride);
    const int result = exercise(canvas, scene, look, requested);
    if (!canvas.goldSupported()) {
        qCritical() << "Gold Rivers renderer failed during the motion check";
        return 1;
    }
    return result;
}
