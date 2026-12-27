#pragma once
#include "spatial_preview.h"
#include "spatial_stage.h"
#include <QElapsedTimer>

namespace spatial {
class Controls : public QWidget {
    FilterSettings &settings;
    QString key;
    int id = 0;
    Settings state;
    std::function<bool(int)> defaultSpeaker;
    QCheckBox *enabled = new QCheckBox("Spatial audio");
    QCheckBox *fullUpmix = new QCheckBox("Full stereo upmix");
    QPushButton *phones = new QPushButton("Headphones"), *speakers = new QPushButton("Speakers");
    QPushButton *reset = new QPushButton("Reset spatial");
    QLabel *warning = new QLabel("Headphone filters unavailable · Spatial audio bypassed");
    QWidget *details = new QWidget;
    Stage *stage = new Stage(state);
    QComboBox *selector = new QComboBox;
    QLabel *level = new QLabel;
    QCheckBox *mirror = new QCheckBox("Mirror left and right");
    QSlider *angle = new QSlider(Qt::Horizontal), *local = new QSlider(Qt::Horizontal);
    QDoubleSpinBox *degrees = new QDoubleSpinBox, *radius = new QDoubleSpinBox;
    QSlider *distance = new QSlider(Qt::Horizontal), *tune = new QSlider(Qt::Horizontal);
    QLabel *overallValue = new QLabel, *tuneValue = new QLabel;
    QComboBox *test = new QComboBox;
    QPushButton *play = new QPushButton("Play test");
    QLabel *testNote = new QLabel;
    Preview preview;
    bool previewing = false;
    QTimer pending;
    QElapsedTimer meterClock;

    bool bypassed() const { return !state.speaker && !head().data; }
    bool canTest() const { return state.enabled && id >= 0 && id < eq::PlaybackRoutes && id % 3 != 2 && !bypassed(); }
    void suggestMode() {
        if (!settings.value(key, "spatial/speaker").isValid())
            state.speaker = !head().data || (defaultSpeaker ? defaultSpeaker(id % 3) : id % 3 != 0);
    }

