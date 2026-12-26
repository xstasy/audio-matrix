#include "meters.h"
#include "meter_engine.h"
#include "delay_settings.h"
#include "mixer_theme.h"
#include "../layout.h"

#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace MatrixMeters {
namespace {
QString formatLevel(float v, int digits = 1) {
    if (std::isnan(v))
        return QStringLiteral("—");
    return std::isfinite(v) ? QString::number(v, 'f', digits) : QStringLiteral("−∞");
}
QString keyOf(int output) {
    return "A" + QString::number(output);
}
QString timestamp(qint64 at) {
    return QDateTime::fromMSecsSinceEpoch(at).toString("HH:mm:ss");
}

class Plot final : public QWidget {
    QRectF area() const { return QRectF(rect()).adjusted(45, 12, -16, -34); }
    qreal x(qint64 at) const {
        auto a = area();
        return a.right() - qreal(end - at) / span * a.width();
    }
    qreal y(float db) const {
        auto a = area();
        return a.top() + a.height() * std::clamp(-db / 60.f, 0.f, 1.f);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const auto &theme = mixerTheme();
        p.fillRect(rect(), theme.panelBase);
        const auto a = area();
        p.setRenderHint(QPainter::Antialiasing);
        for (int db = 0; db >= -60; db -= 15) {
            p.setPen(theme.edge.darker(130));
            p.drawLine(QPointF(a.left(), y(db)), QPointF(a.right(), y(db)));
            p.setPen(theme.icon);
            p.drawText(QRectF(1, y(db) - 10, 36, 20), Qt::AlignVCenter | Qt::AlignRight, QString::number(db));
        }
        for (int i = 0; i <= 4; ++i) {
            const auto time = end - span * (4 - i) / 4;
            const auto tick = i == 4 ? QStringLiteral("Now") : timestamp(time);
            p.drawText(QRectF(std::min(x(time) - 36, width() - 67.), a.bottom() + 10, 72, 20),
                       Qt::AlignCenter, tick);
        }
        p.setClipRect(a.adjusted(-2, -3, 2, 3));
        QPainterPath line;
        bool gap = true;
        qint64 last = 0;
        for (const auto &s : points) {
            if (s.at < end - span || s.gap || !std::isfinite(s.shortTerm)) {
                gap = true;
                continue;
            }
            QPointF point(x(s.at), y(s.shortTerm));
            if (gap || s.at - last > 1800) {
                line.moveTo(point);
                line.lineTo(point.x() + 1, point.y());
            } else {
                line.lineTo(point);
            }
            gap = false;
            last = s.at;
        }
        p.setPen(QPen(theme.accent, 2));
        p.drawPath(line);
        p.setPen(QPen(theme.peak, 2));
        for (const auto &s : points)
            if (s.at >= end - span && s.truePeak > 0)
                p.drawLine(QPointF(x(s.at), a.top()), QPointF(x(s.at), a.top() + 9));
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (points.empty())
            return;
        const auto time = end - qint64((area().right() - event->position().x()) * span / area().width());
        auto it = std::lower_bound(points.begin(), points.end(), time - 500,
                                   [](auto &r, auto t) { return r.at < t; });
        if (it == points.end() || std::abs(it->at - time) > 1500) {
            QToolTip::hideText();
            return;
        }
        QString text = timestamp(it->at);
        if (it->gap)
            text += "   ·   No samples";
        else
            text +=
                "   ·   " + formatLevel(it->shortTerm) + " LUFS   ·   " + formatLevel(it->truePeak) + " dBTP";
        QToolTip::showText(event->globalPosition().toPoint(), text, this);
    }

  public:
    explicit Plot(QWidget *parent = nullptr) : QWidget(parent) {
        setMinimumSize(320, 130);
        setMouseTracking(true);
        setAccessibleName("Short-term loudness history");
    }
    std::deque<Reading> points;
    qint64 end = 0, span = 60000;
};

class Events final : public QAbstractTableModel {
    std::deque<Event> events;

  public:
    explicit Events(QObject *parent) : QAbstractTableModel(parent) {}
    void replace(std::deque<Event> next) {
        beginResetModel();
        events = std::move(next);
        endResetModel();
    }
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : int(events.size());
    }
    int columnCount(const QModelIndex & = {}) const override { return 4; }
    QVariant headerData(int column, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
            return {};
        static const QStringList names{"Time", "Channel", "Event", "Level"};
        return names.value(column);
    }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        const auto &item = events[events.size() - 1 - index.row()];
        const auto tp = item.kind == EventKind::InterSample;
        if (role == Qt::ForegroundRole && index.column() == 2)
            return tp ? mixerTheme().accent : mixerTheme().peak;
        if (role != Qt::DisplayRole)
            return {};
        if (index.column() == 0)
            return timestamp(item.at);
        if (index.column() == 1)
            return item.channel;
        if (index.column() == 2) {
            if (tp)
                return "Inter-sample";
            return item.kind == EventKind::FullScaleRun ? "Full-scale run" : "Sample over";
        }
        return formatLevel(item.peak, 2) + (tp ? " dBTP" : " dBFS");
    }
};
} // namespace

