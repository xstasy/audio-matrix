#pragma once
#include "../eq.h"
#include "filter_settings.h"
#include <QtWidgets>
#include <mysofa.h>
#include <vector>
namespace spatial {
struct Head {
    int length = 0, error = 0;
    MYSOFA_EASY *data =
        mysofa_open("/usr/share/libmysofa/MIT_KEMAR_normal_pinna.sofa", 48000, &length, &error);
    ~Head() {
        if (data)
            mysofa_close(data);
    }
};
inline Head &head() {
    static Head h;
    return h;
}
inline const QStringList names = {"Front left", "Front right", "Center",    "Subwoofer",
                                  "Rear left",  "Rear right",  "Side left", "Side right"};
inline const QStringList labels = {"FL", "FR", "C", "LFE", "RL", "RR", "SL", "SR"};
struct Position {
    int angle, distance;
};
using Layout = std::array<Position, 8>;
inline Layout defaults(int angle = 35, int radius = 65) {
    return {{{-angle, radius},
             {angle, radius},
             {0, radius},
             {180, radius},
             {-145, radius},
             {145, radius},
             {-90, radius},
             {90, radius}}};
}
struct Settings {
    bool enabled, speaker;
    int tuning;
    Layout layout = defaults();
};
inline Settings readSettings(FilterSettings &s, const QString &key, int id) {
    auto get = [&](QString name, int fallback) {
        return s.value(key, "spatial/" + name, fallback).toInt();
    };
    return {get("enabled", 0) != 0, get("speaker", id % 3 == 1) != 0, std::clamp(get("tuning", 50), 0, 100),
            defaults(35, std::clamp(get("distance", get("FL/distance", 65)), 0, 100))};
}
inline void writeSettings(FilterSettings &s, const QString &key, const Settings &v) {
    s.setValue(key, "spatial/enabled", int(v.enabled));
    s.setValue(key, "spatial/speaker", int(v.speaker));
    s.setValue(key, "spatial/tuning", v.tuning);
    s.setValue(key, "spatial/distance", v.layout[0].distance);
}
// Equalize broad coloration common to the ears. A shared, symmetric filter
// preserves interaural timing, level differences and narrow directional notches.
inline void compensate(float *left, float *right) {
    constexpr int bins = 64, radius = 16;
    double weights[bins + 1]{};
    for (int i = 0; i <= bins; i++) {
        auto step = std::polar(1., -M_PI * i / bins);
        std::complex<double> phase = 1, l = 0, r = 0;
        for (int j = 0; j < taps; j++, phase *= step) {
            l += double(left[j]) * phase;
            r += double(right[j]) * phase;
        }
        double power = std::norm(l) + std::norm(r);
        weights[i] = std::clamp(std::pow(power + .025, -.40), .28, 2.5);
    }
    double filter[radius + 1]{};
    for (int j = 0; j <= radius; j++) {
        for (int i = 0; i <= bins; i++)
            filter[j] += weights[i] * cos(M_PI * i * j / bins) * (i == 0 || i == bins ? .5 : 1.);
        filter[j] *= (.5 + .5 * cos(M_PI * j / radius)) / bins;
    }
    for (float *ear : {left, right}) {
        float copy[taps];
        std::copy_n(ear, taps, copy);
        for (int i = 0; i < taps; i++) {
            double sum = 0;
            for (int j = std::max(-radius, -i); j <= std::min(radius, taps - 1 - i); j++)
                sum += copy[i + j] * filter[std::abs(j)];
            ear[i] = sum;
        }
    }
}
inline Kernel makeKernel(const Settings &v) {
    Kernel k;
    if (!v.enabled)
        return k;
    const float t = v.tuning * .01f, d = v.layout[0].distance * .01f;
    k.enabled = true;
    k.room = t * t * (.045f + .185f * d);
    k.depth = .28f * d * d + .055f * d;
    k.sideDelay = 590;
    // Keep common front content dry. Only widen the difference above
    // 180 Hz so bass and centered vocals stay in place across the slider.
    const float width = (v.speaker ? 1.f - .14f * d : .86f) + t * (v.speaker ? .50f : .62f);
    const float pole = std::exp(-2.f * float(M_PI) * 180 / 48000);
    const float cross = v.speaker ? 0.f : .24f * d;
    for (int ear = 0; ear < 2; ear++) {
        auto *same = k.fir[ear][ear], *opposite = k.fir[ear][1 - ear];
        same[0] = .96f;
        float low = 1 - pole;
        for (int j = 0; j < taps; j++, low *= pole) {
            float side = .48f * (width - 1) * ((j == 0 ? 1.f : 0.f) - low);
            same[j] += side;
            opposite[j] -= side;
        }
        // Low-passed, delayed opposite-ear feed, with unity center response.
        const float decay = .90f;
        float feed = cross * (1 - decay);
        for (int j = int(9 + 13 * d); j < taps; j++, feed *= decay) {
            same[j] -= feed;
            opposite[j] += feed;
        }
        k.fir[ear][2][0] = .71f - .08f * t;
        k.fir[ear][3][0] = .35f;
    }
    auto &h = head();
    if (!v.speaker && !h.data)
        return {};
    std::vector<float> left(h.length), right(h.length);
    for (int source = 4; source < 8; source++) {
        const float gain = (.54f + .30f * t) * (1 - .1f * d);
        float a = -v.layout[source].angle * M_PI / 180;
        if (v.speaker) {
            float pan = std::clamp(float(sin(a)) * (.78f + .22f * t), -1.f, 1.f);
            k.fir[0][source][0] = gain * sqrt(.5f + .5f * pan);
            k.fir[1][source][0] = gain * sqrt(.5f - .5f * pan);
        } else {
            float dl = 0, dr = 0;
            mysofa_getfilter_float(h.data, cos(a), sin(a), 0, left.data(), right.data(), &dl, &dr);
            for (int ear = 0; ear < 2; ear++) {
                int offset = std::clamp(int(std::round((ear ? dr : dl) * 48000)), 0, taps);
                const auto &ir = ear ? right : left;
                for (int j = 0; j < std::min(h.length, taps - offset); j++)
                    k.fir[ear][source][j + offset] = gain * ir[j];
            }
            compensate(k.fir[0][source], k.fir[1][source]);
        }
    }
    // Direct sound loses up to 4 dB with distance, with additional air
    // absorption above 4 kHz. The diffuse paths retain their own level.
    const float direct = std::pow(10.f, -.2f * d);
    const float absorption = .48f * d;
    const float smooth = 1 - std::exp(-2.f * float(M_PI) * 4000 / 48000);
    for (auto &ear : k.fir)
        for (auto &ir : ear) {
            float low = 0;
            for (auto &sample : ir) {
                low += smooth * (sample - low);
                sample = direct * (sample + absorption * (low - sample));
            }
        }
    return k;
}
inline void send(int id, Settings v) {
    if (auto b = eq::shared()) {
        auto k = makeKernel(v);
        auto &slot = b->spatialSlots[id];
        unsigned seq = eq::read(slot.seq);
        __atomic_store_n(&slot.seq, seq | 1u, __ATOMIC_SEQ_CST);
        slot.kernel = k;
        __atomic_add_fetch(&slot.seq, 1, __ATOMIC_RELEASE);
    }
}
class Stage : public QWidget {
  public:
    Layout positions = defaults();
    Stage() {
        setFixedSize(220, 220);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    QPointF point(int i) const {
        auto p = positions[i];
        double a = p.angle * M_PI / 180, r = 54 + p.distance * .4;
        return {110 + r * sin(a), 110 - r * cos(a)};
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPointF center(110, 110);
        p.setPen(QColor("#424450"));
        p.setBrush(QColor(0, 0, 0, 28));
        for (int r : {102, 74, 43})
            p.drawEllipse(center, r, r);
        p.setBrush(QColor("#dad6ff"));
        p.drawEllipse(center, 7, 8);
        p.drawArc(98, 98, 24, 24, 0, 180 * 16);
        p.setFont(QFont("Noto Sans", 8, QFont::Bold));
        for (int i = 0; i < 8; i++) {
            auto pt = point(i);
            p.setPen(QColor("#8984c0"));
            p.setBrush(QColor("#28273b"));
            p.drawEllipse(pt, 14, 14);
            p.setPen(Qt::white);
            p.drawText(QRectF(pt.x() - 14, pt.y() - 14, 28, 28), Qt::AlignCenter, labels[i]);
        }
    }
};
class Controls : public QWidget {
    FilterSettings &s;
    QString key;
    int id = 0;
    QCheckBox *enabled = new QCheckBox("Spatial audio");
    QPushButton *mode = new QPushButton("Speakers");
    QPushButton *phones = new QPushButton("Headphones");
    QSlider *tune = new QSlider(Qt::Horizontal), *distance = new QSlider(Qt::Horizontal);
    QLabel *value = new QLabel;

