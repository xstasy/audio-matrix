// Manual preview only. Use the running Media bus and the normal visualizer UI.
#include "audio_session.h"
#include "visual_canvas.h"
#include "visual_paint.h"
#include "visualizer.h"
#include <QAbstractButton>
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cstdio>
#include <limits>

namespace {
constexpr int media = 1;

class MediaStats final : public QObject {
  public:
    explicit MediaStats(AudioSession &audio) : session(audio) {
        qApp->installEventFilter(this);
        connect(&timer, &QTimer::timeout, this, &MediaStats::report);
        timer.start(3000);
        elapsed.start();
    }

    void report() {
        const auto pixels = canvas ? canvas->size() * canvas->devicePixelRatioF() : QSize();
        const auto field = canvas ? canvas->goldFieldSize() : QSize();
        const auto output = canvas ? canvas->goldOutputSize() : QSize();
        const auto api = canvas ? canvas->quickWindow()->rendererInterface()->graphicsApi()
                                : QSGRendererInterface::Unknown;
        const auto backend = api == QSGRendererInterface::Vulkan ? "Vulkan" :
                             api == QSGRendererInterface::OpenGL ? "OpenGL" : "other";
        fprintf(stderr, "bus_media %.2f s  visualAvailable=%d  maxLevel=%.4f  maxBeat=%.4f  maxPeak=%.4f"
                        "  renderedFrames=%d  goldSupported=%d  backend=%s  canvas=%dx%d  output=%dx%d  field=%dx%d\n",
                elapsed.restart() / 1000., session.visualAvailable(media), level, beat, peak, frames,
                canvas && canvas->goldSupported(), backend, pixels.width(), pixels.height(),
                output.width(), output.height(), field.width(), field.height());
        frames = 0;
        level = beat = peak = 0;
    }

  private:
    bool eventFilter(QObject *object, QEvent *event) override {
        // Fullscreen and detached views create their own Quick windows.
        if (event->type() == QEvent::Show) {
            if (auto *view = dynamic_cast<Viz::Canvas *>(object)) {
                canvas = view;
                connect(view->quickWindow(), &QQuickWindow::afterRendering, this, &MediaStats::sample,
                        Qt::ConnectionType(Qt::QueuedConnection | Qt::UniqueConnection));
            }
        }
        return false;
    }

    void sample() {
        ++frames;
        const auto frame = session.visualFrame();
        level = std::max(level, frame.level);
        beat = std::max(beat, frame.beat);
        peak = std::max({peak, frame.peakL, frame.peakR});
    }

    AudioSession &session;
    QPointer<Viz::Canvas> canvas;
    QTimer timer;
    QElapsedTimer elapsed;
    int frames = 0;
    float level = 0, beat = 0, peak = 0;
};
} // namespace

int main(int argc, char **argv) {
    // Redirect both lookup scopes before the first settings object is created.
    QTemporaryDir config;
    if (!config.isValid()) {
        fprintf(stderr, "Could not create temporary visualizer settings\n");
        return 1;
    }
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, config.path());
    QSettings::setPath(QSettings::NativeFormat, QSettings::SystemScope, config.path());
    QApplication app(argc, argv);
    QCommandLineParser args;
    args.addHelpOption();
    args.addOption({"seconds", "Close the preview after this many seconds.", "n"});
    args.addOption({"palette", "Liquid paint palette in Settings order (1-6). Use 5 for Garnet · Copper · Pearl.", "number", "1"});
    args.addOption({"landscape", "1 channel, 2 flat sheet, 3 delta, 4 suspended gold.", "number"});
    args.addOption({"fullscreen", "Start in the visualizer's fullscreen view. Press Escape to return."});
    args.process(app);
    const int seconds = args.value("seconds").toInt();
    if (args.isSet("seconds") && (seconds < 1 || seconds > std::numeric_limits<int>::max() / 1000))
        args.showHelp(2);

    const int gold = Viz::findVisual("Gold Rivers");
    if (gold < 0) {
        fprintf(stderr, "This build does not include Gold Rivers\n");
        return 1;
    }
    {
        Viz::Settings settings;
        settings.select(gold);
        const auto palettes = Viz::paintPalettes(settings.look);
        const int palette = args.value("palette").toInt();
        if (palette < 1 || palette > palettes.size())
            args.showHelp(2);
        palettes.at(palette - 1).apply(settings.look);
        if (args.isSet("landscape")) {
            settings.look.landscape = args.value("landscape").toInt();
            if (settings.look.landscape < 1 || settings.look.landscape > 4)
                args.showHelp(2);
        }
        fprintf(stderr, "Liquid paint: %s, marbling %.2f\n", qPrintable(palettes.at(palette - 1).name),
                settings.look.marbling);
        settings.mix().ids = {"bus_media"};
        settings.setTrackStyle(Viz::TrackStyle::Off);
        settings.save();
    }
    Viz::Canvas::configureGraphics();
    AudioSession session;
    session.setMetersVisible(false);
    session.bindEndpoint(media, "bus_media");
    MediaStats stats(session);
    Viz::Page page(&session);
    page.setSources({{"bus_media", "Media", media, {}}});
    page.setWindowTitle("Gold Rivers · Media · Audio Matrix");
    page.resize(1280, 720);
    session.start();
    page.show();
    if (args.isSet("fullscreen")) {
        auto *full = page.findChild<QAbstractButton *>("visualFullscreen");
        if (!full)
            return 1;
        QTimer::singleShot(350, full, &QAbstractButton::click);
    }
    fprintf(stderr, "Gold Rivers listening only to bus_media.monitor. Settings are temporary.\n");
    if (seconds)
        QTimer::singleShot(seconds * 1000, &app, &QCoreApplication::quit);
    const int status = app.exec();
    stats.report();
    return status;
}
