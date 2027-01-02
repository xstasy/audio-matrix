#include "cue_dialog.h"
#include "deep_download.h"
#include "cue_download.h"
#include <QtWidgets>

namespace cues {
namespace {
const QStringList models{"Native Q8", "Native Q4", "ONNX INT8", "ONNX FP16"};
struct Row {
    Class id;
    const char *label;
};
constexpr Row rows[] = {{Cough, "Coughing"},         {Breathing, "Breathing"},    {Sneeze, "Sneezing"},
                        {Sniff, "Sniffing"},         {Throat, "Throat clearing"}, {Sigh, "Sighing"},
                        {Laughter, "Laughter"},      {Music, "Music or singing"}, {Crying, "Crying or sobbing"},
                        {Alert, "Non-speech alerts"}};
} // namespace
QString modelStatus(int model) {
    if (model == -3)
        return "Saved. Waiting for a compatible audio processor. A running older service needs a restart.";
    if (model == -2)
        return "Detector unavailable. Selective suppression is bypassed.";
    if (model < 0)
        return "Waiting for audio…";
    return (model & LoadFailed ? QString("Model load failed. ") : QString()) + "Active model · " +
           models.value(model & (LoadFailed - 1));
}
void bindDialog(QPushButton *button, QString voice, bool mic, DeepFilterDownload *download,
                std::function<Settings()> read, std::function<void(Settings)> save,
                std::function<int()> active) {
    button->setObjectName("cueSettings");
    button->setAccessibleName("Vocal Cues settings for " + voice);
    QObject::connect(button, &QPushButton::clicked, button, [=] {
        if (auto existing = button->findChild<QDialog *>("vocalCues")) {
            existing->showNormal();
            existing->raise();
            existing->activateWindow();
            return;
        }
        auto dialog = new QDialog(button);
        dialog->setObjectName("vocalCues");
        dialog->setWindowTitle("Vocal Cues · " + voice);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        auto root = new QVBoxLayout(dialog);
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto body = new QWidget;
        scroll->setWidget(body);
        root->addWidget(scroll);
        auto layout = new QVBoxLayout(body);
        auto fields = new QGridLayout;
        layout->addLayout(fields);
        auto combo = [&](int i, QString label, const QStringList &choices, int index) {
            auto box = new QComboBox;
            box->setAccessibleName(label);
            box->addItems(choices);
            box->setCurrentIndex(index);
            auto title = new QLabel(label);
            title->setBuddy(box);
            fields->addWidget(title, i, 0);
            fields->addWidget(box, i, 1, 1, i == 1 ? 1 : 2);
            return box;
        };
        const auto state = std::make_shared<Settings>(read());
        auto model = combo(0, "Detection model", models, int(state->model));
        auto onnx = Download::shared();
        auto install = new QWidget;
        auto transfer = new QHBoxLayout(install);
        transfer->setContentsMargins(0, 0, 0, 0);
        auto detail = new QLabel;
        detail->setWordWrap(true);
        detail->setTextFormat(Qt::PlainText);
        transfer->addWidget(detail, 1);
        auto action = new QPushButton;
        action->setObjectName("installOnnx");
        transfer->addWidget(action);
        layout->addWidget(install);
        auto filter =
            combo(1, "Background filter", {"Off", "RNNoise", "DeepFilterNet"}, int(state->background));
        auto power = new QComboBox;
        power->setAccessibleName("Background filter strength");
        power->addItems({"Light", "Strong"});
        power->setCurrentIndex(state->strong);
        fields->addWidget(power, 1, 2);
        fields->setColumnStretch(1, 1);
        auto overlap =
            combo(2, "When speech overlaps", {"Protect speech", "Reduce slightly", "Apply normal suppression"},
                  int(state->overlap));
        overlap->setToolTip(
            "Reducing a sound also lowers overlapping words. Reduce slightly caps the reduction at 6 dB.");
        auto latency = new QGroupBox("Added audio delay");
        auto timing = new QHBoxLayout(latency);
        auto low = new QRadioButton("Low latency  ·  +0 ms");
        auto buffered = new QRadioButton;
        low->setToolTip("A short sound may get through before detection.");
        buffered->setToolTip("Delay playback to catch more of the start of a sound.");
        timing->addWidget(low);
        timing->addWidget(buffered);
        (state->buffered ? buffered : low)->setChecked(true);
        layout->addWidget(latency);
        auto status = new QLabel;
        status->setObjectName("cueStatus");
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        auto refresh = [=] {
            power->setVisible(mic && state->background != Filter::Off);
            buffered->setText(QString("Buffered  ·  +%1 ms").arg(state->extraMs()));
            const int current = active();
            auto text = modelStatus(current);
            const bool failed = current >= 0 && (current & LoadFailed);
            install->setVisible(optional(state->model) && (onnx->active() || failed || !onnx->installed()));
            action->setText(onnx->active()                       ? "Cancel"
                            : failed || !onnx->error().isEmpty() ? "Retry"
                                                                 : "Download");
            detail->setText(onnx->status().isEmpty() ? "Shared runtime + both ONNX models · 18.8 MiB"
                                                     : onnx->status());
            if (state->background == Filter::Deep && !download->installed())
                text += download->active() ? "\nDownloading DeepFilterNet…"
                                           : "\n" + download->error() + " Select DeepFilterNet again to retry.";
            status->setText(text);
        };
        QObject::connect(action, &QPushButton::clicked, dialog, [=] {
            if (onnx->active())
                onnx->cancel();
            else
                onnx->start();
            refresh();
        });
        auto update = [=] {
            state->model = Model(model->currentIndex());
            state->background = Filter(filter->currentIndex());
            state->strong = power->currentIndex() == 1;
            state->overlap = Overlap(overlap->currentIndex());
            state->buffered = buffered->isChecked();
            if (state->background == Filter::Deep)
                download->start();
            save(*state);
            refresh();
        };
        for (auto box : {model, filter, power, overlap})
            QObject::connect(box, &QComboBox::currentIndexChanged, dialog, update);
        QObject::connect(buffered, &QRadioButton::toggled, dialog, update);
        auto sounds = new QGroupBox("Sounds to suppress");
        layout->addWidget(sounds);
        auto grid = new QGridLayout(sounds);
        int i = 0;
        for (auto row : rows) {
            auto check = new QCheckBox(row.label);
            check->setChecked(state->selected & (1u << row.id));
            auto slider = new QSlider(Qt::Horizontal);
            slider->setStyleSheet("QSlider::sub-page:horizontal:disabled { background: #464650; }"
                                  "QSlider::handle:horizontal:disabled { background: #85858e; }");
            slider->setAccessibleName(QString(row.label) + " reduction");
            slider->setRange(Settings::Mute, 0);
            slider->setValue(state->db[row.id]);
            auto value = new QLabel;
            value->setMinimumWidth(value->fontMetrics().horizontalAdvance("−60 dB"));
            value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            grid->addWidget(check, i, 0);
            grid->addWidget(slider, i, 1);
            grid->addWidget(value, i++, 2);
            auto display = [=] {
                slider->setEnabled(check->isChecked());
                value->setText(!check->isChecked()                 ? "Off"
                               : slider->value() == Settings::Mute ? "Mute"
                                                                   : QString::number(slider->value()) + " dB");
            };
            display();
            auto change = [=] {
                if (check->isChecked())
                    state->selected |= 1u << row.id;
                else
                    state->selected &= ~(1u << row.id);
                state->db[row.id] = slider->value();
                display();
                save(*state);
            };
            QObject::connect(check, &QCheckBox::toggled, dialog, change);
            QObject::connect(slider, &QSlider::valueChanged, dialog, change);
        }
        grid->setColumnStretch(1, 1);
        layout->addStretch();
        auto timer = new QTimer(dialog);
        QObject::connect(timer, &QTimer::timeout, dialog, refresh);
        timer->start(500);
        refresh();
        auto done = new QDialogButtonBox(QDialogButtonBox::Close);
        QObject::connect(done, &QDialogButtonBox::rejected, dialog, &QDialog::close);
        auto footer = new QHBoxLayout;
        footer->addWidget(status, 1);
        footer->addWidget(done);
        root->addLayout(footer);
        dialog->resize(
            QSize(540, body->sizeHint().height() + 126).boundedTo(button->screen()->availableSize() * .92));
        dialog->show();
    });
}
} // namespace cues