    void updateReadout() {
        const auto text = bypassed() ? QStringLiteral("Bypassed")
                                     : (previewing ? "Preview  ·  " : "Live  ·  ") + stage->levelText();
        if (level->text() != text)
            level->setText(text);
    }
    void updateTest() {
        const bool active = preview.active();
        if (previewing != active) {
            previewing = active;
            stage->clearLevels();
            if (!active && isVisible() && state.enabled && !bypassed())
                takePeaks(id); // discard live readings from before the source switch
        }
        play->setText(active ? "Stop test" : "Play test");
        test->setEnabled(canTest());
        play->setEnabled(canTest());
        QString message = preview.error();
        if (id % 3 == 2)
            message = "Listening tests are available on A0 and A1 only.";
        else if (bypassed())
            message = "Select Speakers to enable listening tests.";
        else if (message.isEmpty()) {
            message = QString("A%1 only   ·   ").arg(id % 3);
            switch (TestSound(test->currentData().toInt())) {
            case TestSound::Speaker:
                message += "Select a speaker on the map.";
                break;
            case TestSound::Rotate:
                message += "Sound circles the listener.";
                break;
            case TestSound::Stereo:
            case TestSound::Surround:
                message += "Footsteps, rain and speech";
                break;
            }
        }
        testNote->setText(message);
        updateReadout();
    }
    void startPreview() {
        if (!canTest() || !isVisible())
            return;
        flushPending();
        stage->clearLevels();
        preview.start(id, TestSound(test->currentData().toInt()), stage->selected, makeKernel(state));
        updateTest();
    }
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        stage->clearLevels();
        updateReadout();
        meterClock.start();
        if (state.enabled && !bypassed())
            takePeaks(id);
    }
    void hideEvent(QHideEvent *event) override {
        stage->cancelDrag();
        stopPreview();
        flushPending();
        QWidget::hideEvent(event);
    }
    // Updating the controls is cheap. Coalesce expensive filter rebuilds and
    // settings writes during a drag, always publishing the final position.
    void publish() {
        writeSettings(settings, key, state);
        const auto kernel = send(id, state);
        if (previewing)
            preview.updateKernel(kernel, stage->selected);
    }
    void flushPending() {
        if (pending.isActive()) {
            pending.stop();
            publish();
        }
    }
    void changed() {
        refreshValues();
        if (stage->dragging() || angle->isSliderDown() || local->isSliderDown() || distance->isSliderDown() ||
            tune->isSliderDown()) {
            if (!pending.isActive())
                pending.start();
        } else {
            pending.stop();
            publish();
        }
    }
    void setPosition(int a, int d) {
        auto range = angleRange(stage->selected);
        const auto pos = state.layout[stage->selected];
        if (pos.angle == std::clamp(a, range.first, range.second) && pos.distance == std::clamp(d, 0, 100))
            return;
        state.setPosition(stage->selected, a, d);
        changed();
    }
    void focusSpeaker(int index) {
        if (index < 0 || index == stage->selected)
            return;
        stage->selected = index;
        refreshValues();
        if (previewing && TestSound(test->currentData().toInt()) == TestSound::Speaker)
            preview.updateKernel(makeKernel(state), index);
    }
    void refreshValues() {
        QSignalBlocker a(angle), l(local), r(radius), g(degrees), d(distance), t(tune), s(selector);
        const int i = stage->selected;
        const auto pos = state.layout[i];
        const auto range = angleRange(i);
        selector->setCurrentIndex(i);
        angle->setRange(range.first, range.second);
        degrees->setRange(range.first, range.second);
        angle->setEnabled(range.first != range.second);
        degrees->setEnabled(angle->isEnabled());
        angle->setValue(pos.angle);
        degrees->setValue(pos.angle);
        local->setValue(pos.distance);
        radius->setValue(pos.distance);
        mirror->setEnabled(pairIndex(i) >= 0);
        mirror->setChecked(state.isLinked(i));
        mirror->setText(pairIndex(i) < 0 ? "Fixed direction" : "Mirror left and right");
        fullUpmix->setChecked(state.fullUpmix);
        distance->setValue(state.distance);
        overallValue->setText(QString::number(state.distance));
        tune->setValue(state.tuning);
        tuneValue->setText(QString::number(state.tuning));
        stage->update();
        updateReadout();
    }
    void refreshMode() {
        enabled->setChecked(state.enabled);
        (state.speaker ? speakers : phones)->setChecked(true);
        for (auto *button : {phones, speakers, reset})
            button->setVisible(state.enabled);
        details->setVisible(state.enabled);
        warning->setVisible(state.enabled && bypassed());
        fullUpmix->setVisible(state.enabled && !bypassed());
        if (isVisible() && state.enabled && !bypassed())
            takePeaks(id);
        else
            stopPreview();
        stage->clearLevels();
        updateTest();
        refreshValues();
    }

