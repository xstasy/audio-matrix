#pragma once
#include "spatial_controls.h"
#include "presets.h"
#include "mic_cues.h"
#include "mixer_theme.h"
#include <QElapsedTimer>
#include <memory>
#include <QtWidgets>
namespace eq {
inline void restore(FilterSettings &s) {
    const auto config = MatrixLayout::load();
    static_assert(BusSlots == MatrixLayout::MaxBuses);
    for (const auto &bus : config.buses) {
        for (int out = 0; out < Outputs; ++out) {
            if (!config.enabled(out)) continue;
            const int i = bus.slot * Outputs + out;
            const QString key = bus.send(out);
            publish(i, readCurve(s, key));
            spatial::send(i, spatial::readSettings(s, key, i));
        }
    }
    publish(VoiceMic, load(s, VoiceMic));
    cues::restoreMic(s);
    if (auto b = shared())
        __atomic_store_n(&b->deep, int(s.value("voice_in", "eq/deep", 0).toBool()), __ATOMIC_RELEASE);
}
inline QColor color(int i) {
    return mixerTheme().highContrast ? mixerTheme().accent : QColor::fromHsv((260 + i * 29) % 360, 165, 255);
}
class Plot : public QWidget {
    // A caller has no slot in the system EQ bank. Its selected input meter
    // delivers interleaved stereo to the GUI thread instead.
    std::unique_ptr<Route> input;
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
    void useLocalInput() { input = std::make_unique<Route>(); }
    void collect(const float *stereo, int frames) {
        if (!input || !isVisible())
            return;
        for (int i = 0; i < frames; ++i) {
            const unsigned pos = input->head++ % Size;
            input->audio[0][pos] = stereo[2 * i];
            input->audio[1][pos] = stereo[2 * i + 1];
        }
    }
    void analyze() {
        if (!isVisible() || window()->isMinimized() || (!input && !shared()))
            return;
        auto &r = input ? *input : shared()->route[id];
        if (!input)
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
            for (int k = 0; k < (!input && id == VoiceMic ? 1 : 2); k++) {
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
            if (b.type != LowCut)
                b.gain = std::clamp((box().center().y() - pos.y()) * 28 / box().height(), -12., 12.);
        }
        changed();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton)
            return;
        int i = hit(e->position());
        if (i >= 0) {
            if (c.b[i].type == LowCut)
                c.b[i].type = Peak;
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
        const char *types[] = {"Peaking EQ", "Low shelf", "High shelf", "Low cut"};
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
        field(7, 66, b.type == LowCut ? "—" : QString::number(b.gain, 'f', 1) + " dB", "Gain");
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
        auto *bank = input ? nullptr : shared();
        const auto measured = bank ? read(bank->sampleRates[id]) : 0u;
        const double rate = measured ? measured : 48000;
        QPainterPath area;
        area.moveTo(a.bottomLeft());
        for (int i = 1; i < L / 2; i++)
            area.lineTo(X(i * rate / L),
                        a.bottom() - a.height() * std::clamp(1 + log10(spectrum[i] + 1e-8) / 4, 0., 1.));
        area.lineTo(a.bottomRight());
        p.fillPath(area, theme.highContrast ? QColor(238, 238, 238, 66) : QColor(168, 181, 210, 55));
        Filter filters[N];
        for (int i = 0; i < c.count; i++)
            filters[i] = Filter(c.b[i], rate);
        QPainterPath curve;
        for (int x = a.left(); x <= a.right(); ++x) {
            double g = 0;
            if (!c.bypass)
                for (int i = 0; i < c.count; i++)
                    g += filters[i].response(hz(x));
            if (x == a.left())
                curve.moveTo(x, Y(g));
            else
                curve.lineTo(x, Y(g));
        }
        // Close the fill along the plot floor even when the endpoints differ.
        auto shaded = curve;
        shaded.lineTo(a.bottomRight());
        shaded.lineTo(a.bottomLeft());
        shaded.closeSubpath();
        auto fill = colors.slider;
        fill.setAlpha(32);
        p.fillPath(shaded, fill);
        p.setPen(QPen(colors.slider.lighter(125), 2.3));
        p.drawPath(curve);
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
// A private voice shares Mic presets and editing tools, but owns its current
// curve, bypass and preset selection separately from every system route.
struct LocalVoiceEq {
    Curve curve;
    QString preset;
    std::function<void(const Curve &, const QString &)> save;
};

class Editor : public QWidget {
    // QScrollArea treats heightForWidth as a lower bound. The wrapped spatial
    // help text must not force the full preferred height of the band list.
    class PlaybackContent : public QWidget {
      public:
        int heightForWidth(int width) const override {
            return layout()->minimumHeightForWidth(width);
        }
    };
    spatial::Controls *space = nullptr;
    Plot *plot = new Plot;
    FilterSettings &s;
    Presets presets;
    std::function<void(const Curve &, const QString &)> saveVoice;
    QComboBox *preset = new QComboBox;
    QPushButton *revert = new QPushButton("Revert");
    QPushButton *updatePreset = new QPushButton("Update");
    Curve original;
    QString source;
    QGridLayout *rows = new QGridLayout;
    QWidget *body = new QWidget;
    QScrollArea *scroll = new QScrollArea;
    QScrollArea *pageScroll = nullptr;
    struct BandRow {
        QLabel *label;
        QComboBox *type;
        QDoubleSpinBox *hz, *gain, *q;
        QPushButton *remove;
        std::array<QWidget *, 6> widgets() const { return {label, type, hz, gain, q, remove}; }
    };
    QList<BandRow> bands;
    QList<QWidget *> secondHeader;
    bool stacked = false;
    void fitBands() {
        if (bands.isEmpty())
            return;
        int widths[6]{};
        for (const auto &band : std::as_const(bands)) {
            int i = 0;
            for (auto widget : band.widgets()) {
                widths[i] = std::max(widths[i], widget->minimumSizeHint().width());
                ++i;
            }
        }
        int needed = rows->contentsMargins().left() + rows->contentsMargins().right() +
                     12 * rows->horizontalSpacing() + 10;
        for (int i = 0; i < 6; ++i) {
            if (i < 5)
                widths[i] = std::max(widths[i], secondHeader[i]->sizeHint().width());
            needed += 2 * widths[i];
        }
        const bool stack = scroll->viewport()->width() < needed || plot->c.count == 1;
        if (stack == stacked)
            return;
        stacked = stack;
        const int half = (plot->c.count + 1) / 2;
        rows->setColumnMinimumWidth(6, stack ? 0 : 10);
        for (int j = 8; j <= 11; ++j)
            rows->setColumnStretch(j, stack ? 0 : 1);
        for (auto label : secondHeader)
            label->setVisible(!stack);
        for (int i = half; i < bands.size(); ++i) {
            int col = stack ? 0 : 7;
            for (auto widget : bands[i].widgets())
                rows->addWidget(widget, 1 + (stack ? i : i - half), col++);
        }
    }
    void fitEditor() {
        // In a short window scroll spatial controls, EQ and bands together.
        // Otherwise keep the plot fixed and scroll only the band list.
        auto *content = pageScroll->widget();
        const auto minimum = content->minimumSizeHint();
        pageScroll->setMinimumWidth(minimum.width() + pageScroll->verticalScrollBar()->sizeHint().width());
        const int extra = std::max(0, scroll->minimumHeight() - scroll->minimumSizeHint().height());
        const int required = std::max(minimum.height(), content->heightForWidth(content->width()));
        const bool shortPage = pageScroll->viewport()->height() < required - extra;
        scroll->setMinimumHeight(shortPage ? body->minimumSizeHint().height() : 0);
    }
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (obj == scroll->viewport() && event->type() == QEvent::Resize)
            fitBands();
        if (pageScroll) {
            const bool resized = obj == pageScroll->viewport() && event->type() == QEvent::Resize;
            const bool relayout = event->type() == QEvent::LayoutRequest &&
                                  (obj == pageScroll->widget() || obj == body);
            if (resized || relayout)
                fitEditor();
        }
        return QWidget::eventFilter(obj, event);
    }
    QList<QPair<QString, Editor *>> destinations;
    enum class Part { Eq, Spatial, Both };

    void updateStatus() {
        const bool changed = !source.isEmpty() && !sameEq(original, plot->c);
        const auto label = source.isEmpty() ? QString("Custom") : source + (changed ? " · Modified" : "");
        if (preset->currentText() != label)
            preset->setItemText(preset->currentIndex(), label);
        preset->setToolTip(label);
        revert->setEnabled(changed);
        updatePreset->setEnabled(changed);
    }
    void refreshPresets() {
        auto names = presets.names();
        if (!names.contains(source))
            source.clear();
        original = presets.get(source);
        QSignalBlocker block(preset);
        preset->clear();
        if (source.isEmpty())
            preset->addItem("Custom", QString{});
        for (const auto &name : names)
            preset->addItem(name, name);
        preset->setCurrentIndex(source.isEmpty() ? 0 : preset->findData(source));
        updatePreset->setVisible(presets.isPersonal(source));
        updateStatus();
    }
    void applyPreset(const QString &name) {
        if (name.isEmpty())
            return;
        source = name;
        const auto bypass = plot->c.bypass;
        plot->c = presets.get(name);
        plot->c.bypass = bypass;
        rebuild();
        refreshPresets();
        save();
    }
    void storePreset(bool update) {
        auto name = source;
        if (!update) {
            QInputDialog dialog(this);
            dialog.setWindowTitle("Save EQ preset");
            dialog.setLabelText("Preset name");
            dialog.setOkButtonText("Save");
            dialog.setTextValue(source.isEmpty() ? QString() : source + " copy");
            while (true) {
                if (!dialog.exec())
                    return;
                name = dialog.textValue().trimmed();
                if (presets.available(name))
                    break;
                dialog.setLabelText("Choose a unique name of 1 to 64 characters.");
            }
        }
        if (!presets.store(name, plot->c, update)) {
            QMessageBox::warning(this, "EQ presets", "Could not save the preset.");
            return;
        }
        source = name;
        if (saveVoice)
            saveVoice(plot->c, source);
        else
            s.setValue(node(plot->id), "eq/preset", source);
        refreshPresets();
    }
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        // Another editor may have added or revised a preset.
        refreshPresets();
    }

