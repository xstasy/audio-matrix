#include "filter_pages.h"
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
    for (QString ch : QStringList{"Game", "Chat", "Media", "Aux"}) {
        auto page = new QWidget;
        tabs->addTab(page, ch);
        auto layout = new QVBoxLayout(page);
        for (QString dev : QStringList{"Maxwell", "SPDIF", "Stream"}) {
            const QString node = "bus_" + ch.toLower() + "_" + dev.toLower() + "_in";
            auto box = new QGroupBox(dev == "Stream" ? QString("A2 · Stream")
                                                     : mixer->outputCaption(dev == "Maxwell" ? 0 : 1));
            if (dev != "Stream")
                mixer->addOutputEqGroup(box);
            layout->addWidget(box);
            auto l = new QVBoxLayout(box);
            slider(l, node, "Preamp", "preamp", -24, 12, 0);
            auto row = new QHBoxLayout;
            l->addLayout(row, 1);
            auto timer = new QTimer(box);
            timer->setSingleShot(true);
            auto commit = [timer, &settings, node] {
                timer->stop();
                applySettings(settings, node);
            };
            QObject::connect(timer, &QTimer::timeout, commit);
            QList<QSlider *> bands;
            for (QString frequency :
                 QStringList{"31.25", "62.5", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"}) {
                auto col = new QVBoxLayout;
                row->addLayout(col, 1);
                const QString key = QString("b%1_Gain").arg(bands.size());
                auto band = new QSlider(Qt::Vertical);
                bands << band;
                band->setRange(-12, 12);
                band->setMinimumHeight(84);
                band->setValue(settings.value(node, key, 0).toInt());
                band->setAccessibleName(frequency + " Hz");
                auto val = new QLabel;
                val->setAlignment(Qt::AlignCenter);
                auto display = [=](int db) { val->setText((db > 0 ? "+" : "") + QString::number(db)); };
                display(band->value());
                col->addWidget(val);
                col->addWidget(band, 1, Qt::AlignHCenter);
                col->addWidget(new QLabel(frequency), 0, Qt::AlignCenter);
                QObject::connect(band, &QSlider::valueChanged,
                                 [display, &settings, node, key, timer](int db) {
                                     display(db);
                                     settings.setValue(node, key, db);
                                     if (!timer->isActive())
                                         timer->start(40);
                                 });
                QObject::connect(band, &QSlider::sliderReleased, commit);
            }
            auto footer = new QHBoxLayout;
            l->addLayout(footer);
            footer->addWidget(new QLabel("Gain ±12 dB     /     Frequency in Hz"));
            auto flat = new QPushButton("Reset EQ");
            footer->addStretch();
            footer->addWidget(flat);
            flat->setToolTip("Set all ten bands to zero and keep the preamp level");
            QObject::connect(flat, &QPushButton::clicked, [=] {
                for (auto b : bands)
                    b->setValue(0);
                commit();
            });
        }
    }
    const QString node = "voice_in";
    auto page = new QWidget;
    tabs->addTab(page, "Voice Mic");
    auto layout = new QVBoxLayout(page);
    auto r = new QHBoxLayout;
    layout->addLayout(r);
    r->addWidget(new QLabel("Noise suppression   ·   RNNoise"));
    auto cb = new QComboBox;
    cb->addItems({"Off", "Light", "Strong"});
    r->addWidget(cb);
    cb->setCurrentIndex(qRound(settings.value(node, "mic_noise", 1).toDouble() * 2));
    QObject::connect(cb, &QComboBox::currentIndexChanged, [=](int i) { save(node, "mic_noise", i * .5); });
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
}
