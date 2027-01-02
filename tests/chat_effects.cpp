#include "../src/helpers/chat_host.h"
#include "../src/chat_settings.h"
#include "../src/eq.h"
#include "../src/panel/filter_settings.h"
#include "../src/panel/voice_controls.h"
#include <lv2/core/lv2.h>
#include <QTest>

#define CHECK(v)                                                                                               \
    do {                                                                                                       \
        if (!(v))                                                                                              \
            qFatal("%d: %s", __LINE__, #v);                                                                    \
    } while (0)
namespace {
struct Send {
    const LV2_Descriptor *d;
    LV2_Handle handle;
    float ports[12][480]{};
    Send(const LV2_Descriptor *descriptor, int id, unsigned rate = 48000)
        : d(descriptor), handle(d->instantiate(d, rate, "", nullptr)) {
        CHECK(handle);
        for (unsigned k = 0; k < 12; ++k)
            d->connect_port(handle, k, ports[k]);
        ports[4][0] = 1;
        ports[5][0] = id;
    }
    ~Send() { d->cleanup(handle); }
    float play(float x, unsigned frames = 480) {
        std::fill_n(ports[0], frames, x);
        std::fill_n(ports[1], frames, -x * .5f);
        d->run(handle, frames);
        for (int k : {2, 3})
            for (unsigned i = 0; i < frames; ++i)
                CHECK(std::isfinite(ports[k][i]));
        return ports[2][frames - 1];
    }
};
} // namespace
int main(int argc, char **argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid() && argc == 3);
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    qputenv("XDG_DATA_HOME", dir.path().toUtf8());
    qputenv("AUDIO_MATRIX_DEEP_PATH", argv[2]);
    QApplication app(argc, argv);
    app.setApplicationName("audio-matrix-helper");
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    FilterSettings store;
    chat::Host host;
    QLibrary plugin(argv[1]);
    auto descriptors = reinterpret_cast<LV2_Descriptor_Function>(plugin.resolve("lv2_descriptor"));
    CHECK(descriptors);
    auto d = descriptors(1);
    Send a0(d, 3), a1(d, 4), a2(d, 5), game(d, 0);
    QScopedPointer<QStackedWidget> stack(VoiceControls::chatOutputs(store));
    stack->show();
    for (int i = 0; i < 3; ++i) {
        auto page = stack->widget(i);
        CHECK(page->findChild<QComboBox *>("denoise")->currentData() == "off");
        for (auto key : {"gate", "limiter", "compressor"})
            CHECK(!page->findChild<QGroupBox *>(key)->isChecked());
    }
    CHECK(a0.play(.8f) == .8f && a1.play(.8f) == .8f && a2.play(.8f) == .8f);
    auto toggle = [&](int i, QString key, bool enabled) {
        stack->widget(i)->findChild<QGroupBox *>(key)->setChecked(enabled);
        host.refresh();
    };
    toggle(0, "limiter", true);
    stack->widget(0)->findChild<QGroupBox *>("limiter")->findChild<QDoubleSpinBox *>()->setValue(-6);
    toggle(1, "gate", true);
    toggle(2, "compressor", true);
    CHECK(std::abs(a0.play(.8f) - .501187f) < .0001f);
    CHECK(a1.play(.0002f) == 0.f);
    for (int k = 0; k < 30; ++k)
        a2.play(.8f);
    CHECK(a2.play(.8f) < .5f);
    CHECK(game.play(.8f) == .8f);
    toggle(0, "limiter", false);
    auto choose = [&](const char *name) {
        auto mode = stack->widget(0)->findChild<QComboBox *>("denoise");
        mode->setCurrentText(name);
        mode->activated(mode->currentIndex());
        host.refresh();
    };
    choose("RNNoise");
    CHECK(a0.play(.3f) == 0);
    choose("DeepFilterNet");
    for (int n = 0; n < 200 && chat::status(0)->error(); ++n)
        QTest::qWait(10);
    CHECK(!chat::status(0)->error());
    bool stereo = false;
    for (int k = 0; k < 100 && !stereo; ++k) {
        float y = a0.play(.3f);
        stereo = std::abs(y - .3f) < .00001f && std::abs(a0.ports[3][479] + .15f) < .00001f;
        QTest::qWait(6);
    }
    CHECK(stereo);
    choose("Vocal Cues");
    stack->widget(0)->findChild<QPushButton *>("cueSettings")->click();
    QPointer<QDialog> dialog = stack->findChild<QDialog *>("vocalCues");
    CHECK(dialog && dialog->windowTitle().endsWith("Chat · A0"));
    for (auto combo : dialog->findChildren<QComboBox *>()) {
        if (combo->accessibleName() == "Background filter")
            combo->setCurrentIndex(0);
        if (combo->accessibleName() == "Detection model")
            combo->setCurrentIndex(1);
    }
    for (auto button : dialog->findChildren<QRadioButton *>())
        if (button->text().startsWith("Buffered"))
            button->click();
    host.refresh();
    for (int n = 0; n < 8; ++n) {
        CHECK(a0.play(.3f) == 0);
        QTest::qWait(4);
    }
    CHECK(a0.play(.3f) == .3f);
    host.refresh();
    CHECK(chat::status(0)->active() == 1 && chat::status(1)->active() == -1);
    a0.ports[4][0] = 0;
    CHECK(a0.play(.6f) == 0);
    a0.ports[4][0] = 1;
    for (int k = 0; k < 8; ++k)
        CHECK(a0.play(.1f) == 0);
    eq::flushBus(1);
    CHECK(a0.play(.2f) == 0);
    stack->setCurrentIndex(2);
    CHECK(!dialog || !dialog->isVisible());
    stack.reset(VoiceControls::chatOutputs(store));
    CHECK(stack->widget(0)->findChild<QComboBox *>("denoise")->currentText() == "Vocal Cues");
    CHECK(stack->widget(1)->findChild<QGroupBox *>("gate")->isChecked());
    CHECK(stack->widget(2)->findChild<QGroupBox *>("compressor")->isChecked());
    CHECK(!store.value("voice_in", "cues/config").isValid());
    choose("Off");
    CHECK(a0.play(.75f) == .75f);
    toggle(0, "limiter", true);
    for (unsigned rate : {44100, 88200, 96000, 192000}) {
        Send send(d, 3, rate);
        send.play(.8f);
        host.refresh();
        for (int k = 0; k < 30; ++k) {
            send.play(.8f, 257);
            for (int i = 0; i < 257; ++i)
                CHECK(std::abs(send.ports[2][i]) <= .501188f);
        }
        CHECK(std::abs(send.play(.8f, 257) - .501187f) < .005f);
        CHECK(std::abs(send.ports[3][256] + .4f) < .005f);
    }
}