    static QLabel *heading(const QString &title) {
        auto label = new QLabel(title);
        label->setStyleSheet("QLabel{font-weight:bold}");
        label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        return label;
    }
    QVBoxLayout *speakerPanel() {
        auto column = new QVBoxLayout;
        column->setSpacing(6);
        auto title = new QHBoxLayout;
        title->addWidget(heading("7.1 virtual speakers"));
        title->addStretch();
        title->addWidget(level);
        level->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        level->setObjectName("spatialLevel");
        level->setToolTip("Selected speaker contribution before EQ, in dBFS.");
        column->addLayout(title);
        selector->setObjectName("spatialSpeaker");
        selector->setAccessibleName("Selected virtual speaker");
        for (int i = 0; i < 8; ++i)
            selector->addItem(labels[i] + "   ·   " + names[i]);
        column->addWidget(selector);
        connect(selector, &QComboBox::currentIndexChanged, this, [this](int i) { focusSpeaker(i); });
        auto position = new QGridLayout;
        auto field = [&](int row, QString caption, QSlider *slider, QDoubleSpinBox *value) {
            slider->setAccessibleName(caption);
            value->setAccessibleName(caption);
            value->setDecimals(0);
            value->setKeyboardTracking(false);
            value->setFixedWidth(84);
            value->setAlignment(Qt::AlignRight);
            position->addWidget(new QLabel(caption), row, 0);
            position->addWidget(slider, row, 1);
            position->addWidget(value, row, 2);
            connect(value, &QDoubleSpinBox::valueChanged, this,
                    [slider](double v) { slider->setValue(qRound(v)); });
        };
        angle->setObjectName("spatialAngle");
        local->setObjectName("spatialSpeakerDistance");
        degrees->setSuffix("°");
        local->setRange(0, 100);
        radius->setRange(0, 100);
        field(0, "Angle", angle, degrees);
        field(1, "Distance", local, radius);
        column->addLayout(position);
        connect(angle, &QSlider::valueChanged, this,
                [this](int v) { setPosition(v, state.layout[stage->selected].distance); });
        connect(local, &QSlider::valueChanged, this,
                [this](int v) { setPosition(state.layout[stage->selected].angle, v); });
        mirror->setObjectName("spatialMirror");
        mirror->setToolTip("Link this pair using the selected speaker’s angle and distance.");
        column->addSpacing(6);
        column->addWidget(mirror);
        connect(mirror, &QCheckBox::clicked, this, [this](bool checked) {
            state.setLinked(stage->selected, checked);
            changed();
        });
        auto match = new QPushButton("Match all distances");
        match->setToolTip("Move all speakers to the overall distance without changing their angles.");
        match->setObjectName("spatialMatch");
        column->addWidget(match, 0, Qt::AlignLeft);
        connect(match, &QPushButton::clicked, this, [this] {
            state.offsets.fill(0);
            state.setDistance(state.distance);
            changed();
        });
        return column;
    }
    QVBoxLayout *tuningPanel() {
        auto column = new QVBoxLayout;
        column->setSpacing(6);
        auto sliders = new QGridLayout;
        column->addLayout(sliders);
        sliders->setColumnStretch(1, 1);
        int line = 0;
        auto sliderRow = [&](QSlider *slider, const char *caption, QLabel *value, const char *left,
                             const char *right) {
            slider->setAccessibleName(caption);
            slider->setRange(0, 100);
            auto title = new QHBoxLayout;
            title->addWidget(heading(caption));
            title->addStretch();
            title->addWidget(value);
            sliders->addLayout(title, line++, 0, 1, 3);
            sliders->addWidget(new QLabel(left), line, 0);
            sliders->addWidget(slider, line, 1);
            sliders->addWidget(new QLabel(right), line++, 2, Qt::AlignRight);
        };
        tune->setObjectName("spatialTuning");
        tune->setToolTip("Performance keeps cues focused. Immersion brings out background sounds.");
        sliderRow(tune, "Tuning", tuneValue, "Performance", "Immersion");
        connect(tune, &QSlider::valueChanged, this, [this](int v) {
            state.tuning = v;
            changed();
        });
        sliders->setRowMinimumHeight(line++, 6);
        distance->setObjectName("spatialDistance");
        distance->setToolTip("Move the soundstage while preserving each speaker’s adjustments.");
        sliderRow(distance, "Overall distance", overallValue, "Near", "Far");
        connect(distance, &QSlider::valueChanged, this, [this](int v) {
            state.setDistance(v);
            changed();
        });
        column->addSpacing(6);
        column->addWidget(heading("Listening test"));
        auto row = new QHBoxLayout;
        test->setObjectName("spatialTest");
        test->setAccessibleName("Listening test");
        test->addItem("Selected speaker", int(TestSound::Speaker));
        test->addItem("360° rotation", int(TestSound::Rotate));
        test->addItem("Scene · Stereo", int(TestSound::Stereo));
        test->addItem("Scene · 7.1 surround", int(TestSound::Surround));
        play->setObjectName("spatialPlay");
        row->addWidget(test, 1);
        row->addWidget(play);
        column->addLayout(row);
        testNote->setWordWrap(true);
        testNote->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        testNote->setStyleSheet("QLabel{color:#b1b1c0}");
        testNote->setTextFormat(Qt::PlainText);
        column->addWidget(testNote);
        connect(test, &QComboBox::currentIndexChanged, this, [this] {
            if (previewing)
                startPreview();
            else
                updateTest();
        });
        connect(play, &QPushButton::clicked, this, [this] {
            if (previewing)
                stopPreview();
            else
                startPreview();
        });
        return column;
    }

