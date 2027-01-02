#include "voice_controls.h"
#include "cue_dialog.h"
#include "deep_download.h"
#include "filter_settings.h"
#include "../chat_settings.h"

namespace VoiceControls {
QWidget *create(const QString &voice, Read profile, Write set, std::function<int()> active, int output) {
    auto *page = new QWidget;
    auto *root = new QVBoxLayout(page);
    auto *group = new QGroupBox("Noise suppression");
    auto *form = new QFormLayout(group);
    auto *mode = new QComboBox;
    mode->setObjectName("denoise");
    mode->addItem("Off", "off");
    mode->addItem("RNNoise", "rnnoise");
    mode->addItem("DeepFilterNet", "deep");
    mode->addItem("Vocal Cues", "cues");
    auto read = [profile] { return cues::decode(profile()["vocalCues"].toObject()); };
    mode->setCurrentIndex(mode->findData(read().enabled ? "cues" : profile()["denoise"].toString()));
    auto *row = new QHBoxLayout;
    auto *button = new QPushButton("Settings");
    row->addWidget(mode, 1);
    row->addWidget(button);
    form->addRow("Engine", row);
    auto *download = new DeepFilterDownload(page);
    auto *info = new QLabel;
    info->setWordWrap(true);
    info->setTextFormat(Qt::PlainText);
    form->addRow(info);
    auto check = [=] {
        QString message;
        button->setVisible(read().enabled);
        if ((mode->currentData() == "deep" || (read().enabled && read().background == cues::Filter::Deep)) &&
            !download->installed()) {
            if (!download->error().isEmpty())
                message = download->error() + " Select DeepFilterNet again to retry.";
            else if (download->active())
                message = "Downloading DeepFilterNet…";
            else
                message = download->supported() ? "Select DeepFilterNet to download it."
                                                : "A local DeepFilterNet plugin is required.";
        }
        if (output >= 0 && chat::enabled(profile())) {
            auto status = chat::status(output);
            if (!status || status->active() == -3)
                message = "Saved. Restart the audio graph to activate Chat effects.";
            else if (status->error() == 2)
                message = "Sample rate conversion unavailable. Chat effects bypassed.";
            else if (status->error() && message.isEmpty())
                message = status->active() == -2 ? cues::modelStatus(-2)
                                                 : "DeepFilterNet unavailable. Using RNNoise.";
        }
        info->setText(message);
        info->setVisible(!message.isEmpty());
    };
    download->changed = check;
    auto save = [=](const cues::Settings &config) {
        set("vocalCues", cues::encode(config));
        check();
    };
    cues::bindDialog(button, voice, false, download, read, save, active);
    QObject::connect(mode, &QComboBox::activated, page, [=] {
        auto config = read();
        const bool enabled = mode->currentData() == "cues";
        if (!enabled) {
            if (auto dialog = button->findChild<QDialog *>("vocalCues"))
                dialog->close();
            set("denoise", mode->currentData().toString());
        }
        if (enabled != config.enabled) {
            config.enabled = enabled;
            save(config);
        }
        if (mode->currentData() == "deep" || (enabled && config.background == cues::Filter::Deep))
            download->start();
        check();
    });
    check();
    root->addWidget(group);
    auto section = [&](const QString &title, const QString &key) {
        auto *box = new QGroupBox(title);
        box->setObjectName(key);
        box->setCheckable(true);
        box->setChecked(profile()[key].toBool());
        QObject::connect(box, &QGroupBox::toggled, page, [=](bool enabled) { set(key, enabled); });
        root->addWidget(box);
        return new QFormLayout(box);
    };
    auto level = [=](QFormLayout *form, QString key, QString title, int lo, int hi, QString unit = " dB") {
        auto *control = new Level(title, lo, hi, profile()[key].toDouble(), unit);
        control->setObjectName(key);
        control->changed = [=](double value) { set(key, value); };
        form->addRow(title, control);
    };
    level(section("Noise gate", "gate"), "gateDb", "Threshold", -75, -10);
    auto *compression = section("Compressor", "compressor");
    level(compression, "threshold", "Threshold", -50, 0);
    level(compression, "ratio", "Ratio", 1, 12, " : 1");
    if (output < 0)
        level(section("Normalization", "normalize"), "target", "Target", -40, -5, " LUFS");
    level(section("Limiter", "limiter"), "ceiling", "Ceiling", -15, 0);
    root->addStretch(1);
    if (output >= 0) {
        page->setObjectName("chatEffects" + QString::number(output));
        page->setStyleSheet("QGroupBox { margin-top: 11px; padding: 7px 9px 4px; }");
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(6);
        auto timer = new QTimer(page);
        QObject::connect(timer, &QTimer::timeout, page, check);
        timer->start(750);
    }
    return page;
}

QStackedWidget *chatOutputs(FilterSettings &settings) {
    auto stack = new QStackedWidget;
    for (int output = 0; output < 3; ++output) {
        const QString node = chat::key(output).section('/', 0, 0);
        auto stored =
            std::make_shared<QJsonObject>(chat::profile(settings.value(node, "chat/effects").toByteArray()));
        auto read = [stored] { return *stored; };
        auto write = [stored, node, output, &settings](const QString &key, const QJsonValue &value) {
            if (stored->value(key) == value)
                return;
            (*stored)[key] = value;
            settings.setValue(node, "chat/effects", QJsonDocument(*stored).toJson(QJsonDocument::Compact));
            if (!settings.sync()) {
                QToolTip::showText(QCursor::pos(), "Could not save Chat effects.");
                return;
            }
            if (auto slot = chat::status(output))
                slot->notify();
        };
        auto active = [output] {
            auto s = chat::status(output);
            return s ? s->active() : -3;
        };
        stack->addWidget(create(QString("Chat · A%1").arg(output), read, write, active, output));
    }
    QObject::connect(stack, &QStackedWidget::currentChanged, stack, [stack](int current) {
        for (int i = 0; i < stack->count(); ++i)
            if (i != current)
                if (auto dialog = stack->widget(i)->findChild<QDialog *>("vocalCues"))
                    dialog->close();
    });
    return stack;
}
} // namespace VoiceControls
