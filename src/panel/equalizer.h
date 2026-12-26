#pragma once
#include "spatial_controls.h"
#include "../eq.h"
#include "filter_settings.h"
#include "mixer_theme.h"
#include <QElapsedTimer>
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
inline void writeSettings(FilterSettings &s, int id, const Curve &c) {
    const auto key = node(id);
    auto put = [&](QString k, double v) { s.setValue(key, "eq/" + k, v); };
    put("count", c.count);
    put("db", c.db);
    put("off", c.bypass);
    for (int i = 0; i < c.count; i++) {
        const auto &b = c.b[i];
        const auto p = QString::number(i) + "/";
        put(p + "hz", b.hz);
        put(p + "gain", b.gain);
        put(p + "q", b.q);
        put(p + "type", b.type);
    }
}
inline void restore(FilterSettings &s) {
    for (int i = 0; i < 13; i++)
        publish(i, load(s, i));
    for (int i = 0; i < 12; i++)
        spatial::send(i, spatial::readSettings(s, node(i), i));
    if (auto b = shared())
        __atomic_store_n(&b->deep, int(s.value("voice_in", "eq/deep", 0).toBool()), __ATOMIC_RELEASE);
}
inline QColor color(int i) {
    return mixerTheme().highContrast ? mixerTheme().accent : QColor::fromHsv((260 + i * 29) % 360, 165, 255);
}
class Plot : public QWidget {
    QElapsedTimer analyzerClock;
    qint64 lastFrameTime = 0;
    qint64 lastUpdateTime = 0;