    Stage *stage = new Stage;
    QWidget *details = new QWidget;
    std::function<bool(int)> defaultSpeaker;
    void suggestMode() {
        if (defaultSpeaker && !s.value(key, "spatial/speaker").isValid())
            (defaultSpeaker(id % 3) || !head().data ? mode : phones)->setChecked(true);
    }
    void refresh() {
        details->setVisible(enabled->isChecked());
        mode->setVisible(enabled->isChecked());
        phones->setVisible(enabled->isChecked());
        QSignalBlocker block(distance);
        distance->setValue(stage->positions[0].distance);
        value->setText(QString::number(distance->value()) + "  ·  Far");
        stage->update();
    }
    void save() {
        refresh();
        auto v = currentSettings();
        writeSettings(s, key, v);
        send(id, v);
    }

  public:
    Settings currentSettings() const {
        return {enabled->isChecked(), mode->isChecked(), tune->value(), stage->positions};
    }
    Controls(FilterSettings &settings, std::function<bool(int)> fallback = {})
        : s(settings), defaultSpeaker(fallback) {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        bar->addWidget(enabled);
        bar->addStretch();
        for (auto b : {phones, mode}) {
            b->setCheckable(true);
            b->setAutoExclusive(true);
        }
        bar->addWidget(phones);
        mode->setToolTip(
            "Headphones simulate sound at each ear. Speakers adjust stereo width and reflections.");
        bar->addWidget(mode);
        if (!head().data) {
            phones->setEnabled(false);
            bar->addWidget(new QLabel("Headphone filters unavailable"));
        }
        layout->addWidget(details);
        auto grid = new QGridLayout(details);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->addWidget(stage, 0, 0, 3, 1);
        grid->setHorizontalSpacing(18);
        grid->addWidget(new QLabel("7.1 virtual speakers"), 0, 1);
        grid->addWidget(new QLabel("Distance and tuning apply to all eight channels"), 0, 2);
        auto reset = new QPushButton("Reset spatial");
        grid->addWidget(reset, 0, 3);
        tune->setRange(0, 100);
        tune->setToolTip("Performance keeps cues focused. Immersion widens stereo and brings up side and "
                         "rear ambience.");
        distance->setRange(0, 100);
        grid->addWidget(new QLabel("Distance   ·   Near"), 2, 1);
        grid->addWidget(distance, 2, 2);
        grid->addWidget(value, 2, 3);
        grid->addWidget(new QLabel("Performance"), 1, 1);
        grid->addWidget(tune, 1, 2);
        grid->addWidget(new QLabel("Immersion"), 1, 3);
        grid->setColumnStretch(2, 1);

        connect(distance, &QSlider::valueChanged, this, [this](int d) {
            for (auto &position : stage->positions)
                position.distance = d;
            save();
        });
        connect(reset, &QPushButton::clicked, this, [this] {
            QSignalBlocker block(tune);
            tune->setValue(50);
            stage->positions = defaults();
            save();
        });
        connect(enabled, &QCheckBox::clicked, this, [this] {
            suggestMode();
            save();
        });
        for (auto b : {phones, mode})
            connect(b, &QPushButton::clicked, this, [this] { save(); });
        for (auto slider : {tune})
            connect(slider, &QSlider::valueChanged, this, [this] { save(); });
    }
    void select(QString path, int index) {
        key = path;
        id = index;
        auto v = readSettings(s, key, id);
        QSignalBlocker a(tune), b(distance);
        enabled->setChecked(v.enabled);
        (v.speaker || !head().data ? mode : phones)->setChecked(true);
        suggestMode();
        tune->setValue(v.tuning);
        stage->positions = v.layout;

        refresh();
    }
};
} // namespace spatial
