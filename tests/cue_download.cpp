#include "../src/panel/cue_download.h"
#include "../src/voice/onnx_bundle.h"
#include "../src/voice/cue_processor.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QThread>
#define CHECK(x)                                                                                               \
    do {                                                                                                       \
        if (!(x))                                                                                              \
            qFatal("Failed at %d: %s", __LINE__, #x);                                                          \
    } while (0)
using namespace cues;
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir home;
    CHECK(home.isValid() && qputenv("XDG_DATA_HOME", home.path().toUtf8()));
    auto finish = [](Download &d) {
        QElapsedTimer clock;
        clock.start();
        while (d.active() && clock.elapsed() < 100000) {
            QCoreApplication::processEvents();
            QThread::msleep(2);
        }
        CHECK(!d.active());
    };
    auto scratch = home.filePath("bad");
    CHECK(QDir().mkpath(scratch));
    Download bad(nullptr, scratch);
    CHECK(!bad.installed() && !Detector(Model::Int8).ready());
    bad.start();
    bad.cancel();
    CHECK(!bad.active() && !bad.installed());
    bad.start();
    finish(bad);
    CHECK(!bad.error().isEmpty() && !bad.installed());
    QFile wrong(scratch + "/int8.onnx");
    CHECK(wrong.open(QIODevice::WriteOnly) && wrong.resize(bundle::files[0].size));
    wrong.close();
    bad.start();
    finish(bad);
    CHECK(bad.error().contains("SHA-256") && !bad.installed());
    CHECK(Download::shared() == Download::shared());
    Processor mic;
    Settings s;
    s.model = Model::Int8;
    s.enabled = true;
    auto feed = [&] {
        mic.begin(s);
        for (int i = 0; i < 960; ++i) {
            float x = 0;
            mic.feed(x);
            mic.render(x);
        }
        QThread::msleep(5);
    };
    for (int i = 0; i < 40 && mic.activeModel() < 0; ++i)
        feed();
    CHECK(mic.activeModel() == int(Model::Q8));
    if (argc < 2)
        return 0;
    Download good(nullptr, QString(argv[1]) == "--network" ? QString{} : QString::fromLocal8Bit(argv[1]));
    good.start();
    good.start();
    CHECK(good.active());
    s.model = Model::Fp16;
    finish(good);
    if (!good.error().isEmpty())
        qFatal("%s", qPrintable(good.error()));
    CHECK(good.installed());
    for (int i = 0; i < 300 && mic.activeModel() != int(Model::Fp16); ++i)
        feed();
    CHECK(mic.activeModel() == int(Model::Fp16));
    const auto revision = bundle::revision();
    bad.start();
    finish(bad);
    CHECK(bad.installed() && bundle::revision() == revision);
    CHECK(Detector(Model::Int8).ready() && Detector(Model::Fp16).ready());
    if (QString(argv[1]) == "--network")
        return 0;
    QFile damaged(QString::fromStdString((bundle::directory() / "int8.onnx").string()));
    CHECK(damaged.open(QIODevice::WriteOnly) && damaged.resize(bundle::files[0].size));
    damaged.close();
    s.model = Model::Int8;
    for (int i = 0; i < 200 && !(mic.activeModel() & LoadFailed); ++i)
        feed();
    CHECK(mic.activeModel() == (LoadFailed | int(Model::Fp16)));
    good.start();
    finish(good);
    CHECK(good.installed() && bundle::revision() != revision);
    for (int i = 0; i < 300 && mic.activeModel() != int(Model::Int8); ++i)
        feed();
    CHECK(mic.activeModel() == int(Model::Int8));
}