  public:
    Settings currentSettings() const { return state; }
    void stopPreview() {
        preview.stop();
        updateTest();
    }
    Controls(FilterSettings &s, std::function<bool(int)> fallback = {})
        : settings(s), defaultSpeaker(std::move(fallback)) {
        setStyleSheet("QPushButton:disabled,QComboBox:disabled,QDoubleSpinBox:disabled,"
                      "QCheckBox:disabled{color:#9393a1}");
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        enabled->setObjectName("spatialEnabled");
        bar->addWidget(enabled);
        auto modes = new QButtonGroup(this);
        for (auto *button : {phones, speakers}) {
            button->setCheckable(true);
            modes->addButton(button);
            bar->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, button] {
                state.speaker = button == speakers;
                refreshMode();
                changed();
            });
        }
        phones->setEnabled(head().data != nullptr);
        phones->setToolTip("Simulate how sound reaches each ear.");
        speakers->setToolTip("Shape stereo balance, depth and reflections for two speakers.");
        fullUpmix->setObjectName("spatialFullUpmix");
        fullUpmix->setToolTip("Send stereo content to the virtual center, subwoofer, side and rear speakers. "
                               "Native surround takes priority.");
        bar->addWidget(fullUpmix);
        connect(fullUpmix, &QCheckBox::clicked, this, [this](bool checked) {
            state.fullUpmix = checked;
            changed();
        });
        bar->addWidget(warning);
        bar->addStretch();
        reset->setObjectName("spatialReset");
        bar->addWidget(reset);
        connect(reset, &QPushButton::clicked, this, [this] {
            state.reset();
            changed();
        });
        connect(enabled, &QCheckBox::clicked, this, [this](bool checked) {
            state.enabled = checked;
            if (checked)
                suggestMode();
            refreshMode();
            changed();
        });
        layout->addWidget(details);
        auto body = new QHBoxLayout(details);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(12);
        body->addWidget(stage, 0, Qt::AlignVCenter);
        body->addLayout(speakerPanel(), 4);
        auto rule = new QFrame;
        rule->setFrameShape(QFrame::VLine);
        rule->setStyleSheet("color:#424450");
        body->addWidget(rule);
        body->addLayout(tuningPanel(), 5);
        stage->choose = [this](int index) { focusSpeaker(index); };
        stage->moveSpeaker = [this](int a, int d) { setPosition(a, d); };
        stage->finished = [this] { flushPending(); };
        pending.setInterval(25);
        pending.setSingleShot(true);
        connect(&pending, &QTimer::timeout, this, [this] { publish(); });
        for (auto slider : {angle, local, tune, distance})
            connect(slider, &QSlider::sliderReleased, this, [this] { flushPending(); });
        refreshMode();
    }
    void updateMeters(bool numeric) {
        if (!isVisible() || window()->isMinimized() || !state.enabled || bypassed())
            return;
        if (preview.active() != previewing)
            updateTest();
        stage->advance(previewing ? preview.takePeaks() : takePeaks(id), meterClock.restart());
        if (numeric)
            updateReadout();
    }
    void select(QString path, int index) {
        stopPreview();
        stage->cancelDrag();
        flushPending();
        key = std::move(path);
        id = index;
        state = readSettings(settings, key, id);
        if (!state.enabled)
            suggestMode();
        stage->selected = 0;
        refreshMode();
    }
};
} // namespace spatial
