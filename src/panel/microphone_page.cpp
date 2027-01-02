#include "filter_pages.h"
#include "deep_download.h"
#include "cue_dialog.h"
#include "equalizer.h"
#include "filter_settings.h"
#include "audio_session.h"
#include "../voice/voice_gate.h"

#include <QtWidgets>

namespace {
void applySettings(FilterSettings &settings, const QString &node) {
    settings.sync();
    if (!settings.apply(node))
        QToolTip::showText(QCursor::pos(), "Could not apply changes. Check Audio Matrix.");
}
} // namespace

QWidget *microphonePage(FilterSettings &settings, AudioSession *audio) {
    auto save = [&settings](const QString &node, const QString &key, double value) {
        settings.setValue(node, key, value);
        applySettings(settings, node);
    };
    auto slider = [&](QVBoxLayout *l, const QString &node, QString name, QString key, int lo, int hi,
                      int def, QString unit = " dB") {
        auto row = new QHBoxLayout;
        l->addLayout(row);
        auto label = new QLabel(name);
        label->setMinimumWidth(label->fontMetrics().horizontalAdvance("Threshold"));
        row->addWidget(label);
        auto s = new QSlider(Qt::Horizontal);
        row->addWidget(s, 1);
        s->setRange(lo, hi);
        auto v = new QLabel;
        v->setMinimumWidth(v->fontMetrics().horizontalAdvance("−75 dB"));
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row->addWidget(v);
        s->setValue(settings.value(node, key, def).toInt());
        v->setText(QString::number(s->value()) + unit);
        auto t = new QTimer(s);
        t->setSingleShot(true);
        QObject::connect(s, &QSlider::valueChanged, [=](int x) {
            v->setText(QString::number(x) + unit);
            t->start(55);
        });
        QObject::connect(t, &QTimer::timeout, [=] { save(node, key, s->value()); });
        QObject::connect(s, &QSlider::sliderReleased, [=] {
            t->stop();
            save(node, key, s->value());
        });
        return s;
    };

    const QString node = "voice_in";
    auto page = new QWidget;
    auto root = new QVBoxLayout(page);
    auto bar = new QHBoxLayout;
    root->addLayout(bar);

    // Only the graph shares its width with the microphone controls.
    auto effects = new QWidget;
    effects->setObjectName("micEffects");
    effects->setStyleSheet("#micEffects QGroupBox { margin-top: 11px; padding: 7px 9px 4px; }");
    auto layout = new QVBoxLayout(effects);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto editor = new eq::Editor(settings, eq::VoiceMic, bar, {}, effects);
    if (audio)
        QObject::connect(audio, &AudioSession::metersUpdated, editor, &eq::Editor::updateMeters);
    root->addWidget(editor, 1);

    auto suppression = new QGroupBox("Noise suppression");
    layout->addWidget(suppression);
    auto controls = new QVBoxLayout(suppression);
    auto r = new QHBoxLayout;
    controls->addLayout(r);
    auto engine = new QComboBox;
    const auto config = std::make_shared<cues::Settings>(cues::restoreMic(settings));
    engine->addItems({"RNNoise", "DeepFilterNet", "Vocal Cues"});
    r->addWidget(engine);
    engine->setCurrentIndex(config->enabled ? 2 : settings.value(node, "eq/deep", false).toBool());
    auto cb = new QComboBox;
    cb->addItems({"Off", "Light", "Strong"});
    r->addWidget(cb);
    auto button = new QPushButton("Settings");
    r->addWidget(button);
    cb->setCurrentIndex(qRound(settings.value(node, "mic_noise", 1).toDouble() * 2));
    auto status = new QLabel;
    status->setWordWrap(true);
    controls->addWidget(status);
    auto download = new DeepFilterDownload(page);
    auto active = [] { auto c = cues::control(); return c ? c->model() : -3; };
    auto check = [=] {
        button->setVisible(config->enabled);
        cb->setVisible(!config->enabled);
        auto b = eq::shared();
        // PipeWire releases the processor when capture is suspended.
        // A pending selection is valid before the next client connects.
        const bool failed = b && __atomic_load_n(&b->ready, __ATOMIC_ACQUIRE) < 0;
        QString message;
        if (engine->currentIndex() == 1 || (config->enabled && config->background == cues::Filter::Deep)) {
            if (download->active())
                message = "Downloading DeepFilterNet…";
            else if (!download->error().isEmpty())
                message = download->error() + " Select DeepFilterNet again to retry.";
            else if (!download->installed())
                message = download->supported() ? "Select DeepFilterNet to install it." :
                                                 "DeepFilterNet needs a compatible local plugin.";
            else if (failed && (config->enabled || cb->currentIndex() != 0))
                message = "DeepFilterNet failed to load. RNNoise is active.";
        }
        if (config->enabled && active() <= -2)
            message = cues::modelStatus(active());
        if (message.isEmpty() && !b)
            message = "Audio controls disconnected";
        status->setText(message);
        status->setVisible(!message.isEmpty());
    };
    download->changed = check;
    cues::bindDialog(button, "Mic", true, download, [config] { return *config; },
        [=, &settings](cues::Settings next) {
            *config = next;
            cues::saveMic(settings, next);
            check();
        }, active);
    auto timer = new QTimer(page);
    QObject::connect(timer, &QTimer::timeout, page, check);
    timer->start(1000);
    check();
    QObject::connect(engine, &QComboBox::activated, page, [=, &settings](int i) {
        config->enabled = i == 2;
        if (!config->enabled) {
            if (auto dialog = button->findChild<QDialog *>("vocalCues")) dialog->close();
            if (auto b = eq::shared())
                __atomic_store_n(&b->deep, i, __ATOMIC_RELEASE);
            settings.setValue(node, "eq/deep", i);
        }
        cues::saveMic(settings, *config);
        if (i == 1 || (config->enabled && config->background == cues::Filter::Deep))
            download->start();
        else
            download->cancel();
        check();
    });
    QObject::connect(cb, &QComboBox::currentIndexChanged, page, [=](int i) {
        save(node, "mic_noise", i * .5);
        check();
    });

    auto voice = new QGroupBox("Voice gate");
    voice->setObjectName("micVoiceGate");
    voice->setCheckable(true);
    voice->setChecked(settings.value(node, "mic_vad", 0).toInt());
    layout->addWidget(voice);
    auto voiceLayout = new QVBoxLayout(voice);
    auto threshold = slider(voiceLayout, node, "Threshold", "mic_vadThreshold", 0,
                            voice::VoiceGate::maxPercent, voice::VoiceGate::defaultPercent, "%");
    threshold->setAccessibleName("Voice gate speech threshold");
    voice->setToolTip("Mute breathing between phrases. Lower the speech threshold if quiet words cut out. "
                      "With noise suppression off, Voice gate adds 20 ms of delay.");
    QObject::connect(voice, &QGroupBox::toggled, page, [=, &settings](bool enabled) {
        // Send both values even on first use or before the slider timer fires.
        settings.setValue(node, "mic_vadThreshold", threshold->value());
        save(node, "mic_vad", enabled);
    });

    // A deferred AppImage upgrade can leave an older filter running. Probe its
    // actual controls, since the plugin on disk may already be the new one.
    auto pending = new QLabel("Saved. Voice gate will activate after the audio service restarts.");
    pending->setObjectName("voiceGatePending");
    pending->setWordWrap(true);
    pending->hide();
    voiceLayout->addWidget(pending);
    auto probe = new QProcess(voice);
    auto checkVoice = [=] {
        if (!voice->isChecked())
            pending->hide();
        else if (probe->state() == QProcess::NotRunning)
            probe->start("pw-cli", {"enum-params", node, "Props"});
    };
    QObject::connect(probe, &QProcess::finished, voice, [=] {
        const auto props = probe->readAllStandardOutput();
        pending->setVisible(voice->isChecked() && props.contains("\"mic:noise\"") &&
                            !props.contains("\"mic:vadThreshold\""));
    });
    QObject::connect(voice, &QGroupBox::toggled, page, checkVoice);
    if (audio)
        QObject::connect(audio, &AudioSession::captureDevicesChanged, page, checkVoice);
    checkVoice();

    auto section = [&](QString title, QString key) {
        auto box = new QGroupBox(title);
        box->setCheckable(true);
        box->setChecked(settings.value(node, key, 1).toInt());
        layout->addWidget(box);
        QObject::connect(box, &QGroupBox::toggled, [=](bool b) { save(node, key, b); });
        return new QVBoxLayout(box);
    };
    slider(section("Noise gate", "mic_gate"), node, "Threshold", "mic_threshold", -75, -10, -40);
    auto comp = section("Compressor", "mic_compress");
    slider(comp, node, "Threshold", "mic_level", -50, 0, -18);
    slider(comp, node, "Ratio", "mic_ratio", 1, 12, 3, " : 1");
    slider(section("Limiter", "mic_limit"), node, "Ceiling", "mic_ceiling", -15, 0, -1);
    layout->addStretch(1);
    return page;
}
