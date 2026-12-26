#include "filter_pages.h"
#include "deep_download.h"
#include "equalizer.h"
#include "filter_settings.h"
#include "mixer_widget.h"

#include <QtWidgets>

namespace {
void applySettings(FilterSettings &settings, const QString &node) {
    settings.sync();
    if (!settings.apply(node))
        QToolTip::showText(QCursor::pos(), "Could not apply changes. Check Audio Matrix.");
}
} // namespace

void addFilterPages(QTabWidget *tabs, MixerWidget *mixer, FilterSettings &settings) {
    auto save = [&settings](const QString &node, const QString &key, double value) {
        settings.setValue(node, key, value);
        applySettings(settings, node);
    };
    auto slider = [&](QVBoxLayout *l, const QString &node, QString name, QString key, int lo, int hi,
                      int def, QString unit = " dB") {
        auto row = new QHBoxLayout;
        l->addLayout(row);
        auto label = new QLabel(name);
        label->setFixedWidth(92);
        row->addWidget(label);
        auto s = new QSlider(Qt::Horizontal);
        row->addWidget(s);
        s->setRange(lo, hi);
        auto v = new QLabel;
        v->setFixedWidth(72);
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

    QList<QPair<QString, eq::Editor *>> channels;
    int base = 0;
    for (QString ch : QStringList{"Game", "Chat", "Media", "Aux"}) {
        auto page = new QWidget;
        tabs->addTab(page, ch);
        auto layout = new QVBoxLayout(page);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        auto buttons = new QButtonGroup(page);
        for (int slot = 0; slot < 3; slot++) {
            auto b = new QPushButton("A2   Stream");
            b->setCheckable(true);
            buttons->addButton(b, slot);
            bar->addWidget(b);
            b->setChecked(slot == 0);
            if (slot < 2)
                mixer->addOutputEqGroup(b);
        }
        auto editor = new eq::Editor(settings, base, bar,
                                     [mixer](int slot) { return slot == 2 || mixer->isSpeaker(slot); });
        channels.append({ch, editor});
        QObject::connect(mixer, &MixerWidget::outputsChanging, editor, &eq::Editor::stopPreview);
        QObject::connect(mixer->session(), &AudioSession::metersUpdated, editor, &eq::Editor::updateMeters);
        layout->addWidget(editor);
        QObject::connect(buttons, &QButtonGroup::idClicked, editor,
                         [editor, base](int i) { editor->select(base + i); });
        base += 3;
    }
    for (const auto &channel : std::as_const(channels))
        channel.second->enableCopy(channels);
    const QString node = "voice_in";
    auto page = new QWidget;
    tabs->addTab(page, "Microphone");
    auto root = new QVBoxLayout(page);
    auto bar = new QHBoxLayout;
    root->addLayout(bar);
    auto split = new QHBoxLayout;
    root->addLayout(split);
    auto editor = new eq::Editor(settings, 12, bar);
    QObject::connect(mixer->session(), &AudioSession::metersUpdated, editor, &eq::Editor::updateMeters);
    split->addWidget(editor, 1);
    auto layout = new QVBoxLayout;
    split->addLayout(layout);

    layout->setSpacing(10);
    auto suppression = new QGroupBox("Noise suppression");
    layout->addWidget(suppression);
    auto controls = new QVBoxLayout(suppression);
    auto r = new QHBoxLayout;
    controls->addLayout(r);
    auto engine = new QComboBox;
    engine->addItems({"RNNoise", "DeepFilterNet"});
    r->addWidget(engine);
    engine->setCurrentIndex(settings.value(node, "eq/deep", false).toBool());
    auto cb = new QComboBox;
    cb->addItems({"Off", "Light", "Strong"});
    r->addWidget(cb);
    cb->setCurrentIndex(qRound(settings.value(node, "mic_noise", 1).toDouble() * 2));
    auto status = new QLabel;
    status->setWordWrap(true);
    controls->addWidget(status);
    auto download = new DeepFilterDownload(page);
    auto check = [engine, cb, status, download] {
        auto b = eq::shared();
        // PipeWire releases the processor when capture is suspended.
        // A pending selection is valid before the next client connects.
        const bool failed = b && __atomic_load_n(&b->ready, __ATOMIC_ACQUIRE) < 0;
        QString message;
        if (engine->currentIndex() == 1) {
            if (download->active())
                message = "Downloading DeepFilterNet…";
            else if (!download->error().isEmpty())
                message = download->error() + " Select DeepFilterNet again to retry.";
            else if (!download->installed())
                message = download->supported() ? "Select DeepFilterNet to install it." :
                                                 "DeepFilterNet needs a compatible local plugin.";
            else if (failed && cb->currentIndex() != 0)
                message = "DeepFilterNet failed to load. RNNoise is active.";
        }
        if (message.isEmpty() && !b)
            message = "Audio controls disconnected";
        status->setText(message);
        status->setVisible(!message.isEmpty());
    };
    download->changed = check;
    auto timer = new QTimer(page);
    QObject::connect(timer, &QTimer::timeout, page, check);
    timer->start(1000);
    check();
    QObject::connect(engine, &QComboBox::activated, page, [check, download, &settings, node](int i) {
        if (auto b = eq::shared())
            __atomic_store_n(&b->deep, i, __ATOMIC_RELEASE);
        settings.setValue(node, "eq/deep", i);
        settings.sync();
        if (i == 1)
            download->start();
        else
            download->cancel();
        check();
    });
    QObject::connect(cb, &QComboBox::currentIndexChanged, page, [=](int i) {
        save(node, "mic_noise", i * .5);
        check();
    });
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
}