  protected:
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        analyzerClock.start();
        lastFrameTime = lastUpdateTime = 0;
    }

  public:
    Curve c;
    int id = 0, drag = -1, selected = -1, widthSide = 0;
    double grabOffset = 0;
    std::function<void()> changed;
    static constexpr int L = 4096;
    double spectrum[L / 2]{};
    unsigned previous = 0;
    Plot() {
        setMinimumHeight(200);
        setObjectName("eqPlot");
        setMouseTracking(true);
        setAccessibleDescription("Drag a dot to adjust gain and frequency. Drag its side handles or scroll "
                                 "to adjust width. Double-click to flatten.");
    }
    void analyze() {
        if (!isVisible() || window()->isMinimized() || !shared())
            return;
        auto &r = shared()->route[id];
        __atomic_store_n(&r.lease, 24000u, __ATOMIC_RELEASE);
        const auto h = read(r.head);
        const auto now = analyzerClock.elapsed();
        // Let a PipeWire block arrive before treating an unchanged buffer as silence.
        if (h == previous && now - lastFrameTime < 45)
            return;
        double level[L / 2]{};
        if (h != previous) {
            lastFrameTime = now;
            static const auto window = [] {
                std::array<double, L> weights{};
                for (int i = 0; i < L; ++i)
                    weights[i] = (1 - std::cos(2 * M_PI * i / L)) / L;
                return weights;
            }();
            for (int k = 0; k < (id == 12 ? 1 : 2); k++) {
                std::complex<double> z[L];
                for (int i = 0, j = 0; i < L; i++) {
                    z[j] = r.audio[k][(h - L + i) % Size] * window[i];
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
        }
        previous = h;
        const double decay = std::pow(.76, (now - lastUpdateTime) / 45.);
        lastUpdateTime = now;
        bool spectrumChanged = false;
        for (int i = 1; i < L / 2; i++) {
            // The plot clips everything below -80 dB to its bottom edge.
            const double peak = std::max(level[i], spectrum[i] * decay);
            const double displayed = peak >= 1.e-4 ? peak : 0.;
            spectrumChanged |= spectrum[i] != displayed;
            spectrum[i] = displayed;
        }
        if (spectrumChanged)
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
    // Map half the bandwidth onto the log frequency axis. Keep a small gap
    // between the dot and each handle even at the narrowest setting.
    static constexpr double handleGap = 15;
    double halfWidth(int i) {
        return handleGap + box().width() * std::asinh(.5 / c.b[i].q) / std::log(1000.);
    }
    int handleAt(QPointF pos) {
        if (selected < 0)
            return 0;
        auto delta = pos - point(selected);
        int side = delta.x() < 0 ? -1 : 1;
        return std::hypot(delta.x() - side * halfWidth(selected), delta.y()) <= 8 ? side : 0;
    }
    void clearSelection() {
        drag = selected = -1;
        widthSide = 0;
        unsetCursor();
        update();
    }
    void leaveEvent(QEvent *) override {
        if (drag < 0)
            clearSelection();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        widthSide = handleAt(e->position());
        if (widthSide) {
            drag = selected;
            grabOffset = e->position().x() - point(drag).x() - widthSide * halfWidth(drag);
        } else {
            selected = drag = hit(e->position());
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) {
            drag = -1;
            widthSide = 0;
            if (!rect().contains(e->position().toPoint()))
                clearSelection();
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        const auto pos = e->position();
        if (drag < 0) {
            // Let the pointer travel along the handle, even across adjacent flat bands.
            if (selected < 0 || std::abs(pos.y() - point(selected).y()) > 11 ||
                std::abs(pos.x() - point(selected).x()) > halfWidth(selected) + 9)
                selected = hit(pos);
            setCursor(handleAt(pos) ? Qt::SizeHorCursor : hit(pos) >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
            update();
            return;
        }
        auto &b = c.b[drag];
        if (widthSide) {
            double span = widthSide * (pos.x() - grabOffset - point(drag).x()) - handleGap;
            double logSpan = std::max(.001, span * std::log(1000.) / box().width());
            b.q = std::clamp(.5 / std::sinh(logSpan), .1, 12.);
        } else {
            b.hz = hz(pos.x());
            b.gain = std::clamp((box().center().y() - pos.y()) * 28 / box().height(), -12., 12.);
        }
        changed();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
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
        selected = i;
        c.b[i].q = std::clamp(c.b[i].q + e->angleDelta().y() / 1200.f, .1f, 12.f);
        changed();
    }
    void drawSelection(QPainter &p) {
        const auto &b = c.b[selected];
        const QPointF center = point(selected);
        auto accent = color(selected);
        const double radius = halfWidth(selected);
        p.save();
        p.setClipRect(box().adjusted(-6, -6, 6, 6));
        p.setPen(QPen(accent, 2));
        p.setBrush(accent);
        for (int side : {-1, 1}) {
            const auto end = center + QPointF(side * radius, 0);
            p.drawLine(center, end);
            p.drawEllipse(end, 3.5, 3.5);
        }
        p.setPen(Qt::NoPen);
        accent.setAlpha(80);
        p.setBrush(accent);
        p.drawEllipse(center, 11, 11);
        p.setBrush(color(selected));
        p.drawEllipse(center, 6, 6);
        p.restore();

        p.save();
        auto font = p.font();
        font.setPixelSize(11);
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        const qreal w = 224, h = 72, gap = 17;
        qreal left = center.x() - w / 2;
        qreal top = b.gain < 0 ? center.y() + gap : center.y() - h - gap;
        // Near a graph edge keep the peak or dip clear by moving the readout
        // to the side with more space. Keep it steady while changing Q.
        if (top < 3 || top + h > box().bottom()) {
            const auto offset = box().width() * .12 + gap;
            left = center.x() < box().center().x() ? center.x() + offset : center.x() - offset - w;
            top = b.gain < 0 ? center.y() - h - gap : center.y() + gap;
        }
        left = std::clamp(left, box().left(), std::max(box().left(), box().right() - w));
        top = std::clamp(top, 3., height() - h - 3);
        p.translate(qRound(left), qRound(top));
        p.setPen(QColor("#474754"));
        p.setBrush(QColor(22, 23, 30, 248));
        p.drawRoundedRect(QRectF(0, 0, w, h), 6, 6);
        p.setPen(Qt::NoPen);
        p.setBrush(color(selected));
        p.drawEllipse(QPointF(15, 14), 6, 6);
        p.setPen(QColor("#e3e4ed"));
        p.drawText(QRectF(26, 3, 90, 22), Qt::AlignVCenter,
                   QString("Band %1%2").arg(selected + 1).arg(c.bypass ? " · EQ off" : ""));
        const char *types[] = {"Peaking EQ", "Low shelf", "High shelf"};
        p.drawText(QRectF(115, 3, w - 125, 22), Qt::AlignRight | Qt::AlignVCenter, types[int(b.type)]);
        auto field = [&](int x, int width, const QString &number, const QString &label) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#30323e"));
            p.drawRoundedRect(QRectF(x, 28, width, 22), 4, 4);
            p.setPen(QColor("#f1f1f8"));
            p.drawText(QRectF(x, 28, width, 22), Qt::AlignCenter, number);
            p.setPen(QColor("#b3b5c8"));
            p.drawText(QRectF(x, 51, width, 21), Qt::AlignCenter, label);
        };
        field(7, 66, QString::number(b.gain, 'f', 1) + " dB", "Gain");
        field(78, 80, QString::number(b.hz, 'f', 1) + " Hz", "Frequency");
        field(163, 54, QString::number(b.q, 'f', 3), "Q");
        p.restore();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto &theme = mixerTheme();
        const auto &colors = theme.window;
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
            p.setPen(g ? QColor("#34343d") : colors.slider.darker(170));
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
        p.fillPath(area, theme.highContrast ? QColor(238, 238, 238, 66) : QColor(168, 181, 210, 55));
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
        p.setPen(QPen(colors.slider.lighter(125), 2.3));
        p.drawPath(curve);
        curve.lineTo(a.right(), Y(0));
        auto fill = colors.slider;
        fill.setAlpha(32);
        p.fillPath(curve, fill);
        p.setClipping(false);
        for (int i = 0; i < c.count; i++) {
            if (i == selected)
                continue;
            p.setPen(QPen(Qt::black, 1));
            p.setBrush(color(i));
            p.drawEllipse(point(i), 6, 6);
        }
        if (selected >= 0)
            drawSelection(p);
    }
};
class Editor : public QWidget {
    spatial::Controls *space = nullptr;
    Plot *plot = new Plot;
    FilterSettings &s;
    QGridLayout *rows = new QGridLayout;
    QWidget *body = new QWidget;
    QList<QPair<QString, Editor *>> destinations;
    enum class Part { Eq, Spatial, Both };

    void copyTo(Editor &target, Part part, const QString &caption) {
        // Keep the destination tab on its own selection, even when viewing another output.
        const int id = target.plot->id / 3 * 3 + plot->id % 3;
        if (part != Part::Spatial) {
            writeSettings(s, id, plot->c);
            publish(id, plot->c);
        }
        if (part != Part::Eq) {
            const auto v = space->currentSettings();
            spatial::writeSettings(s, node(id), v);
            spatial::send(id, v);
        }
        if (target.plot->id == id)
            target.select(id);
        QToolTip::showText(QCursor::pos(), s.sync() ? "Copied to " + caption
                                                     : "Changes applied but could not be saved", plot);
    }

    void showMenu(QPoint pos) {
        if (auto field = qobject_cast<QDoubleSpinBox *>(QApplication::focusWidget());
            field && isAncestorOf(field))
            field->interpretText();
        auto menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        auto group = [&](const QString &title, Part part) {
            auto submenu = menu->addMenu(title);
            for (const auto &[name, editor] : std::as_const(destinations)) {
                auto caption = QString("%1 · A%2").arg(name).arg(plot->id % 3);
                submenu->addAction(caption, editor, [this, target = editor, part, caption] {
                    copyTo(*target, part, caption);
                });
            }
        };
        group("Copy EQ and spatial to", Part::Both);
        group("Copy EQ only to", Part::Eq);
        group("Copy spatial only to", Part::Spatial);
        menu->popup(pos);
    }

    QCheckBox *on = new QCheckBox("EQ on");
    QDoubleSpinBox *db = new QDoubleSpinBox;
    QPushButton *add = new QPushButton("+ Add band");
    QList<QDoubleSpinBox *> fields;
    QSlider *trim = new QSlider(Qt::Horizontal);
    void save() {
        auto &c = plot->c;
        publish(plot->id, c);
        plot->update();
        writeSettings(s, plot->id, c);
        int j = 0;
        for (int i = 0; i < c.count; i++) {
            const auto &b = c.b[i];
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
        plot->clearSelection();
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
            auto spin = [&](float &v, double lo, double hi, double step, int decimals = 2) {
                auto f = new QDoubleSpinBox;
                fields << f;
                f->setDecimals(decimals);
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
            spin(b.q, .1, 12, .05, 3);
            fields.last()->setToolTip("Band width · Lower Q widens the curve, higher Q narrows it");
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
            plot->setMaximumHeight(420);
            rows->setAlignment(Qt::AlignTop);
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
        pre->addWidget(new QLabel(space ? "Drag ends for width · Double-click to flatten · Right-click to copy"
                                       : "Drag ends for width · Double-click to flatten"));
        pre->addWidget(add);
        auto scroll = new QScrollArea;
        body->setObjectName("eqBands");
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
    void stopPreview() {
        if (space)
            space->stopPreview();
    }
    void updateMeters(bool numeric) {
        plot->analyze();
        if (space)
            space->updateMeters(numeric);
    }
    void enableCopy(const QList<QPair<QString, Editor *>> &channels) {
        if (!space)
            return;
        for (const auto &channel : channels)
            if (channel.second != this && channel.second->space)
                destinations.append(channel);
        for (QWidget *area : {static_cast<QWidget *>(plot), body}) {
            area->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(area, &QWidget::customContextMenuRequested, this,
                    [this, area](QPoint pos) { showMenu(area->mapToGlobal(pos)); });
        }
    }
    void select(int id) {
        if (space)
            space->select(node(id), id);
        plot->id = id;
        plot->previous = 0;
        plot->c = load(s, id);
        std::fill_n(plot->spectrum, Plot::L / 2, 0);
        rebuild();
    }
};
} // namespace eq
