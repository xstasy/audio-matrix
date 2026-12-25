#include "spatial_controls.h"
#pragma once
#include "../eq.h"
#include "filter_settings.h"
#include <QtWidgets>
namespace eq {
inline QString node(int i) {
    return i == 12 ? "voice_in"
                   : "bus_" + QStringList{"game", "chat", "media", "aux"}[i / 3] + "_" +
                         QStringList{"maxwell", "spdif", "stream"}[i % 3] + "_in";
}
inline Curve load(FilterSettings &s, int id) {
    Curve c;
    auto key = node(id);
    auto get = [&](QString k, double d) { return s.value(key, "eq/" + k, d).toDouble(); };
    c.count = std::clamp(int(get("count", 10)), 1, N);
    c.db = std::clamp(get("db", s.value(key, "preamp", 0).toDouble()), -24., 12.);
    c.bypass = get("off", 0);
    for (int i = 0; i < c.count; i++) {
        auto p = QString::number(i) + "/";
        c.b[i] = {float(std::clamp(get(p + "hz", 31.25 * (1 << i)), 20., 20000.)),
                  float(std::clamp(get(p + "gain", s.value(key, QString("b%1_Gain").arg(i), 0).toDouble()),
                                   -12., 12.)),
                  float(std::clamp(get(p + "q", i == 0 || i == 9 ? .707 : 1.414), .1, 12.)),
                  float(std::clamp(int(get(p + "type", i == 0   ? 1
                                                       : i == 9 ? 2
                                                                : 0)),
                                   0, 2))};
    }
    return c;
}
inline void restore(FilterSettings &s) {
    for (int i = 0; i < 13; i++)
        publish(i, load(s, i));
    for (int i = 0; i < 12; i++)
        spatial::send(i, spatial::readSettings(s, node(i), i));
    if (auto b = shared())
        __atomic_store_n(&b->deep, int(s.value("voice_in", "eq/deep", 0).toBool()), __ATOMIC_RELEASE);
}
inline QColor color(int i) { return QColor::fromHsv((260 + i * 29) % 360, 165, 255); }
class Plot : public QWidget {
  public:
    Curve c;
    int id = 0, drag = -1;
    std::function<void()> changed;
    static constexpr int L = 4096;
    double spectrum[L / 2]{};
    unsigned previous = 0;
    Plot() {
        setMinimumHeight(200);
        setToolTip("Drag for frequency and gain · Scroll for Q · Double click to flatten a band");
        auto t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this] {
            if (isVisible())
                analyze();
        });
        t->start(45);
    }
    void analyze() {
        if (!shared())
            return;
        auto &r = shared()->route[id];
        __atomic_store_n(&r.lease, 24000u, __ATOMIC_RELEASE);
        auto h = read(r.head);
        double level[L / 2]{};
        if (h != previous)
            for (int k = 0; k < (id == 12 ? 1 : 2); k++) {
                std::complex<double> z[L];
                for (int i = 0, j = 0; i < L; i++) {
                    z[j] = r.audio[k][(h - L + i) % Size] * (1 - cos(2 * M_PI * i / L)) / L;
                    int bit = L / 2;
                    while (bit && (j & bit)) {
                        j ^= bit;
                        bit >>= 1;
                    }
                    j ^= bit;
                }
                for (int n = 2; n <= L; n *= 2) {
                    auto step = std::polar(1., -2 * M_PI / n);
                    for (int i = 0; i < L; i += n) {
                        std::complex<double> w = 1;
                        for (int j = i; j < i + n / 2; j++, w *= step) {
                            auto a = z[j], b = z[j + n / 2] * w;
                            z[j] = a + b;
                            z[j + n / 2] = a - b;
                        }
                    }
                }
                for (int i = 1; i < L / 2; i++)
                    level[i] = std::max(level[i], abs(z[i]));
            }
        previous = h;
        for (int i = 1; i < L / 2; i++)
            spectrum[i] = std::max(level[i], spectrum[i] * .76);
        update();
    }
    QRectF box() { return QRectF(rect()).adjusted(44, 14, -22, -28); }
    double X(double hz) { return box().left() + box().width() * log10(hz / 20) / 3; }
    double Y(double db) { return box().center().y() - box().height() * db / 28; }
    double hz(double x) {
        return std::clamp(20 * pow(1000., (x - box().left()) / box().width()), 20., 20000.);
    }
    QPointF point(int i) { return {X(c.b[i].hz), Y(c.b[i].gain)}; }
    int hit(QPointF p) {
        for (int i = c.count - 1; i >= 0; i--)
            if (QLineF(point(i), p).length() < 13)
                return i;
        return -1;
    }
    void mousePressEvent(QMouseEvent *e) override { drag = hit(e->position()); }
    void mouseReleaseEvent(QMouseEvent *) override { drag = -1; }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (drag < 0)
            return;
        auto &b = c.b[drag];
        b.hz = hz(e->position().x());
        b.gain = std::clamp((box().center().y() - e->position().y()) * 28 / box().height(), -12., 12.);
        changed();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        int i = hit(e->position());
        if (i >= 0) {
            c.b[i].gain = 0;
            changed();
        }
    }
    void wheelEvent(QWheelEvent *e) override {
        int i = hit(e->position());
        if (i < 0) {
            e->ignore();
            return;
        }
        c.b[i].q = std::clamp(c.b[i].q + e->angleDelta().y() / 1200.f, .1f, 12.f);
        changed();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        auto a = box();
        p.fillRect(a, QColor(0, 0, 0, 55));
        for (int f : {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000}) {
            p.setPen(QColor("#393944"));
            p.drawLine(QPointF(X(f), a.top()), QPointF(X(f), a.bottom()));
            p.setPen(Qt::lightGray);
            p.drawText(QRectF(X(f) - 24, a.bottom() + 3, 48, 22), Qt::AlignCenter,
                       f >= 1000 ? QString::number(f / 1000) + "k" : QString::number(f));
        }
        for (int g = -12; g <= 12; g += 6) {
            p.setPen(QColor(g ? "#34343d" : "#7668bb"));
            p.drawLine(QPointF(a.left(), Y(g)), QPointF(a.right(), Y(g)));
            p.setPen(Qt::lightGray);
            p.drawText(0, Y(g) + 4, QString::number(g) + " dB");
        }
        p.setClipRect(a);
        QPainterPath area;
        area.moveTo(a.bottomLeft());
        for (int i = 1; i < L / 2; i++)
            area.lineTo(X(i * 48000. / L),
                        a.bottom() - a.height() * std::clamp(1 + log10(spectrum[i] + 1e-8) / 4, 0., 1.));
        area.lineTo(a.bottomRight());
        p.fillPath(area, QColor(168, 181, 210, 55));
        Filter filters[N];
        for (int i = 0; i < c.count; i++)
            filters[i] = Filter(c.b[i]);
        QPainterPath curve;
        curve.moveTo(a.left(), Y(0));
        for (int x = a.left(); x <= a.right(); x += 2) {
            double g = 0;
            if (!c.bypass)
                for (int i = 0; i < c.count; i++)
                    g += filters[i].response(hz(x));
            curve.lineTo(x, Y(g));
        }
        p.setPen(QPen(QColor("#c3afff"), 2.3));
        p.drawPath(curve);
        curve.lineTo(a.right(), Y(0));
        p.fillPath(curve, QColor(147, 114, 255, 32));
        p.setClipping(false);
        for (int i = 0; i < c.count; i++) {
            p.setPen(QPen(Qt::black, 1));
            p.setBrush(color(i));
            p.drawEllipse(point(i), 7, 7);
        }
    }
};
class Editor : public QWidget {
    spatial::Controls *space = nullptr;
    Plot *plot = new Plot;
    FilterSettings &s;
    QGridLayout *rows = new QGridLayout;
    QCheckBox *on = new QCheckBox("EQ on");
    QDoubleSpinBox *db = new QDoubleSpinBox;
    QPushButton *add = new QPushButton("+ Add band");
    QList<QDoubleSpinBox *> fields;
    QSlider *trim = new QSlider(Qt::Horizontal);
    void save() {
        auto &c = plot->c;
        publish(plot->id, c);
        plot->update();
        auto put = [&](QString k, double v) { s.setValue(node(plot->id), "eq/" + k, v); };
        put("count", c.count);
        put("db", c.db);
        put("off", c.bypass);
        int j = 0;
        for (int i = 0; i < c.count; i++) {
            auto b = c.b[i];
            auto p = QString::number(i) + "/";
            put(p + "hz", b.hz);
            put(p + "gain", b.gain);
            put(p + "q", b.q);
            put(p + "type", b.type);
            for (float v : {b.hz, b.gain, b.q}) {
                auto f = fields[j++];
                QSignalBlocker block(f);
                f->setValue(v);
            }
        }
    }
    void rebuild() {
        while (auto item = rows->takeAt(0)) {
            item->widget()->hide();
            item->widget()->deleteLater();
            delete item;
        }
        fields.clear();
        auto &c = plot->c;
        plot->drag = -1;
        add->setEnabled(c.count < N);
        QSignalBlocker a(on), d(db);
        on->setChecked(!c.bypass);
        db->setValue(c.db);
        QSignalBlocker lock(trim);
        trim->setValue(qRound(c.db * 10));
        for (int col : {0, 7}) {
            int j = col;
            for (auto label : {"Band", "Type", "Hz", "Gain (dB)", "Q"})
                rows->addWidget(new QLabel(label), 0, j++);
        }
        for (int i = 0; i < c.count; i++) {
            int half = (c.count + 1) / 2, r = 1 + i % half, col = i < half ? 0 : 7;
            auto &b = c.b[i];
            auto l = new QLabel("●  " + QString::number(i + 1));
            l->setStyleSheet("color:" + color(i).name());
            rows->addWidget(l, r, col++);
            auto type = new QComboBox;
            type->addItems({"Peak", "Low shelf", "High shelf"});
            type->setCurrentIndex(b.type);
            rows->addWidget(type, r, col++);
            connect(type, &QComboBox::activated, this, [this, &b](int t) {
                b.type = t;
                save();
            });
            auto spin = [&](float &v, double lo, double hi, double step) {
                auto f = new QDoubleSpinBox;
                fields << f;
                f->setRange(lo, hi);
                f->setSingleStep(step);
                f->setValue(v);
                f->setKeyboardTracking(false);
                rows->addWidget(f, r, col++);
                connect(f, &QDoubleSpinBox::valueChanged, this, [this, &v](double x) {
                    v = x;
                    save();
                });
            };
            spin(b.hz, 20, 20000, 1);
            spin(b.gain, -12, 12, .1);
            spin(b.q, .1, 12, .05);
            auto del = new QPushButton("×");
            del->setEnabled(c.count > 1);
            rows->addWidget(del, r, col);
            connect(del, &QPushButton::clicked, this, [this, i] {
                auto &c = plot->c;
                for (int k = i; k < c.count - 1; k++)
                    c.b[k] = c.b[k + 1];
                c.count--;
                rebuild();
                save();
            });
        }
        plot->update();
    }