    void copyTo(Editor &target, Part part, const QString &caption) {
        // Keep the destination tab on its own selection, even when viewing another output.
        const int id = target.plot->id / 3 * 3 + plot->id % 3;
        if (part != Part::Spatial) {
            writeSettings(s, id, plot->c);
            s.setValue(node(id), "eq/preset", source);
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
    QSlider *trim = new QSlider(Qt::Horizontal);
    void save() {
        auto &c = plot->c;
        if (saveVoice) {
            saveVoice(c, source);
        } else {
            publish(plot->id, c);
            writeSettings(s, plot->id, c);
            s.setValue(node(plot->id), "eq/preset", source);
        }
        plot->update();
        updateStatus();
        auto syncValue = [](QDoubleSpinBox *field, float value) {
            QSignalBlocker block(field);
            field->setValue(value);
        };
        for (int i = 0; i < c.count; i++) {
            const auto &b = c.b[i];
            const auto &row = bands.at(i);
            row.type->setCurrentIndex(b.type);
            row.gain->setEnabled(b.type != LowCut);
            syncValue(row.hz, b.hz);
            syncValue(row.gain, b.gain);
            syncValue(row.q, b.q);
        }
    }
    void rebuild() {
        bands.clear();
        secondHeader.clear();
        stacked = false;
        while (auto item = rows->takeAt(0)) {
            item->widget()->blockSignals(true);
            item->widget()->hide();
            item->widget()->deleteLater();
            delete item;
        }
        rows->setColumnMinimumWidth(6, 10);
        for (int j = 8; j <= 11; ++j)
            rows->setColumnStretch(j, 1);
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
            for (auto label : {"Band", "Type", "Hz", "Gain (dB)", "Q"}) {
                auto header = new QLabel(label);
                if (col)
                    secondHeader << header;
                rows->addWidget(header, 0, j++);
            }
        }
        for (int i = 0; i < c.count; i++) {
            int half = (c.count + 1) / 2, r = 1 + i % half, col = i < half ? 0 : 7;
            auto &b = c.b[i];
            auto l = new QLabel("●  " + QString::number(i + 1));
            l->setStyleSheet("color:" + color(i).name());
            rows->addWidget(l, r, col++);
            auto type = new QComboBox;
            type->addItems({"Peak", "Low shelf", "High shelf", "Low cut"});
            type->setCurrentIndex(b.type);
            rows->addWidget(type, r, col++);
            auto spin = [&](float &v, double lo, double hi, double step, int decimals = 2) {
                auto f = new QDoubleSpinBox;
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
                return f;
            };
            auto frequency = spin(b.hz, 20, 20000, 1);
            auto gain = spin(b.gain, -12, 12, .1);
            gain->setEnabled(b.type != LowCut);
            connect(type, &QComboBox::activated, this, [this, &b](int t) {
                b.type = t;
                if (t == LowCut)
                    b.gain = 0;
                save();
            });
            auto width = spin(b.q, .1, 12, .05, 3);
            width->setToolTip("Band width · Lower Q widens the curve, higher Q narrows it");
            auto del = new QPushButton("×");
            del->setEnabled(c.count > 1);
            del->setAccessibleName(QString("Remove band %1").arg(i + 1));
            rows->addWidget(del, r, col);
            bands.append(BandRow{l, type, frequency, gain, width, del});
            connect(del, &QPushButton::clicked, this, [this, i] {
                auto &c = plot->c;
                for (int k = i; k < c.count - 1; k++)
                    c.b[k] = c.b[k + 1];
                c.count--;
                rebuild();
                save();
            });
        }
        fitBands();
        plot->update();
    }

    void build(QHBoxLayout *bar, bool playback, std::function<bool(int)> fallback, QWidget *effects) {
        QWidget *content = this;
        if (playback)
            content = new PlaybackContent;
        auto layout = new QVBoxLayout(content);
        if (content != this) {
            // A hidden playback tab with expanded spatial controls must not
            // determine the minimum height of the mixer window.
            auto *outer = new QVBoxLayout(this);
            outer->setContentsMargins(0, 0, 0, 0);
            pageScroll = new QScrollArea;
            pageScroll->setFrameShape(QFrame::NoFrame);
            pageScroll->setWidgetResizable(true);
            pageScroll->setWidget(content);
            pageScroll->viewport()->installEventFilter(this);
            content->installEventFilter(this);
            body->installEventFilter(this);
            outer->addWidget(pageScroll);
            space = new spatial::Controls(s, fallback);
            layout->addWidget(space);
            plot->setMaximumHeight(420);
        }
        auto upper = new QHBoxLayout;
        upper->addWidget(plot, 1);
        if (effects)
            upper->addWidget(effects);
        layout->addLayout(upper, 1);
        auto reset = new QPushButton("Reset EQ");
        preset->setObjectName("eqPreset");
        preset->setAccessibleName("EQ preset");
        preset->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        preset->setMinimumContentsLength(12);
        preset->setMaximumWidth(270);
        auto saveAs = new QPushButton("Save as…");
        saveAs->setToolTip("Save bands and preamp as a new preset");
        revert->setToolTip("Reload the saved preset on this EQ only");
        updatePreset->setToolTip("Update this personal preset without changing other outputs");
        bar->addWidget(new QLabel("Preset"));
        bar->addWidget(preset, 2);
        bar->addWidget(revert);
        bar->addWidget(updatePreset);
        bar->addWidget(saveAs);
        connect(preset, &QComboBox::activated, this, [this](int i) { applyPreset(preset->itemData(i).toString()); });
        connect(revert, &QPushButton::clicked, this, [this] { applyPreset(source); });
        connect(saveAs, &QPushButton::clicked, this, [this] { storePreset(false); });
        connect(updatePreset, &QPushButton::clicked, this, [this] { storePreset(true); });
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
        body->setObjectName("eqBands");
        rows->setHorizontalSpacing(6);
        for (int j = 1; j <= 4; ++j)
            rows->setColumnStretch(j, 1);
        rows->setVerticalSpacing(5);
        rows->setContentsMargins(0, 3, 0, 3);
        rows->setAlignment(Qt::AlignTop);
        scroll->viewport()->installEventFilter(this);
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
        connect(reset, &QPushButton::clicked, this, [this] { applyPreset("Flat"); });
    }

  public:
    Editor(FilterSettings &settings, int id, QHBoxLayout *bar, std::function<bool(int)> fallback = {},
           QWidget *effects = nullptr)
        : s(settings), presets(settings, id == VoiceMic) {
        build(bar, id < PlaybackRoutes, std::move(fallback), effects);
        select(id);
    }
    Editor(FilterSettings &settings, QHBoxLayout *bar, LocalVoiceEq voice)
        : s(settings), presets(settings, true), saveVoice(std::move(voice.save)) {
        Q_ASSERT(saveVoice);
        plot->useLocalInput();
        plot->c = voice.curve;
        source = voice.preset;
        build(bar, false, {}, nullptr);
        refreshPresets();
        rebuild();
    }
    void collect(const float *stereo, int frames) { plot->collect(stereo, frames); }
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
        if (saveVoice)
            return;
        if (space)
            space->select(node(id), id);
        plot->id = id;
        plot->previous = 0;
        plot->c = load(s, id);
        source = s.value(node(id), "eq/preset", sameEq(plot->c, flat()) ? "Flat" : "").toString();
        refreshPresets();
        std::fill_n(plot->spectrum, Plot::L / 2, 0);
        rebuild();
    }
};
} // namespace eq