struct Page::State {
    Page *page;
    Engine engine;
    MatrixLayout::Layout layout;
    QSettings settings{"LocalAudio", "MeterPins"};
    QTableWidget *channels = new QTableWidget;
    QComboBox *pin = new QComboBox;
    QLabel *title = new QLabel, *status = new QLabel, *warnings = new QLabel, *phase = new QLabel;
    QPushButton *unpin = new QPushButton("Unpin"), *clear = new QPushButton("Reset readings");
    Plot *plot = new Plot;
    QTableView *alarms = new QTableView;
    Events *events = new Events(alarms);
    QLabel *metrics[6]{};
    struct Output {
        QString name;
        bool reserved = false;
        QWidget *row = nullptr;
        QDoubleSpinBox *ms = nullptr;
        QLabel *estimate = nullptr;
        QPushButton *suggest = nullptr, *click = nullptr;
    } outputs[3];
    QPushButton *compare = new QPushButton("Compare A0 + A1"), *stop = new QPushButton("Stop test");
    QLabel *flash = new QLabel;
    TestTone tone;
    QTimer *flashTimer;
    QStringList watched;
    QSet<QString> pins;
    QMap<QString, QString> labels;
    QMap<QString, Snapshot> live;
    qint64 lastPlot = 0;
    explicit State(Page *parent) : page(parent) {
        auto prefs = settings.value("channels").toStringList();
        pins = QSet<QString>(prefs.begin(), prefs.end());
        auto outer = new QVBoxLayout(page);
        outer->setContentsMargins(0, 0, 0, 0);
        auto scroller = new QScrollArea;
        scroller->setWidgetResizable(true);
        scroller->setFrameShape(QFrame::NoFrame);
        outer->addWidget(scroller);
        auto content = new QWidget;
        scroller->setWidget(content);
        auto stack = new QVBoxLayout(content);
        stack->setContentsMargins(14, 2, 14, 4);
        auto top = new QHBoxLayout;
        stack->addLayout(top, 1);
        auto side = new QGroupBox("Continuous meters");
        side->setMinimumWidth(270);
        side->setMaximumWidth(340);
        top->addWidget(side, 1);
        auto list = new QVBoxLayout(side);
        channels->setColumnCount(3);
        channels->setHorizontalHeaderLabels({"Mix", "LUFS · 3 s", "dBTP"});
        channels->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        for (int c : {1, 2})
            channels->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
        channels->verticalHeader()->hide();
        channels->verticalHeader()->setDefaultSectionSize(38);
        channels->setSelectionBehavior(QAbstractItemView::SelectRows);
        channels->setSelectionMode(QAbstractItemView::SingleSelection);
        channels->setEditTriggers(QAbstractItemView::NoEditTriggers);
        channels->setShowGrid(false);
        channels->setAccessibleName("Monitored mixes");
        list->addWidget(channels, 1);
        pin->setAccessibleName("Pin channel");
        list->addWidget(pin);
        auto hint = new QLabel("Outputs stay pinned. A pinned microphone waits until an app uses it.");
        hint->setWordWrap(true);
        list->addWidget(hint);
        auto right = new QVBoxLayout;
        top->addLayout(right, 3);
        auto header = new QHBoxLayout;
        title->setTextFormat(Qt::PlainText);
        title->setStyleSheet("font-size:18px;font-weight:600");
        header->addWidget(title);
        header->addWidget(status, 1);
        header->addWidget(unpin);
        header->addWidget(clear);
        right->addLayout(header);
        auto row = new QHBoxLayout;
        const QStringList names{"Momentary", "Short-term", "Integrated", "Range", "True peak", "Correlation"};
        for (int i = 0; i < 6; ++i) {
            auto card = new QGroupBox(names[i]);
            auto box = new QVBoxLayout(card);
            metrics[i] = new QLabel;
            metrics[i]->setStyleSheet("font-size:19px;font-weight:600");
            metrics[i]->setAccessibleName(names[i]);
            box->addWidget(metrics[i]);
            box->addWidget(new QLabel(i < 3 ? "LUFS" : i == 3 ? "LU" : i == 4 ? "dBTP" : "L / R"));
            row->addWidget(card, 1);
        }
        right->addLayout(row);
        right->addWidget(phase);
        auto graphHeader = new QHBoxLayout;
        graphHeader->addWidget(new QLabel("Short-term LUFS   ·   Red marks show peaks above 0 dBTP"), 1);
        auto span = new QComboBox;
        span->setAccessibleName("History timescale");
        for (int minutes : {1, 5, 15, 60})
            span->addItem(QString::number(minutes) + " min", minutes);
        graphHeader->addWidget(span);
        right->addLayout(graphHeader);
        right->addWidget(plot, 2);
        right->addWidget(warnings);
        alarms->setAccessibleName("Overload and clipping history");
        alarms->setModel(events);
        alarms->verticalHeader()->hide();
        alarms->verticalHeader()->setDefaultSectionSize(24);
        alarms->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        alarms->setShowGrid(false);
        alarms->setMinimumHeight(80);
        alarms->setMaximumHeight(155);
        alarms->setToolTip(
            "Inter-sample peaks may clip during conversion. Sample overs exceed full scale. "
            "A full-scale run means three or more consecutive samples at the same digital rail. "
            "This meter cannot verify clipping in a device or encoder.");
        right->addWidget(alarms, 1);
        buildDelay(stack);
        QObject::connect(span, &QComboBox::currentIndexChanged, page, [this, span] {
            plot->span = span->currentData().toInt() * 60000;
            plot->update();
        });
        QObject::connect(channels, &QTableWidget::currentCellChanged, page, [this] {
            lastPlot = 0;
            update();
        });
        QObject::connect(pin, &QComboBox::activated, page, [this](int index) {
            if (!index)
                return;
            const auto key = pin->itemData(index).toString();
            pins.insert(key);
            savePins();
            rebuild(key);
        });
        QObject::connect(unpin, &QPushButton::clicked, page, [this] {
            pins.remove(selected());
            savePins();
            rebuild();
        });
        QObject::connect(clear, &QPushButton::clicked, page, [this] {
            engine.reset(selected());
            lastPlot = 0;
            update();
        });
        auto timer = new QTimer(page);
        QObject::connect(timer, &QTimer::timeout, page, [this] {
            if (page->isVisible())
                update();
        });
        timer->start(100);
    }
    QString selected() const { return watched.value(channels->currentRow()); }
    void savePins() {
        settings.setValue("channels", QStringList(pins.begin(), pins.end()));
        settings.sync();
    }
    void rebuild(QString select = {}) {
        if (select.isEmpty())
            select = selected();
        Targets targets;
        labels.clear();
        watched.clear();
        pin->clear();
        pin->addItem("Pin another channel…");
        for (int i = 0; i < 3; ++i) {
            auto &out = outputs[i];
            const bool active = layout.enabled(i);
            out.row->setVisible(active);
            if (!active)
                continue;
            const auto key = keyOf(i);
            watched.append(key);
            labels.insert(key, i == 2 ? "A2 Stream" : key);
            targets.insert(key, {out.name, i, -1, out.reserved});
            out.ms->setEnabled(!out.reserved && !out.name.isEmpty());
            out.ms->setToolTip(out.name);
            {
                QSignalBlocker block(out.ms);
                out.ms->setValue(savedDelay(i, out.name) / 1000.);
            }
        }
        compare->setVisible(layout.a1);
        auto add = [&](const QString &key, const QString &name, int slot) {
            if (pins.contains(key)) {
                watched.append(key);
                labels.insert(key, name);
                targets.insert(key, {key, -1, slot, false});
            } else {
                pin->addItem(name, key);
            }
        };
        for (const auto &bus : layout.buses)
            add(bus.endpoint(), bus.name, bus.slot);
        add("voice_out", "Voice Mic", -1);
        pin->setEnabled(pin->count() > 1);
        engine.monitor(targets);
        {
            QSignalBlocker block(channels);
            channels->setRowCount(watched.size());
            for (int row = 0; row < watched.size(); ++row) {
                auto label = new QTableWidgetItem(labels.value(watched[row]));
                label->setToolTip(targets.value(watched[row]).endpoint);
                channels->setItem(row, 0, label);
                for (int column : {1, 2}) {
                    auto cell = new QTableWidgetItem("—");
                    cell->setTextAlignment(Qt::AlignCenter);
                    channels->setItem(row, column, cell);
                }
            }
            channels->selectRow(std::max(0, int(watched.indexOf(select))));
        }
        lastPlot = 0;
        update();
    }
    void update() {
        live = engine.snapshot();
        for (int i = 0; i < watched.size(); ++i) {
            auto &reading = live[watched[i]].reading;
            channels->item(i, 1)->setText(formatLevel(reading.shortTerm));
            channels->item(i, 2)->setText(formatLevel(reading.truePeak));
            channels->item(i, 2)->setForeground(reading.truePeak > 0 ? mixerTheme().peak : mixerTheme().icon);
        }
        const auto key = selected();
        const auto &mix = live[key];
        title->setText(labels.value(key));
        auto detail = mix.status.isEmpty() ? QStringLiteral("Connecting…") : mix.status;
        if (mix.rate)
            detail += QString("   ·   %1 Hz   ·   %2 ch").arg(mix.rate).arg(mix.channels.size());
        status->setText(detail);
        status->setToolTip(mix.channels.join(", "));
        unpin->setVisible(pins.contains(key));
        const auto &r = mix.reading;
        const float fields[] = {r.momentary, r.shortTerm, r.integrated, r.range, r.truePeak, r.correlation};
        for (int i = 0; i < 6; ++i)
            metrics[i]->setText(formatLevel(fields[i], i == 5 ? 2 : 1));
        phase->setText(r.correlation < 0
                           ? "Negative correlation. Some sound may cancel when mixed to mono."
                           : "Momentary covers 400 ms. Short-term covers 3 s. Integrated runs until reset.");
        auto now = QDateTime::currentMSecsSinceEpoch();
        if (lastPlot / 1000 != now / 1000) {
            lastPlot = now;
            auto history = engine.history(key);
            plot->points = std::move(history.readings);
            plot->end = now;
            plot->update();
            warnings->setText(QString("Overloads and clipping   ·   %1 in the last hour   ·   Peak per "
                                      "channel and event type each second")
                                  .arg(history.events.size()));
            events->replace(std::move(history.events));
        }
        for (int i = 0; i < 3; ++i) {
            auto &o = outputs[i];
            const auto &current = live[keyOf(i)];
            const double delay = current.latencyMs;
            const auto text = delay >= 0 ? QString("PipeWire  %1 ms").arg(delay, 0, 'f', 2)
                                         : QStringLiteral("No latency report");
            o.estimate->setText(text);
            const auto estimate =
                i < 2 && layout.a1 ? suggestedDelay(delay, live[keyOf(1 - i)].latencyMs) : -1;
            o.suggest->setVisible(i < 2 && layout.a1);
            o.suggest->setEnabled(estimate >= 0 && o.ms->isEnabled());
            o.suggest->setText(estimate < 0 ? "Use estimate" : QString("Use %1 ms").arg(estimate, 0, 'f', 2));
            const bool connected =
                !current.status.isEmpty() && current.status != "Offline" && current.status != "Bit-perfect";
            o.click->setEnabled(layout.enabled(i) && !o.name.isEmpty() && !o.reserved && connected);
            if (!o.click->isEnabled() && tone.keys.contains(keyOf(i)))
                stopTest();
        }
        compare->setEnabled(outputs[0].click->isEnabled() && outputs[1].click->isEnabled());
    }
    void buildDelay(QVBoxLayout *stack) {
        auto group = new QGroupBox("Output delay");
        auto body = new QHBoxLayout(group);
        auto table = new QVBoxLayout;
        body->addLayout(table, 1);
        for (int i = 0; i < 3; ++i) {
            auto &o = outputs[i];
            o.row = new QWidget;
            auto line = new QHBoxLayout(o.row);
            line->setContentsMargins(0, 0, 0, 0);
            const auto key = keyOf(i);
            line->addWidget(new QLabel(key));
            o.ms = new QDoubleSpinBox;
            o.ms->setRange(0, eq::MaxDelayUs / 1000.);
            o.ms->setSuffix(" ms");
            o.ms->setDecimals(2);
            o.ms->setKeyboardTracking(false);
            o.ms->setAccessibleName("Delay " + key);
            line->addWidget(o.ms);
            o.estimate = new QLabel;
            o.estimate->setMinimumWidth(140);
            line->addWidget(o.estimate, 1);
            o.suggest = new QPushButton;
            o.suggest->setAccessibleName("Apply delay estimate for " + key);
            line->addWidget(o.suggest);
            o.click = new QPushButton("Test " + key);
            o.click->setToolTip("Play five soft clicks with a visual flash");
            line->addWidget(o.click);
            table->addWidget(o.row);
            QObject::connect(o.ms, &QDoubleSpinBox::valueChanged, page, [this, i](double value) {
                auto &out = outputs[i];
                if (!saveDelay(i, out.name, unsigned(std::lround(value * 1000)))) {
                    QSignalBlocker block(out.ms);
                    out.ms->setValue(savedDelay(i, out.name) / 1000.);
                    QMessageBox::warning(page, "Output delay", "Could not save this delay.");
                }
            });
            QObject::connect(o.suggest, &QPushButton::clicked, page, [this, i] {
                const auto suggested = suggestedDelay(live[keyOf(i)].latencyMs, live[keyOf(1 - i)].latencyMs);
                if (suggested >= 0)
                    outputs[i].ms->setValue(suggested);
            });
            QObject::connect(o.click, &QPushButton::clicked, page, [this, i] {
                if (i == 2) {
                    const auto name = outputs[2].name;
                    if (QMessageBox::question(page, "Test A2 Stream",
                                              "Play five clicks on A2? Anyone recording or listening to the "
                                              "stream can hear them.",
                                              QMessageBox::Yes | QMessageBox::No,
                                              QMessageBox::No) != QMessageBox::Yes ||
                        name != outputs[2].name || !layout.a2)
                        return;
                }
                startTest({keyOf(i)});
            });
        }
        table->addStretch();
        auto right = new QVBoxLayout;
        auto buttons = new QHBoxLayout;
        buttons->addWidget(compare);
        buttons->addWidget(stop);
        stop->setEnabled(false);
        right->addLayout(buttons);
        flash->setAlignment(Qt::AlignCenter);
        flash->setFixedHeight(36);
        flash->setText("Sync test   ·   5 clicks");
        right->addWidget(flash);
        auto hint = new QLabel;
        hint->setObjectName("syncHint");
        hint->setWordWrap(true);
        hint->setText("Delay the faster output. Wireless buffering may need manual adjustment. "
                      "If audio is late at 0 ms, delay the video in your capture app.");
        hint->setMinimumWidth(285);
        hint->setMaximumWidth(490);
        right->addWidget(hint);
        right->addStretch();
        body->addLayout(right);
        stack->addWidget(group);
        QObject::connect(compare, &QPushButton::clicked, page, [this] { startTest({"A0", "A1"}); });
        QObject::connect(stop, &QPushButton::clicked, page, [this] { stopTest(); });
        flashTimer = new QTimer(page);
        flashTimer->setTimerType(Qt::PreciseTimer);
        QObject::connect(flashTimer, &QTimer::timeout, page, [this] {
            const auto elapsed = (monotonicNs() - tone.startNs) / 1000000;
            if (!page->isVisible() || page->window()->isMinimized() || elapsed >= TestCount * TestPeriodMs) {
                stopTest();
                return;
            }
            const bool lit = elapsed >= 0 && elapsed % TestPeriodMs < 90;
            flash->setText(elapsed < 0 ? "Ready…"
                                       : QString("%1   ·   %2 / %3")
                                             .arg(tone.keys.join(" + "))
                                             .arg(1 + elapsed / TestPeriodMs)
                                             .arg(TestCount));
            if (flash->property("lit").toBool() != lit) {
                flash->setProperty("lit", lit);
                flash->setStyleSheet(lit ? "background:white;color:black;font-weight:bold" : "");
            }
        });
    }
    void startTest(const QStringList &keys) {
        tone = {monotonicNs() + 1000000000, keys};
        engine.test(tone);
        flashTimer->start(8);
        stop->setEnabled(true);
    }
    void stopTest() {
        if (!tone.startNs)
            return;
        tone = {};
        engine.test({});
        flashTimer->stop();
        flash->setProperty("lit", false);
        flash->setStyleSheet("");
        flash->setText("Sync test   ·   5 clicks");
        stop->setEnabled(false);
    }
};

Page::Page(QWidget *parent) : QWidget(parent), state(new State(this)) {
    refreshLayout();
}
Page::~Page() = default;

void Page::refreshLayout() {
    state->stopTest();
    state->layout = MatrixLayout::load();
    QSet<QString> available{"voice_out"};
    for (const auto &bus : state->layout.buses)
        available.insert(bus.endpoint());
    if (!available.contains(state->pins)) {
        state->pins.intersect(available);
        state->savePins();
    }
    for (int i = 0; i < 3; ++i)
        if (!state->layout.enabled(i))
            eq::setDelayUs(i, 0);
    state->rebuild();
}

void Page::setOutput(int index, const QString &name, bool reserved) {
    if (index < 0 || index >= 3)
        return;
    auto &out = state->outputs[index];
    if (out.name == name && out.reserved == reserved)
        return;
    state->stopTest();
    out.name = name;
    out.reserved = reserved;
    eq::flushOutput(index);
    restoreDelay(index, reserved || !state->layout.enabled(index) ? QString{} : name);
    state->rebuild();
}
} // namespace MatrixMeters