  public:
    Editor(FilterSettings &settings, int id, QHBoxLayout *bar, std::function<bool(int)> fallback = {})
        : s(settings) {
        auto layout = new QVBoxLayout(this);
        if (id < 12) {
            space = new spatial::Controls(s, fallback);
            layout->addWidget(space);
        }
        layout->addWidget(plot, 1);
        auto reset = new QPushButton("Reset EQ");
        bar->addStretch();
        bar->addWidget(on);
        bar->addWidget(reset);
        auto pre = new QHBoxLayout;
        layout->addLayout(pre);
        pre->addWidget(new QLabel("Preamp"));
        db->setRange(-24, 12);
        db->setSingleStep(.1);
        db->setSuffix(" dB");
        pre->addWidget(trim, 1);
        trim->setRange(-240, 120);
        connect(trim, &QSlider::valueChanged, this, [this](int x) { db->setValue(x / 10.); });
        pre->addWidget(db);
        pre->addWidget(new QLabel("Drag to adjust   ·   Scroll for Q   ·   Double-click to flatten"));
        pre->addWidget(add);
        auto scroll = new QScrollArea;
        auto body = new QWidget;
        body->setLayout(rows);
        scroll->setWidget(body);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        layout->addWidget(scroll, 1);
        plot->changed = [this] { save(); };
        connect(on, &QCheckBox::toggled, this, [this](bool x) {
            plot->c.bypass = !x;
            save();
        });
        connect(db, &QDoubleSpinBox::valueChanged, this, [this](double x) {
            plot->c.db = x;
            QSignalBlocker lock(trim);
            trim->setValue(qRound(x * 10));
            save();
        });
        connect(add, &QPushButton::clicked, this, [this] {
            auto &c = plot->c;
            c.b[c.count++] = Band{};
            rebuild();
            save();
        });
        connect(reset, &QPushButton::clicked, this, [this] {
            auto &c = plot->c;
            c = Curve{};
            for (int i = 0; i < 10; i++)
                c.b[i] = {float(31.25 * (1 << i)), 0, i == 0 || i == 9 ? .707f : 1.414f,
                          i == 0   ? 1.f
                          : i == 9 ? 2.f
                                   : 0.f};
            rebuild();
            save();
        });
        select(id);
    }
    void select(int id) {
        if (space)
            space->select(node(id), id);
        plot->id = id;
        plot->c = load(s, id);
        std::fill_n(plot->spectrum, Plot::L / 2, 0);
        rebuild();
    }
};
} // namespace eq
