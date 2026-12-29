#include "visualizer.h"
#include "audio_session.h"
#include "visual_canvas.h"
#include "visual_dpad.h"
#include "visual_list.h"
#include "visual_monitors.h"
#include "visual_paint.h"
#include "visual_players.h"
#include "visual_track.h"
#include "mixer_theme.h"
#include "navigation_icons.h"

#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace Viz {
namespace {
QPushButton *button(QString name, QString tooltip, QWidget *parent, std::function<void()> handler) {
    auto b = new QPushButton(name, parent);
    b->setAccessibleName(tooltip);
    b->setToolTip(tooltip);
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);
    QObject::connect(b, &QPushButton::clicked, b, std::move(handler));
    return b;
}
QString shortLabel(const QString &text, int limit = 24) {
    return text.size() <= limit ? text : text.left(limit - 1) + QChar(0x2026);
}
QString style() {
    const auto &theme = mixerTheme();
    const auto &w = theme.window;
    const auto edge = theme.highContrast ? theme.edge : w.control.lighter(148);
    const auto text = theme.highContrast ? QColor(Qt::white) : theme.icon;
    const auto accent = theme.highContrast ? text : theme.accent;
    // Both windows use the same rules. Keep colors on the controls themselves
    // so Qt can repolish open panels and combo popups on a live theme change.
    return QString(R"(
     QWidget#visualView, QWidget#visualView QDialog { background:%1; color:%6; }
     QFrame#visualPanel, QFrame#visualTools, QFrame#visualMix {
        background:%1; color:%6; border:1px solid %7; border-radius:10px; }
     QFrame#visualPanel QWidget, QFrame#visualTools QWidget, QFrame#visualMix QWidget,
     QWidget#visualView QLabel {
        font:10pt "Noto Sans"; background:transparent; color:%6;
        selection-background-color:%4; selection-color:%6; }
     QWidget#visualView QLabel#visualTitle { font-weight:600; font-size:11pt; color:%8; }
     QWidget#visualView QLabel#visualNotice {
        background:%1; border:1px solid %7; color:%8; padding:5px 10px; border-radius:6px; }
     QWidget#visualView QLabel#visualOffline { color:%8; }
     QWidget#visualView QLabel#visualRateDetail { color:%6; font-size:9pt; }
     QWidget#visualView QPushButton, QWidget#visualView QComboBox {
        background:%2; color:%6; border:1px solid %11; border-radius:6px; padding:5px 7px; margin:0; }
     QWidget#visualView QPushButton:hover, QWidget#visualView QComboBox:hover { background:%5; }
     QWidget#visualView QPushButton:checked, QWidget#visualView QPushButton:pressed {
        background:%4; border-color:%8; }
     QWidget#visualView QLineEdit, QWidget#visualView QAbstractSpinBox {
        background:%3; color:%6; border:1px solid %7; border-radius:5px; padding:5px; }
     QWidget#visualView QAbstractSpinBox QLineEdit { border:0; padding:0; }
     QWidget#visualView QPushButton:disabled, QWidget#visualView QAbstractSpinBox:disabled,
     QWidget#visualView QLineEdit:disabled { color:%10; }
     QWidget#visualView QMenu, QWidget#visualView QComboBox QAbstractItemView {
        background:%2; color:%6; border:1px solid %7; selection-background-color:%4;
        selection-color:%6; padding:4px; }
     QWidget#visualView QMenu::item { padding:6px 12px; }
     QWidget#visualView QListWidget {
        background:%3; color:%6; border:1px solid %11; border-radius:5px; outline:none; }
     QWidget#visualView QListWidget::item { padding:6px 30px; border-radius:4px; }
     QWidget#visualView QListWidget::item:hover { background:%5; }
     QWidget#visualView QListWidget::item:selected, QWidget#visualView QMenu::item:selected,
     QWidget#visualView QComboBox QAbstractItemView::item:selected { background:%4; color:%6; }
     QWidget#visualView QScrollArea { border:0; }
     QWidget#visualView QScrollBar:vertical { background:%3; width:10px; margin:0; border:0; }
     QWidget#visualView QScrollBar::handle:vertical {
        background:%7; border-radius:4px; min-height:26px; }
     QWidget#visualView QScrollBar::handle:vertical:hover { background:%9; }
     QWidget#visualView QScrollBar::add-line:vertical, QWidget#visualView QScrollBar::sub-line:vertical {
        height:0; border:0; }
     QWidget#visualView QScrollBar::add-page:vertical, QWidget#visualView QScrollBar::sub-page:vertical {
        background:transparent; }
     QWidget#visualView QSlider::groove:horizontal { height:4px; background:%7; border-radius:2px; }
     QWidget#visualView QSlider::sub-page:horizontal { background:%9; border-radius:2px; }
     QWidget#visualView QSlider::handle:horizontal {
        background:%8; width:12px; margin:-4px 0; border-radius:6px; }
     QWidget#visualView QCheckBox::indicator {
        width:14px; height:14px; border-radius:4px; border:1px solid %7; background:%2; }
     QWidget#visualView QCheckBox::indicator:checked { background:%9; border:2px solid %8; width:12px; height:12px; }
     QWidget#visualView QCheckBox::indicator:hover { border-color:%8; }
     QWidget#visualView QPushButton:focus, QWidget#visualView QComboBox:focus,
     QWidget#visualView QAbstractSpinBox:focus, QWidget#visualView QLineEdit:focus,
     QWidget#visualView QListWidget:focus { border-color:%8; }
    )")
        .arg(w.background.name(), w.control.name(), w.field.name(), w.checked.name(), w.hover.name(),
             text.name(), edge.name(), accent.name(), w.slider.name())
        .arg(text.darker(145).name(), theme.highContrast ? edge.name() : QString("transparent"));
}

QFrame *panel(QWidget *parent, const QString &name) {
    auto frame = new QFrame(parent);
    frame->setObjectName(name);
    frame->setAttribute(Qt::WA_StyledBackground);
    auto box = new QVBoxLayout(frame);
    box->setContentsMargins(12, 12, 12, 12);
    box->setSpacing(8);
    frame->hide();
    return frame;
}
QLabel *label(QString text, QWidget *parent) {
    auto item = new QLabel(text, parent);
    item->setTextFormat(Qt::PlainText);
    return item;
}
QHBoxLayout *heading(QFrame *frame, const QString &name) {
    auto row = new QHBoxLayout;
    auto title = label(name, frame);
    title->setObjectName("visualTitle");
    row->addWidget(title, 1);
    static_cast<QVBoxLayout *>(frame->layout())->addLayout(row);
    return row;
}
QScrollArea *scrollPanel(QFrame *frame) {
    auto area = new QScrollArea(frame);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    frame->layout()->addWidget(area);
    return area;
}

void vortexPlacement(QVBoxLayout *layout, Look &look, const std::function<void()> &edit) {
    auto body = layout->parentWidget();
    auto mode = new QComboBox(body);
    mode->setObjectName("goldVortexPlacement");
    mode->setAccessibleName("Vortex placement");
    mode->setToolTip("Automatic follows the river. Manual pins both currents at the positions you choose.");
    mode->addItems({"Automatic", "Manual"});
    mode->setCurrentIndex(look.vortexOverride ? 1 : 0);
    auto title = label(mode->accessibleName(), body);
    title->setBuddy(mode);
    layout->addWidget(title);
    layout->addWidget(mode);

    auto positions = new QWidget(body);
    auto grid = new QGridLayout(positions);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->addWidget(label("X", positions), 0, 1);
    grid->addWidget(label("Y", positions), 0, 2);
    const auto points = look.vortices();
    std::array<QDoubleSpinBox *, 4> fields;
    for (int i = 0; i < 4; ++i) {
        const QString current = i < 2 ? "Whirlpool" : "Updraft";
        const QString axis = i % 2 ? "Y" : "X";
        const int row = 1 + i / 2;
        if (i % 2 == 0)
            grid->addWidget(label(current, positions), row, 0);
        auto field = new QDoubleSpinBox(positions);
        fields[i] = field;
        field->setObjectName("gold" + current + axis);
        field->setAccessibleName(current + " " + axis);
        field->setToolTip(i % 2 ? "Top of the oil at 0, bottom at 1." : "Left edge of the oil at 0, right at 1.");
        field->setDecimals(3);
        field->setRange(0, 1);
        field->setSingleStep(.01);
        field->setKeyboardTracking(false);
        field->setValue(points[i]);
        grid->addWidget(field, row, 1 + i % 2);
        QObject::connect(field, &QDoubleSpinBox::valueChanged, positions, [&look, i, edit](double n) {
            if (look.vortexOverride) {
                (*look.vortexOverride)[i] = float(n);
                edit();
            }
        });
    }
    layout->addWidget(positions);
    positions->setVisible(look.vortexOverride.has_value());
    QObject::connect(mode, &QComboBox::activated, body, [&look, positions, fields, edit](int index) {
        if (index == 1) {
            // Begin at the current seed's positions, including after a reroll.
            look.vortexOverride = look.vortices();
            for (int i = 0; i < 4; ++i) {
                const QSignalBlocker hold(fields[i]);
                fields[i]->setValue((*look.vortexOverride)[i]);
            }
        } else {
            look.vortexOverride.reset();
        }
        positions->setVisible(index == 1);
        edit();
    });
}

void liquidPaint(QVBoxLayout *layout, Look &look, const Look &base, const std::function<void()> &edit) {
    const auto palettes = paintPalettes(base);
    auto body = layout->parentWidget();
    auto title = label("Liquid paint", body);
    auto choice = new QComboBox(body);
    title->setBuddy(choice);
    choice->setObjectName("goldPaintPalette");
    choice->setAccessibleName("Liquid paint palette");
    choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    choice->setPlaceholderText("Custom colors");
    for (const auto &palette : palettes)
        choice->addItem(palette.name);
    layout->addWidget(title);
    layout->addWidget(choice);
    auto row = new QHBoxLayout;
    layout->addLayout(row);
    const std::array<QColor *, 3> colors{&look.color, &look.second, &look.third};
    std::array<QPushButton *, 3> swatches;
    for (int i = 0; i < 3; ++i) {
        auto swatch = new QPushButton(body);
        swatch->setObjectName(QString("goldPaint%1").arg(i + 1));
        swatch->setAccessibleName(QString("Liquid paint %1").arg(i + 1));
        swatch->setCursor(Qt::PointingHandCursor);
        swatch->setIconSize({42, 17});
        swatches[i] = swatch;
        row->addWidget(swatch, 1);
    }
    // Match the actual colors after opening a preset. An individually edited
    // mix has no palette index to keep in sync with the saved colors.
    auto refresh = [choice, palettes, colors, swatches] {
        choice->setCurrentIndex(-1);
        for (int i = 0; i < palettes.size(); ++i)
            if (palettes[i].colors == std::array{*colors[0], *colors[1], *colors[2]})
                choice->setCurrentIndex(i);
        for (int i = 0; i < 3; ++i) {
            QPixmap chip(swatches[i]->iconSize());
            chip.fill(*colors[i]);
            swatches[i]->setIcon(chip);
            swatches[i]->setToolTip(swatches[i]->accessibleName() + " · " + colors[i]->name());
        }
    };
    refresh();
    QObject::connect(choice, &QComboBox::activated, body, [palettes, &look, refresh, edit](int n) {
        palettes.at(n).apply(look);
        refresh();
        edit();
    });
    for (int i = 0; i < 3; ++i) {
        auto swatch = swatches[i];
        QObject::connect(swatch, &QPushButton::clicked, body, [swatch, color = colors[i], refresh, edit] {
            const QColor picked = QColorDialog::getColor(*color, swatch, swatch->accessibleName());
            if (picked.isValid() && picked != *color) {
                *color = picked;
                refresh();
                edit();
            }
        });
    }
}
} // namespace

class View final : public QWidget {
  public:
    Page *page;
    Settings &state;
    Canvas *canvas = nullptr;
    QFrame *browser, *editor, *tools, *mix;
    QPushButton *openLibrary, *openSettings, *sourceButton, *trackButton, *shuffleButton;
    QPushButton *detach, *full, *pinLeft, *pinRight;
    QLabel *message, *notice;
    VisualList *list;
    QComboBox *groups;
    QLineEdit *search;
    QScrollArea *parameters, *inputs;
    QComboBox *mode;
    QPointer<QComboBox> rate;
    QPointer<QLabel> rateDetail;
    QPointer<QComboBox> spectrumBands;
    QPointer<QComboBox> trackStyle;
    QPointer<QCheckBox> shuffle;
    QPointer<QSpinBox> interval;
    QPointer<QDoubleSpinBox> fadeTime;
    QPointer<QLabel> shuffleHint;
    TrackOverlay *leftTrack, *rightTrack;
    QCheckBox *overrideMix;
    QLabel *mixHint;
    QTimer idle;
    bool floating, expanded = false, left = false, right = false, failed = false;
    View(Page *owner, bool floating);
    void arrange();
    void arrangeTracks();
    void sync();
    void syncSources();
    void showMix(QPoint at);
    void showBrowser();
    void showEditor();
    void fillBrowser(bool keepScroll = false);
    void fillSettings();
    void syncRate();
    void syncTrackStyle();
    void syncShuffle();
    void fillMix();
    void reveal();
    void closeOverlays();
    QPointer<QScreen> fullscreenTarget;
    void toggleFullscreen(QScreen *target = nullptr);
    void monitorMenu();
    bool controller() const { return !floating && page->detached; }
    bool visibleVisual() const { return isVisible() && !window()->isMinimized() && !controller() && !failed; }
    bool leftPinned() const { return !floating && state.libraryPinned; }
    bool rightPinned() const { return !floating && state.settingsPinned; }
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void closeEvent(QCloseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
};

View::View(Page *owner, bool isFloating)
    : QWidget(isFloating ? nullptr : owner), page(owner), state(owner->settings), floating(isFloating) {
    setObjectName("visualView");
    setWindowTitle("Visualizer · Audio Matrix");
    setAttribute(Qt::WA_StyledBackground);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setMinimumSize(380, 320);
    tools = new QFrame(this);
    tools->setObjectName("visualTools");
    auto controls = new QHBoxLayout(tools);
    controls->setContentsMargins(6, 6, 6, 6);
    controls->setSpacing(5);
    auto action = [&](QString text, QString hint, std::function<void()> fn) {
        auto b = button(text, hint, tools, std::move(fn));
        controls->addWidget(b);
        return b;
    };
    openLibrary = action("Visuals", "Browse visuals · Up / Down to switch effects", [this] { showBrowser(); });
    openLibrary->setObjectName("visualBrowser");
    shuffleButton = action({}, "Shuffle favorites", [this] { page->setShuffle(shuffleButton->isChecked()); });
    shuffleButton->setObjectName("visualToggleShuffle");
    shuffleButton->setIconSize(QSize(18, 18));
    sourceButton = action("Aux", "Audio sources", [this] { showMix(sourceButton->mapTo(this, QPoint())); });
    sourceButton->setObjectName("visualSources");
    trackButton = action("Now playing", "Now playing", [this] {
        state.toggleTracks();
        page->trackStyleChanged();
    });
    trackButton->setObjectName("visualToggleTracks");
    openSettings = action("Settings", "Presets and settings", [this] { showEditor(); });
    openSettings->setObjectName("visualSettings");
    detach = action("↗", "Detach or return to tab", [this] {
        if (floating || controller())
            page->returnToTab();
        else
            page->showView(false, screen());
    });
    detach->setObjectName("visualDetach");
    full = action("⛶", "Fullscreen · double-click or F11", [this] { toggleFullscreen(); });
    full->setObjectName("visualFullscreen");
    action("▾", "Choose fullscreen monitor", [this] { monitorMenu(); });
    for (auto b : {openLibrary, shuffleButton, sourceButton, trackButton, openSettings})
        b->setCheckable(true);

    browser = panel(this, "visualPanel");
    editor = panel(this, "visualPanel");
    auto panelTitle = [this](QFrame *frame, bool library) {
        auto row = heading(frame, library ? "Visuals" : "Settings");
        auto pin = button("Pin", library ? "Pin visual browser" : "Pin settings", frame, [this, library] {
            bool &value = library ? state.libraryPinned : state.settingsPinned;
            value = !value;
            if (library)
                left = !value;
            else
                right = !value;
            page->changed();
            arrange();
        });
        pin->setCheckable(true);
        pin->setObjectName(library ? "visualPinBrowser" : "visualPinSettings");
        pin->setVisible(!floating);
        row->addWidget(pin);
        row->addWidget(button("×", "Close panel", frame, [this, library] {
            if (library) {
                left = false;
                if (!floating)
                    state.libraryPinned = false;
            } else {
                right = false;
                if (!floating)
                    state.settingsPinned = false;
            }
            page->changed();
            setFocus();
            arrange();
        }));
        return pin;
    };
    pinLeft = panelTitle(browser, true);
    pinRight = panelTitle(editor, false);
    search = new QLineEdit(browser);
    search->setPlaceholderText("Search visuals");
    search->setClearButtonEnabled(true);
    search->setObjectName("visualSearch");
    browser->layout()->addWidget(search);
    groups = new QComboBox(browser);
    groups->setAccessibleName("Category");
    groups->addItem("All categories");
    for (const auto &v : catalog())
        if (groups->findText(v.category) < 0)
            groups->addItem(v.category);
    browser->layout()->addWidget(groups);
    list = new VisualList(state, browser);
    connect(list, &VisualList::favoritesChanged, this, [this] {
        for (auto view : {page->tab, page->detached})
            if (view)
                view->fillBrowser(true);
        page->syncShuffle();
    });
    browser->layout()->addWidget(list);
    connect(search, &QLineEdit::textChanged, this, [this] { fillBrowser(); });
    connect(groups, &QComboBox::currentIndexChanged, this, [this] { fillBrowser(); });
    connect(list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
        if (item)
            page->choose(item->data(Qt::UserRole).toInt());
    });
    connect(list, &QListWidget::itemActivated, this, [this] {
        left = false;
        arrange();
        setFocus();
    });
    connect(search, &QLineEdit::returnPressed, this, [this] {
        if (list->count()) {
            const auto exact = list->findItems(search->text().trimmed(), Qt::MatchFixedString);
            list->setCurrentItem(exact.isEmpty() ? list->item(0) : exact.first());
            list->setFocus();
        }
    });
    parameters = scrollPanel(editor);
    mix = panel(this, "visualMix");
    auto title = heading(mix, "Audio sources");
    title->addWidget(button("×", "Close audio sources", mix, [this] {
        mix->hide();
        arrange();
        reveal();
        setFocus();
    }));
    overrideMix = new QCheckBox("Override for this visual", mix);
    mix->layout()->addWidget(overrideMix);
    mode = new QComboBox(mix);
    mode->setObjectName("visualLevelMode");
    overrideMix->setObjectName("visualOverride");
    mode->setAccessibleName("Visualizer audio levels");
    mode->addItems({"Follow mixer", "Normalize sources", "Independent visual gain"});
    mix->layout()->addWidget(mode);
    inputs = scrollPanel(mix);
    mixHint = label("", mix);
    mixHint->setWordWrap(true);
    mix->layout()->addWidget(mixHint);
    connect(overrideMix, &QCheckBox::clicked, this, [this](bool checked) {
        state.setCustomMix(checked);
        page->updateSources(this);
        fillMix();
    });
    connect(mode, &QComboBox::activated, this, [this](int n) {
        state.mix().mode = LevelMode(n);
        page->updateSources(this);
        fillMix();
    });

    notice = label({}, this);
    notice->setAttribute(Qt::WA_TransparentForMouseEvents);
    notice->setObjectName("visualNotice");
    message = label({}, this);
    message->setAlignment(Qt::AlignCenter);
    message->setWordWrap(true);
    message->setAttribute(Qt::WA_TransparentForMouseEvents);
    notice->hide();
    message->hide();
    leftTrack = new TrackOverlay(this);
    rightTrack = new TrackOverlay(this);
    leftTrack->setObjectName("visualTrackLeft");
    rightTrack->setObjectName("visualTrackRight");
    // Adding a QQuickWidget after the top-level window has a native surface
    // can recreate it, reenter showEvent and invalidate HDR subsurfaces.
    const auto api = QQuickWindow::graphicsApi();
    if (api == QSGRendererInterface::Software || api == QSGRendererInterface::Null ||
        QGuiApplication::platformName() == "offscreen") {
        failed = true;
        message->setText("Visualizer needs a Vulkan or OpenGL desktop session.");
    } else {
        canvas = new Canvas(this, &page->history);
        connect(canvas, &QQuickWidget::sceneGraphError, this, [this](auto, QString error) {
            failed = true;
            message->setText("Could not start the visualizer.\n" + error);
            QTimer::singleShot(0, this, [this] {
                arrange();
                page->adjustCapture();
            });
        });
    }

    idle.setSingleShot(true);
    idle.setInterval(2600);
    connect(&idle, &QTimer::timeout, this, [this] {
        if (!isVisible() || controller())
            return;
        if (tools->underMouse() || left || right || mix->isVisible() || QApplication::activePopupWidget() ||
            (QApplication::focusWidget() && tools->isAncestorOf(QApplication::focusWidget()) &&
             QApplication::focusWidget()->testAttribute(Qt::WA_KeyboardFocusChange))) {
            idle.start();
            return;
        }
        tools->hide();
        arrangeTracks();
        if (expanded)
            setCursor(Qt::BlankCursor);
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *next) {
        if (next && isVisible() && (next == this || isAncestorOf(next)))
            reveal();
    });
}

void View::fillBrowser(bool keepScroll) {
    list->populate(search->text().trimmed(), groups->currentIndex() > 0 ? groups->currentText() : QString(),
                   keepScroll);
}

void View::syncTrackStyle() {
    const bool visible = state.trackStyle != TrackStyle::Off;
    trackButton->setChecked(visible);
    trackButton->setToolTip(visible ? "Hide artists, titles and album covers" : "Restore the last Now playing style");
    if (trackStyle)
        trackStyle->setCurrentIndex(int(state.trackStyle));
}

void View::syncShuffle() {
    const bool ready = state.favorites.size() >= 2;
    const QString hint = ready ? QString("Shuffle favorites · %1 s interval · %2 s fade")
                                     .arg(state.shuffleInterval).arg(state.shuffleTransitionMs / 1000.)
                               : QString("Star at least two visuals to shuffle.");
    shuffleButton->setIcon(NavigationIcons::draw(NavigationIcons::Shuffle, mixerTheme().icon));
    shuffleButton->setEnabled(ready || state.shuffle);
    shuffleButton->setChecked(state.shuffle);
    shuffleButton->setToolTip(hint);
    if (!shuffle)
        return;
    shuffle->setEnabled(ready || state.shuffle);
    shuffle->setChecked(state.shuffle);
    shuffle->setToolTip(hint);
    shuffleHint->setText(hint);
    shuffleHint->setVisible(!ready);
    const QSignalBlocker hold(interval), fade(fadeTime);
    interval->setValue(state.shuffleInterval);
    fadeTime->setValue(state.shuffleTransitionMs / 1000.);
}

void View::syncRate() {
    if (!rate)
        return;
    const auto display = page->displayRate;
    const auto &choice = page->performance;
    const QStringList levels = {"Low", "Medium", "High", "Very High", "Ultra"};
    auto mode = levels.value(int(choice.level));
    const auto fps = state.targetFps(display, choice);
    rateDetail->setVisible(state.frameRate <= 0);
    if (state.frameRate == Settings::followDisplay)
        mode = choice.displayOverrideHz ? "Display override" : "Display";
    else if (choice.displayOverrideHz)
        mode += " · Display override";
    else if (choice.fixedHz)
        mode = "Fixed";
    else if (choice.level == MeterPerformance::High)
        mode += " · Match display";
    rateDetail->setText(QString("%1 · %2 Hz").arg(mode).arg(fps, 0, 'g', 5));
    int i = rate->findData(state.frameRate);
    if (i < 0) {
        i = rate->count() - 1;
        rate->insertItem(i, QString("%1 FPS").arg(state.frameRate), state.frameRate);
    }
    rate->setCurrentIndex(i);
}

void View::fillSettings() {
    auto body = new QWidget;
    auto layout = new QVBoxLayout(body);
    layout->setContentsMargins(1, 1, 7, 1);
    layout->setSpacing(8);
    const auto &v = state.visual();
    auto title = label(v.name, body);
    title->setWordWrap(true);
    layout->addWidget(title);
    auto presets = new QComboBox(body);
    presets->setObjectName("visualPresets");
    presets->setAccessibleName("Preset");
    presets->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    presets->setMinimumContentsLength(8);
    presets->addItems(v.presetNames);
    const QStringList names = state.personal.keys();
    for (const auto &name : names)
        presets->addItem("★ " + name);
    presets->setCurrentIndex(-1);
    presets->setPlaceholderText("Custom settings");
    const auto look = state.look.save();
    for (int i = 0; i < presets->count(); ++i)
        if ((i < v.presets.size() ? v.style(i, state.look.text)
                                  : state.personal.value(names[i - v.presets.size()]))
                .save() == look)
            presets->setCurrentIndex(i);
    layout->addWidget(presets);
    auto actions = new QHBoxLayout;
    layout->addLayout(actions);
    auto save = button("Save as…", "Save a personal preset", body, [this] {
        bool ok = false;
        auto name = QInputDialog::getText(this, "Save preset", "Preset name", QLineEdit::Normal, {}, &ok)
                        .trimmed()
                        .left(64);
        if (!ok || name.isEmpty())
            return;
        if (state.personal.contains(name) &&
            QMessageBox::question(this, "Replace preset", "Replace “" + name + "”?") != QMessageBox::Yes)
            return;
        state.personal[name] = state.look;
        state.newTerrainOnOpen = false;
        page->changed(true);
    });
    auto remove = button("Delete", "Delete a personal preset", body, [this, presets, names] {
        const int pos = presets->currentIndex() - state.visual().presets.size();
        if (pos < 0 || pos >= names.size())
            return;
        if (QMessageBox::question(this, "Delete preset", "Delete “" + names[pos] + "”?") != QMessageBox::Yes)
            return;
        state.personal.remove(names[pos]);
        page->changed(true);
    });
    remove->setEnabled(presets->currentIndex() >= v.presets.size());
    actions->addWidget(save);
    actions->addWidget(remove);
    actions->addWidget(button("Reset", "Reset to defaults", body, [this] {
        state.look = state.visual().presets.first();
        state.newTerrainOnOpen = state.visual().name == "Gold Rivers";
        page->changed(true);
    }));
    connect(presets, &QComboBox::activated, body, [this, names](int index) {
        auto &entries = state.visual().presets;
        state.look = index < entries.size() ? state.visual().style(index, state.look.text)
                                            : state.personal.value(names.value(index - entries.size()));
        state.newTerrainOnOpen = false;
        page->changed(true);
    });
    auto timing = new QHBoxLayout;
    timing->addWidget(label("Frame rate", body));
    rate = new QComboBox(body);
    rate->setObjectName("visualRate");
    rate->setAccessibleName("Visualizer frame rate");
    rate->setToolTip(
        "Follow Settings uses Meter performance for all visuals. A fixed target only changes Visualizer.");
    rate->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    rate->addItem("Follow Settings", Settings::followSettings);
    rate->addItem("Match display", Settings::followDisplay);
    for (int fps : {15, 24, 30, 48, 50, 60, 75, 90, 100, 120, 144, 165, 180, 200, 240, 360, 480})
        rate->addItem(QString("%1 FPS").arg(fps), fps);
    rate->addItem("Custom…", -2);
    timing->addWidget(rate, 1);
    layout->addLayout(timing);
    rateDetail = label({}, body);
    rateDetail->setObjectName("visualRateDetail");
    rateDetail->setWordWrap(true);
    layout->addWidget(rateDetail);
    syncRate();
    connect(rate, &QComboBox::activated, body, [this](int index) {
        int fps = rate->itemData(index).toInt();
        if (fps == -2) {
            bool ok = false;
            fps = QInputDialog::getInt(this, "Visualizer frame rate", "Target frames per second",
                                       qRound(state.targetFps(page->displayRate, page->performance)),
                                       Settings::minFps, Settings::maxFps, 1, &ok);
            if (!ok) {
                syncRate();
                return;
            }
        }
        page->setRate(fps);
    });
    auto fidelity = new QHBoxLayout;
    auto fidelityLabel = label("Spectrum fidelity", body);
    fidelityLabel->setWordWrap(true);
    fidelity->addWidget(fidelityLabel);
    spectrumBands = new QComboBox(body);
    spectrumBands->setObjectName("visualSpectrumBands");
    spectrumBands->setAccessibleName(fidelityLabel->text());
    fidelityLabel->setBuddy(spectrumBands);
    spectrumBands->setToolTip("Choose how many frequency bands per channel drive all visuals. "
                              "More bands show finer detail and use more processing power.");
    for (int bands : bandCounts)
        spectrumBands->addItem(QString("%1 bands").arg(bands), bands);
    spectrumBands->setCurrentIndex(spectrumBands->findData(state.spectrumBands));
    fidelity->addWidget(spectrumBands, 1);
    layout->addLayout(fidelity);
    connect(spectrumBands, &QComboBox::activated, body, [this](int index) {
        const int bands = spectrumBands->itemData(index).toInt();
        if (!validBandCount(bands) || state.spectrumBands == bands)
            return;
        state.spectrumBands = bands;
        auto other = floating ? page->tab : page->detached;
        if (other && other->spectrumBands)
            other->spectrumBands->setCurrentIndex(index);
        if (state.visual().name != "Timeline")
            page->history.clear();
        page->adjustCapture();
        page->persist.start();
    });
    auto info = new QHBoxLayout;
    info->addWidget(label("Now playing", body));
    trackStyle = new QComboBox(body);
    trackStyle->setObjectName("visualNowPlaying");
    trackStyle->setAccessibleName("Now playing");
    trackStyle->setToolTip("Show tracks from players in this mix. Covers can load artwork from the player's HTTPS URL.");
    trackStyle->addItems({"Off", "Static + cover", "Flying text", "Flying + cover"});
    trackStyle->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    syncTrackStyle();
    info->addWidget(trackStyle, 1);
    layout->addLayout(info);
    connect(trackStyle, &QComboBox::activated, body, [this](int index) {
        state.setTrackStyle(TrackStyle(index));
        page->trackStyleChanged();
    });

    shuffle = new QCheckBox("Shuffle favorites", body);
    shuffle->setObjectName("visualShuffle");
    layout->addWidget(shuffle);
    shuffleHint = label({}, body);
    shuffleHint->setWordWrap(true);
    layout->addWidget(shuffleHint);
    auto times = new QFormLayout;
    times->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    times->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    interval = new QSpinBox(body);
    interval->setObjectName("visualShuffleInterval");
    interval->setRange(Settings::minShuffleInterval, Settings::maxShuffleInterval);
    interval->setSuffix(" s");
    interval->setKeyboardTracking(false);
    interval->setToolTip("Time to show each favorite after its fade finishes.");
    times->addRow("Interval", interval);
    fadeTime = new QDoubleSpinBox(body);
    fadeTime->setObjectName("visualShuffleFade");
    fadeTime->setDecimals(1);
    fadeTime->setRange(Settings::minShuffleTransitionMs / 1000., Settings::maxShuffleTransitionMs / 1000.);
    fadeTime->setSingleStep(.5);
    fadeTime->setSuffix(" s");
    fadeTime->setKeyboardTracking(false);
    fadeTime->setToolTip("How long the two visuals blend during the next change.");
    times->addRow("Fade time", fadeTime);
    layout->addLayout(times);
    syncShuffle();
    connect(shuffle, &QCheckBox::clicked, body, [this](bool on) { page->setShuffle(on); });
    connect(interval, &QSpinBox::valueChanged, body, [this](int seconds) {
        state.shuffleInterval = seconds;
        page->syncShuffle();
        page->scheduleShuffle();
    });
    connect(fadeTime, &QDoubleSpinBox::valueChanged, body, [this](double seconds) {
        state.shuffleTransitionMs = qRound(seconds * 1000);
        page->syncShuffle();
    });

    auto edit = [this, presets, remove] {
        presets->setCurrentIndex(-1);
        remove->setEnabled(false);
        auto other = floating ? page->tab : page->detached;
        if (other && other->isVisible())
            other->fillSettings();
        page->changed();
    };
    if (v.name != "Gold Rivers") {
        auto color = button("Color", "Choose a color", body, [this] {
            const auto picked = QColorDialog::getColor(state.look.color, this, "Visual color");
            if (picked.isValid()) {
                state.look.color = picked;
                page->changed(true);
            }
        });
        QPixmap swatch(34, 16);
        swatch.fill(state.look.color);
        color->setIcon(swatch);
        color->setIconSize(swatch.size());
        layout->addWidget(color);
    }
    if (!v.presets.first().text.isNull()) {
        auto text = new QLineEdit(state.look.text, body);
        text->setAccessibleName("Display text");
        text->setPlaceholderText("Display text");
        text->setMaxLength(120);
        layout->addWidget(text);
        connect(text, &QLineEdit::textEdited, body, [this, edit](QString value) {
            state.look.text = value;
            edit();
        });
    }
    if (v.group == "time") {
        auto zones = new QComboBox(body);
        zones->setAccessibleName("Time zone");
        zones->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        zones->addItem("Local time", "");
        for (auto id : QTimeZone::availableTimeZoneIds())
            zones->addItem(QString::fromUtf8(id), QString::fromUtf8(id));
        zones->setCurrentIndex(qMax(0, zones->findData(state.look.zone)));
        layout->addWidget(zones);
        connect(zones, &QComboBox::activated, body, [this, zones, edit] {
            state.look.zone = zones->currentData().toString();
            edit();
        });
    }
    const QStringList driverNames = {"Off", "Level", "Bass", "Mid", "Treble", "Beat", "Left", "Right"};
    auto slider = [&](QString name, float *storage, float low, float high, int control = -1) {
        auto row = new QHBoxLayout;
        auto title = label(name, body);
        title->setWordWrap(true);
        row->addWidget(title, 1);
        auto value = label(QString::number(*storage, 'g', 4), body);
        row->addWidget(value);
        if (control >= 0) {
            auto driver =
                button("∿", "Modulate " + name + " with audio", body, [this, edit, control, driverNames, name] {
                    auto dialog = new QDialog(this);
                    dialog->setAttribute(Qt::WA_DeleteOnClose);
                    dialog->setWindowTitle(name + " · Audio modulation");
                    auto form = new QFormLayout(dialog);
                    auto choice = new QComboBox(dialog);
                    choice->addItems(driverNames);
                    choice->setCurrentIndex(int(state.look.drivers[control]));
                    form->addRow("Drive with", choice);
                    auto depth = new QSpinBox(dialog);
                    depth->setRange(-100, 100);
                    depth->setSuffix("%");
                    depth->setValue(choice->currentIndex() ? qRound(state.look.amounts[control] * 100) : 30);
                    form->addRow("Depth", depth);
                    auto apply = new QPushButton("Apply", dialog);
                    form->addRow(apply);
                    connect(apply, &QPushButton::clicked, dialog, [this, dialog, control, choice, depth] {
                        state.look.drivers[control] = Driver(choice->currentIndex());
                        state.look.amounts[control] = depth->value() * .01f;
                        dialog->accept();
                        page->changed(true);
                    });
                    dialog->setWindowModality(Qt::ApplicationModal);
                    dialog->show();
                });
            if (state.look.drivers[control] != Driver::None)
                driver->setText(driverNames[int(state.look.drivers[control])]);
            row->addWidget(driver);
        }
        auto rail = new QSlider(Qt::Horizontal, body);
        rail->setAccessibleName(name);
        rail->setRange(0, 1000);
        rail->setValue(qRound(1000 * (*storage - low) / (high - low)));
        connect(rail, &QSlider::valueChanged, body, [=](int n) {
            *storage = low + (high - low) * n * .001f;
            value->setText(QString::number(*storage, 'g', 4));
            edit();
        });
        layout->addLayout(row);
        layout->addWidget(rail);
        return rail;
    };
    if (v.name == "Gold Rivers") {
        liquidPaint(layout, state.look, v.presets.first(), edit);
        slider("Marbling", &state.look.marbling, 0, 1)->setObjectName("goldMarbling");
        layout->addSpacing(4);
        auto lens = label("Macro lens", body);
        lens->setObjectName("visualTitle");
        layout->addWidget(lens);
        auto focus = slider("Focus distance", &state.look.focusDistance, 0, 1);
        focus->setObjectName("goldFocusDistance");
        focus->setToolTip("Move the focus from the glass at 0 to the deepest part of the riverbed at 1.");
        auto aperture = slider("Aperture", &state.look.aperture, 0, 1);
        aperture->setObjectName("goldAperture");
        aperture->setToolTip("Set to 0 to keep every depth sharp. Increase toward 1 to blur areas away from the focus.");
        auto travel = slider("Camera travel", &state.look.cameraTravel, 0, 1);
        travel->setObjectName("goldCameraTravel");
        travel->setToolTip("Set to 0 for a stationary view. Increase to move farther across the landscape.");
        layout->addSpacing(4);
    }
    slider("Speed", &state.look.speed, 0, 3);
    slider("Zoom", &state.look.zoom, .3, 3);
    slider("Brightness", &state.look.brightness, 0, 2);
    slider("Sensitivity", &state.look.sensitivity, 0, 4);
    if (v.name == "Gold Rivers") {
        auto reactions = new QCheckBox("Default music reactions", body);
        reactions->setObjectName("goldMusicReactions");
        reactions->setChecked(state.look.musicReactions);
        reactions->setToolTip("Let music boost the flow and stir the paint. Your ∿ controls and drop trigger "
                              "work independently.");
        layout->addWidget(reactions);
        connect(reactions, &QCheckBox::toggled, body, [this, edit](bool on) {
            state.look.musicReactions = on;
            edit();
        });
        auto trigger = new QComboBox(body);
        trigger->setObjectName("goldDropTrigger");
        trigger->setAccessibleName("Drop trigger");
        trigger->addItems(driverNames);
        trigger->setCurrentIndex(int(state.look.dropTrigger));
        trigger->setToolTip("A sudden rise in this signal releases a burst of paint. Off leaves rain running.");
        auto drops = new QFormLayout;
        drops->addRow("Drop trigger", trigger);
        layout->addLayout(drops);
        connect(trigger, &QComboBox::activated, body, [this, edit](int index) {
            state.look.dropTrigger = Driver(index);
            edit();
        });
        vortexPlacement(layout, state.look, edit);
    }
    for (int i = 0; i < v.controls.size(); ++i) {
        const auto &c = v.controls[i];
        if (v.name == "Gold Rivers" && c.name == "Terrain seed") {
            auto landscape = new QComboBox(body);
            landscape->setObjectName("goldLandscape");
            landscape->setAccessibleName("Landscape");
            landscape->setToolTip("Let each terrain seed choose the scene, or keep one scene across different seeds.");
            landscape->addItems({"Auto by terrain seed", "Winding channel", "Flat oil sheet",
                                 "Branching delta", "Suspended gold"});
            landscape->setCurrentIndex(state.look.landscape);
            auto heading = new QHBoxLayout;
            auto title = label("Landscape", body);
            title->setBuddy(landscape);
            auto active = label({}, body);
            active->setWordWrap(true);
            heading->addWidget(title, 1);
            heading->addWidget(active);
            layout->addLayout(heading);
            layout->addWidget(landscape);
            auto relief = slider("Relief", &state.look.relief, 0, 1.5f);
            relief->setObjectName("goldRelief");
            relief->setToolTip("Set to 0 for a perfectly flat bed, 1 for natural relief or 1.5 for taller ridges.");
            auto automatic = new QCheckBox("New terrain on open", body);
            automatic->setObjectName("goldAutoTerrain");
            automatic->setToolTip("Generate a different landscape each time you open Gold Rivers. "
                                  "Entering a seed or choosing a preset keeps that landscape.");
            automatic->setChecked(state.newTerrainOnOpen);
            connect(automatic, &QCheckBox::clicked, body, [this, edit](bool checked) {
                state.newTerrainOnOpen = checked;
                edit();
            });
            // Each integer generates a new landscape and starts a fresh river.
            // Do not continuously regenerate the terrain while typing a number.
            auto seed = new QSpinBox(body);
            seed->setObjectName("goldTerrainSeed");
            seed->setRange(int(c.min), int(c.max));
            seed->setAccessibleName(c.name);
            seed->setKeyboardTracking(false);
            seed->setValue(qRound(state.look.values[i]));
            auto bookmarks = new QComboBox(body);
            bookmarks->setObjectName("goldTerrainBookmarks");
            bookmarks->setAccessibleName("Terrain bookmarks");
            bookmarks->setPlaceholderText("Terrain bookmarks");
            bookmarks->setToolTip("Recall a landscape without changing the paint, lens or forces.");
            bookmarks->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            bookmarks->addItems(state.terrainBookmarks().keys());
            const auto syncTerrain = [this, bookmarks, landscape, active] {
                active->setText(state.look.landscape ? QString() : landscape->itemText(state.look.landscapeId()));
                const auto &terrains = state.terrainBookmarks();
                for (auto it = terrains.cbegin(); it != terrains.cend(); ++it) {
                    if (it.value().matches(state.look)) {
                        bookmarks->setCurrentText(it.key());
                        return;
                    }
                }
                bookmarks->setCurrentIndex(-1);
            };
            syncTerrain();
            connect(landscape, &QComboBox::activated, body, [this, edit, syncTerrain](int index) {
                state.look.landscape = index;
                syncTerrain();
                edit();
            });
            connect(relief, &QSlider::valueChanged, body, syncTerrain);
            connect(seed, &QSpinBox::valueChanged, body, [this, edit, i, automatic, syncTerrain](int n) {
                state.look.values[i] = n;
                state.newTerrainOnOpen = false;
                automatic->setChecked(false);
                syncTerrain();
                edit();
            });
            auto row = new QHBoxLayout;
            row->addWidget(seed, 1);
            auto generate = [this, seed, i, edit, syncTerrain] {
                state.generateTerrain();
                const QSignalBlocker hold(seed);
                seed->setValue(qRound(state.look.values[i]));
                syncTerrain();
                edit();
            };
            row->addWidget(button("New terrain", "Generate another landscape", body, generate));
            layout->addWidget(label(c.name, body));
            layout->addLayout(row);
            layout->addWidget(automatic);
            layout->addWidget(bookmarks);
            connect(bookmarks, &QComboBox::activated, body, [this, bookmarks](int n) {
                if (state.recallTerrainBookmark(bookmarks->itemText(n)))
                    page->changed(true);
            });
            auto saveTerrain = button("Bookmark…", "Save the landscape, relief and terrain seed", body, [this] {
                bool ok = false;
                const auto name = QInputDialog::getText(this, "Bookmark terrain", "Bookmark name",
                                                        QLineEdit::Normal, {}, &ok)
                                      .trimmed()
                                      .left(64);
                if (!ok || name.isEmpty())
                    return;
                if (state.terrainBookmarks().contains(name)) {
                    const auto answer = QMessageBox::question(this, "Replace terrain bookmark", "Replace “" + name + "”?");
                    if (answer != QMessageBox::Yes)
                        return;
                }
                if (state.saveTerrainBookmark(name))
                    page->changed(true);
            });
            saveTerrain->setObjectName("goldSaveTerrain");
            auto forget = button("Remove", "Remove the selected terrain bookmark", body, [this, bookmarks] {
                const auto name = bookmarks->currentText();
                const auto answer = QMessageBox::question(this, "Remove terrain bookmark", "Remove “" + name + "”?");
                if (answer == QMessageBox::Yes && state.removeTerrainBookmark(name))
                    page->changed(true);
            });
            forget->setObjectName("goldRemoveTerrain");
            forget->setEnabled(bookmarks->currentIndex() >= 0);
            connect(bookmarks, &QComboBox::currentIndexChanged, forget,
                    [forget](int n) { forget->setEnabled(n >= 0); });
            auto bookmarkActions = new QHBoxLayout;
            bookmarkActions->addWidget(saveTerrain);
            bookmarkActions->addWidget(forget);
            layout->addLayout(bookmarkActions);
        } else if (!c.options.isEmpty()) {
            auto choice = new QComboBox(body);
            choice->setAccessibleName(c.name);
            choice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            choice->addItems(c.options);
            choice->setCurrentIndex(qRound(state.look.values[i]));
            connect(choice, &QComboBox::activated, body, [this, edit, i](int n) {
                state.look.values[i] = n;
                edit();
            });
            layout->addWidget(label(c.name, body));
            layout->addWidget(choice);
        } else if (v.group == "time" && c.name == "Display") {
            auto type = new QComboBox(body);
            type->setAccessibleName("Clock display");
            type->addItems({"24-hour", "12-hour", "Date", "Countdown to midnight"});
            type->setCurrentIndex(qRound(state.look.values[i]));
            connect(type, &QComboBox::activated, body, [this, edit, i](int n) {
                state.look.values[i] = n;
                edit();
            });
            layout->addWidget(type);
        } else if (c.name == "Seconds" && v.group == "time") {
            auto check = new QCheckBox("Show seconds", body);
            check->setChecked(state.look.values[i] > .5f);
            connect(check, &QCheckBox::clicked, body, [this, edit, i](bool on) {
                state.look.values[i] = on;
                edit();
            });
            layout->addWidget(check);
        } else
            slider(c.name, &state.look.values[i], c.min, c.max, i);
    }
    layout->addStretch();
    if (auto old = parameters->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    parameters->setWidget(body);
}

void View::fillMix() {
    overrideMix->setChecked(state.customMix());
    auto &selection = state.mix();
    mode->setCurrentIndex(int(selection.mode));
    auto body = new QWidget;
    auto layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 6, 0);
    const auto add = [&](const Source &source) {
        auto line = new QHBoxLayout;
        auto box = new QCheckBox(body);
        box->setAccessibleName(source.label);
        box->setObjectName("visualInput_" + source.id);
        box->setText(shortLabel(source.label, 22).replace("&", "&&"));
        box->setChecked(selection.ids.contains(source.id));
        line->addWidget(box, 1);
        bool unavailable = !page->audio || !page->audio->visualAvailable(source.index);
        auto gain = new QDoubleSpinBox(body);
        gain->setRange(-60, 36);
        gain->setSingleStep(1);
        gain->setDecimals(1);
        gain->setSuffix(" dB");
        gain->setValue(selection.trim.value(source.id));
        gain->setAccessibleName(source.label + " visual gain");
        gain->setEnabled(box->isChecked());
        gain->setVisible(selection.mode == LevelMode::Independent);
        line->addWidget(gain);
        if (unavailable) {
            auto offline = label("Offline", body);
            offline->setObjectName("visualOffline");
            line->addWidget(offline);
        }
        layout->addLayout(line);
        connect(box, &QCheckBox::clicked, body, [this, id = source.id, gain](bool on) {
            auto &ids = state.mix().ids;
            ids.removeAll(id);
            if (on)
                ids.append(id);
            gain->setEnabled(on);
            page->updateSources(this);
        });
        connect(gain, &QDoubleSpinBox::valueChanged, body, [this, id = source.id](double value) {
            state.mix().trim[id] = float(value);
            page->updateSources(this);
        });
    };
    QStringList missing = selection.ids;
    for (const auto &source : page->sources) {
        missing.removeAll(source.id);
        add(source);
    }
    for (const auto &id : missing)
        add({id, id, -1, {}});
    layout->addStretch();
    if (auto old = inputs->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    inputs->setWidget(body);
    syncSources();
}

void View::syncSources() {
    sourceButton->setToolTip(page->caption);
    const auto &ids = state.mix().ids;
    const bool mic = ids.contains("voice_out");
    const auto compact =
        mic ? (ids.size() == 1 ? QString("Mic") : QString("Mic + %1").arg(ids.size() - 1)) : QString("Mix");
    sourceButton->setText(width() < 670 || (canvas && canvas->width() < 370)
                              ? compact
                              : shortLabel(page->caption, 18).replace("&", "&&"));
    mixHint->setText(!page->warning.isEmpty() ? page->warning
                     : state.customMix()      ? "Only this visual uses these levels."
                                              : "Shared across visuals without an override.");
    const auto note = page->warning;
    notice->setText(shortLabel(note, qMax(20, width() / 10)));
    notice->setVisible(!note.isEmpty() && !expanded && !controller() && mix->isHidden());
    notice->adjustSize();
    notice->move((width() - notice->width()) / 2, 12);
}
void View::sync() {
    fillBrowser();
    fillSettings();
    if (!mix->isHidden())
        fillMix();
    arrange();
}

void View::arrange() {
    const bool dockL = leftPinned(), dockR = rightPinned();
    bool showL = left || dockL, showR = right || dockR;
    const int extent = width(), vert = height();
    int lw = qBound(202, extent / 4, 258), rw = qBound(260, extent / 4, 322);
    if (extent < lw + rw + 145 && showL && showR) {
        if (left || (!right && browser->isAncestorOf(QApplication::focusWidget())))
            showR = false;
        else
            showL = false;
    }
    QRect field = rect().adjusted(showL && dockL ? lw : 0, 0, showR && dockR ? -rw : 0, 0);
    if (canvas) {
        canvas->setGeometry(field);
        canvas->setVisible(!controller() && !failed);
        canvas->lower();
    }
    message->setGeometry(field.adjusted(8, 10, -8, -10));
    if (controller())
        message->setText("Playing in a separate window\n" + state.visual().name);
    message->setVisible(controller() || failed);
    browser->setVisible(showL);
    editor->setVisible(showR);
    browser->setGeometry(dockL ? 0 : 10, dockL ? 0 : 10, lw, vert - (dockL ? 0 : 82));
    editor->setGeometry(extent - rw - (dockR ? 0 : 10), dockR ? 0 : 10, rw, vert - (dockR ? 0 : 82));
    browser->raise();
    editor->raise();
    pinLeft->setChecked(dockL);
    pinRight->setChecked(dockR);
    pinLeft->setText(dockL ? "Unpin" : "Pin");
    pinRight->setText(dockR ? "Unpin" : "Pin");
    syncSources();
    openLibrary->setText(field.width() < 420 ? "Visuals" : shortLabel(state.visual().name, 21).replace("&", "&&"));
    openLibrary->setChecked(showL);
    openSettings->setChecked(showR);
    sourceButton->setChecked(!mix->isHidden());
    trackButton->setText(field.width() < 700 ? "♫" : "Now playing");
    openSettings->setText(extent < 530 ? "⚙" : "Settings");
    detach->setText(floating || controller() ? "↙" : "↗");
    if (field.width() < 320)
        openSettings->setText("⚙");
    tools->layout()->activate();
    tools->adjustSize();
    tools->setFixedWidth(qMin(extent - 8, tools->sizeHint().width()));
    tools->move(qBound(4, field.center().x() - tools->width() / 2, extent - tools->width() - 4),
                vert - tools->height() - 12);
    tools->raise();
    arrangeTracks();
    if (!mix->isHidden()) {
        mix->resize(qMin(368, extent - 12), qMin(vert - 12, 202 + int(page->sources.size()) * 35));
        mix->move(qBound(6, mix->x(), extent - mix->width() - 6), qBound(6, mix->y(), vert - mix->height() - 6));
        mix->raise();
    }
}
void View::arrangeTracks() {
    if (!canvas)
        return;
    auto picture = canvas->geometry();
    if (!browser->isHidden() && !leftPinned())
        picture.setLeft(browser->geometry().right() + 1);
    if (!editor->isHidden() && !rightPinned())
        picture.setRight(editor->geometry().left() - 1);
    TrackOverlay::arrange(leftTrack, rightTrack, picture, tools->isHidden() ? QRect{} : tools->geometry());
    // Pinned panels move the canvas origin relative to the overlay widgets.
    canvas->setFlyingTitle(0, leftTrack->flyingTitle(), leftTrack->titleArea().translated(-canvas->pos()));
    canvas->setFlyingTitle(1, rightTrack->flyingTitle(), rightTrack->titleArea().translated(-canvas->pos()));
}
void View::reveal() {
    unsetCursor();
    if (tools->isHidden()) {
        tools->show();
        arrangeTracks();
    }
    idle.start();
}
void View::closeOverlays() {
    left = right = false;
    mix->hide();
    arrange();
}
void View::showMix(QPoint at) {
    const bool wasVisible = mix->isVisible();
    closeOverlays();
    reveal();
    if (!wasVisible) {
        fillMix();
        mix->move(at.x(), at.y() - qMin(height() - 12, 202 + int(page->sources.size()) * 35));
        mix->show();
        mix->raise();
        mode->setFocus();
    }
    arrange();
}
void View::showBrowser() {
    reveal();
    const bool visible = browser->isVisible();
    closeOverlays();
    if (visible && leftPinned())
        state.libraryPinned = false;
    else
        left = !visible;
    page->changed();
    arrange();
    if (left)
        search->setFocus();
}
void View::showEditor() {
    reveal();
    const bool visible = editor->isVisible();
    closeOverlays();
    if (visible && rightPinned())
        state.settingsPinned = false;
    else
        right = !visible;
    page->changed();
    arrange();
    if (right)
        parameters->setFocus();
}
void View::monitorMenu() {
    auto menu = fullscreenMenu(this, [this](QScreen *screen) { page->showView(true, screen); });
    menu->popup(full->mapToGlobal(QPoint()));
}
void View::toggleFullscreen(QScreen *target) {
    if (floating && expanded)
        page->returnToTab();
    else
        page->showView(true, target ? target : screen());
}
void View::mouseMoveEvent(QMouseEvent *e) {
    if (e->buttons() == Qt::NoButton)
        reveal();
}
void View::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) {
        closeOverlays();
        reveal();
        setFocus();
    }
}
void View::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton)
        toggleFullscreen();
}
void View::contextMenuEvent(QContextMenuEvent *e) {
    showMix(e->reason() == QContextMenuEvent::Keyboard ? rect().center() : e->pos());
    e->accept();
}
void View::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape) {
        if (left || right || mix->isVisible()) {
            closeOverlays();
            setFocus();
        } else if (floating || controller())
            page->returnToTab();
        else {
            tools->hide();
            arrangeTracks();
        }
    } else if (e->key() == Qt::Key_F11)
        toggleFullscreen();
    else if (e->key() == Qt::Key_F && e->modifiers().testFlag(Qt::ControlModifier)) {
        left = true;
        right = false;
        arrange();
        search->setFocus();
        search->selectAll();
    } else
        QWidget::keyPressEvent(e);
}
void View::showEvent(QShowEvent *e) {
    QWidget::showEvent(e);
    if (!floating)
        window()->installEventFilter(this);
    // The floating view and its controller share one running landscape.
    if (!floating && !page->detached && !e->spontaneous() && state.newTerrainOnOpen) {
        state.generateTerrain();
        page->persist.start();
    }
    sync();
    reveal();
    page->adjustCapture();
}
void View::hideEvent(QHideEvent *e) {
    QWidget::hideEvent(e);
    idle.stop();
    page->adjustCapture();
}
bool View::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::WindowStateChange && watched == window())
        page->adjustCapture();
    return QWidget::eventFilter(watched, event);
}
void View::changeEvent(QEvent *e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange)
        page->adjustCapture();
}
void View::closeEvent(QCloseEvent *e) {
    if (floating && page->detached == this) {
        e->ignore();
        page->returnToTab();
    } else
        QWidget::closeEvent(e);
}

Page::Page(AudioSession *session) : audio(session), players(new Mpris(this)) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    tab = new View(this, false);
    layout->addWidget(tab);
    setFocusProxy(tab);
    qApp->installEventFilter(this);
    new VisualDpad(this, [this](int direction) { stepVisual(direction); });
    refreshTheme();
    connect(players, &Mpris::changed, this, &Page::updateTracks);
    connect(session, &AudioSession::applicationsChanged, this, [this] {
        if (settings.trackStyle != TrackStyle::Off && !history.sources.isEmpty())
            updateTracks();
    });
    // The session also reports normal fader changes on this signal. Only
    // rebuild the open source controls if availability actually changed.
    connect(session, &AudioSession::endpointChanged, this, [this](int index) {
        if (!audio)
            return;
        const bool missing = !audio->visualAvailable(index);
        if (offline.contains(index) == missing)
            return;
        if (std::any_of(sources.cbegin(), sources.cend(), [index](const Source &s) { return s.index == index; }))
            setSources(sources);
    });
    connect(session, &AudioSession::meterReset, this, [this](int index) { history.resetMeter(index); });
    refresh.setTimerType(Qt::PreciseTimer);
    shuffleTimer.setSingleShot(true);
    shuffleTimer.setTimerType(Qt::PreciseTimer);
    connect(&shuffleTimer, &QTimer::timeout, this, &Page::advanceShuffle);
    persist.setSingleShot(true);
    persist.setInterval(350);
    connect(&persist, &QTimer::timeout, this, [this] { settings.save(); });
    connect(&refresh, &decltype(refresh)::timeout, this, [this] { present(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        refresh.stop();
        shuffleTimer.stop();
        if (audio)
            audio->setVisualInputs({}, LevelMode::Follow);
        if (persist.isActive())
            settings.save();
    });
    connect(qApp, &QGuiApplication::screenRemoved, this, [this](QScreen *removed) {
        if (detached && detached->expanded && detached->fullscreenTarget == removed)
            returnToTab();
    });
}
Page::~Page() {
    qApp->removeEventFilter(this);
    if (persist.isActive())
        settings.save();
    if (audio)
        audio->setVisualInputs({}, LevelMode::Follow);
    delete detached;
}
void Page::refreshTheme() {
    setStyleSheet(Viz::style());
    if (detached)
        detached->setStyleSheet(styleSheet());
    for (auto view : {tab, detached})
        if (view && view->isVisible()) {
            view->syncShuffle();
            view->arrange();
        }
}
void Page::setSources(QList<Source> available) {
    sources = std::move(available);
    offline.clear();
    for (const auto &s : sources)
        if (!audio || !audio->visualAvailable(s.index))
            offline.insert(s.index);
    adjustCapture();
    if (tab->mix->isVisible())
        tab->fillMix();
    if (detached && detached->mix->isVisible())
        detached->fillMix();
}
void Page::updateSources(View *origin) {
    auto other = origin == tab ? detached : tab;
    if (other && other->mix->isVisible())
        other->fillMix();
    adjustCapture();
    changed();
}
void Page::trackStyleChanged() {
    tab->syncTrackStyle();
    if (detached)
        detached->syncTrackStyle();
    updateTracks();
    persist.start();
}
void Page::updateTracks() {
    const auto &live = history.sources;
    const auto style = settings.trackStyle;
    const bool enabled = audio && style != TrackStyle::Off && !live.isEmpty() &&
                         (live.size() > 1 || !live.contains(AudioSession::microphone));
    players->setActive(enabled);
    const auto tracks = enabled ? playersForMix(players->players(), *audio, sources, live) : QList<Player>{};
    for (auto view : {tab, detached}) {
        if (!view)
            continue;
        const bool showing = view == (detached ? detached : tab);
        const bool first = view->leftTrack->setTrack(showing ? tracks.value(0) : Player{}, style);
        const bool second = view->rightTrack->setTrack(showing ? tracks.value(1) : Player{}, style);
        if (first || second)
            view->arrangeTracks();
    }
}
void Page::adjustCapture() {
    if (!audio)
        return;
    auto view = detached ? detached : tab;
    bool visible = view->visibleVisual() && view->canvas;
    const auto &selection = settings.mix();
    QList<Input> taps;
    QMap<int, QString> live;
    QStringList labels, missing;
    bool overlap = false;
    for (const auto &id : selection.ids) {
        auto it = std::find_if(sources.cbegin(), sources.cend(), [&](auto &s) { return s.id == id; });
        if (it == sources.cend()) {
            missing << id;
            continue;
        }
        if (id == "voice_out")
            labels.prepend(it->label);
        else
            labels << it->label.section("  ", 0, 0);
        if (!audio->visualAvailable(it->index))
            missing << it->label;
        else if (visible)
            live.insert(it->index, id);
        if (visible)
            taps.append({it->index, selection.trim.value(id)});
        for (const auto &output : it->sends)
            if (selection.ids.contains(output))
                overlap = true;
    }
    caption = labels.isEmpty() ? "Select audio" : labels.join(" + ");
    warning.clear();
    if (!missing.isEmpty())
        warning = "Unavailable · " + missing.join(", ");
    else if (overlap)
        warning = "This mix includes a channel and an output carrying it. Audio may count twice.";
    else if (selection.ids.isEmpty())
        warning = "Right-click to select audio";
    history.track(live);
    updateTracks();
    audio->setVisualInputs(taps, selection.mode, settings.spectrumBands);
    for (auto v : {tab, detached})
        if (v && v->isVisible())
            v->syncSources();
    if (active != visible) {
        active = visible;
        if (visible) {
            clock.start();
            updateRate();
            refresh.start();
            present();
        } else {
            refresh.stop();
            if (view->canvas)
                view->canvas->finishTransition();
        }
        scheduleShuffle();
    }
}
void Page::setShuffle(bool enabled) {
    settings.shuffle = enabled;
    shuffleBag.reset();
    syncShuffle();
    // Start on a star when enabling from outside the collection.
    scheduleShuffle(enabled && !settings.favorites.contains(settings.visual().name));
}
void Page::syncShuffle() {
    tab->syncShuffle();
    if (detached)
        detached->syncShuffle();
    if (!settings.shuffle || settings.favorites.size() < 2) {
        shuffleBag.reset();
        shuffleTimer.stop();
    } else if (!shuffleTimer.isActive())
        scheduleShuffle();
    persist.start();
}
void Page::scheduleShuffle(bool immediate) {
    shuffleTimer.stop();
    auto view = detached ? detached : tab;
    if (active && settings.shuffle && settings.favorites.size() >= 2 && view->canvas &&
        !view->canvas->transitioning())
        shuffleTimer.start(immediate ? 0 : settings.shuffleInterval * 1000);
}
void Page::advanceShuffle() {
    auto view = detached ? detached : tab;
    if (!active || !settings.shuffle || !view->visibleVisual() || !view->canvas ||
        view->canvas->transitioning())
        return;
    // Changing visuals rebuilds the editor. Keep an open preset dialog,
    // unfinished text, or slider drag attached to its original visual.
    auto focus = QApplication::focusWidget();
    auto field = qobject_cast<QAbstractSpinBox *>(focus) ? focus->findChild<QLineEdit *>()
                                                        : qobject_cast<QLineEdit *>(focus);
    const bool editing = field && field->isModified() &&
                         (tab->isAncestorOf(field) || (detached && detached->isAncestorOf(field))) &&
                         field != tab->search && (!detached || field != detached->search);
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
        QApplication::mouseButtons() != Qt::NoButton || editing) {
        shuffleTimer.start(500);
        return;
    }
    choose(shuffleBag.next(settings.favorites, settings.index()), true);
}
void Page::setRate(int fps) {
    settings.frameRate = fps;
    updateRate();
    tab->syncRate();
    if (detached)
        detached->syncRate();
    persist.start();
}
void Page::updateRate() {
    const auto screen = (detached ? detached : tab)->screen();
    const auto hz = screen ? screen->refreshRate() : 0.;
    const auto current = audio ? audio->meterPerformance() : MeterPerformance{};
    if (displayRate != hz || performance.level != current.level || performance.fixedHz != current.fixedHz ||
        performance.displayOverrideHz != current.displayOverrideHz) {
        performance = current;
        displayRate = hz;
        tab->syncRate();
        if (detached)
            detached->syncRate();
    }
    const double fps = settings.targetFps(hz, performance);
    if (scheduledRate == fps)
        return;
    scheduledRate = fps;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    refresh.setInterval(std::chrono::nanoseconds(qRound64(1.e9 / fps)));
#else
    refresh.setInterval(qMax(1, qRound(1000. / fps)));
#endif
}
void Page::present() {
    auto view = detached ? detached : tab;
    if (!audio || !view->canvas || !view->visibleVisual()) {
        adjustCapture();
        return;
    }
    updateRate();
    animation += std::clamp(clock.nsecsElapsed() * 1.e-9, 0., .25) * settings.look.speed;
    clock.restart();
    const auto frame = audio->visualFrame();
    const float time = float(animation);
    const bool fading = view->canvas->transitioning();
    view->canvas->present(settings.visual(), settings.look, frame, time);
    if (!view->failed && !view->controller()) {
        const bool unavailable = settings.visual().name == "Gold Rivers" && !view->canvas->goldSupported();
        if (unavailable)
            view->message->setText("Gold Rivers needs a graphics driver with compute shader support.");
        view->message->setVisible(unavailable);
    }
    if (fading && !view->canvas->transitioning())
        scheduleShuffle();
    if (settings.trackStyle == TrackStyle::FlyingCover) {
        const float level = qMin(1.f, frame.level * settings.look.sensitivity);
        const float beat = qMin(1.f, frame.beat * settings.look.sensitivity);
        for (auto track : {view->leftTrack, view->rightTrack})
            track->setMotion(time, level, beat);
    }
}
bool Page::canStepVisual() const {
    // The detached canvas may still be playing after switching to Mixer.
    // Both inputs stay local to the selected Visualizer tab.
    auto output = detached ? detached : tab;
    auto foreground = QApplication::activeWindow();
    if (!active || !isVisible() || !output->visibleVisual() || !foreground ||
        (foreground != window() && foreground != detached) ||
        QApplication::applicationState() != Qt::ApplicationActive ||
        QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
        QApplication::mouseButtons() != Qt::NoButton || QApplication::keyboardModifiers() != Qt::NoModifier)
        return false;

    // A tab click can leave focus on the navigation bar. Preserve arrow
    // handling in editors, lists, faders and other interactive controls.
    auto focus = QApplication::focusWidget();
    auto view = foreground == detached ? detached : tab;
    if (!focus || focus == foreground || focus == view || focus == view->canvas || view->tools->isAncestorOf(focus))
        return true;
    auto tabs = qobject_cast<QTabWidget *>(focus->parentWidget());
    return tabs && tabs->currentWidget() == this && tabs->tabBar() == focus;
}

bool Page::stepVisual(int direction) {
    if ((direction != -1 && direction != 1) || !canStepVisual())
        return false;
    // A search left in a hidden browser must not trap navigation on one row.
    const auto &order = tab->list->fullOrder();
    const auto row = order.indexOf(settings.index());
    if (row < 0 || order.size() < 2)
        return false;
    choose(order.at((row + direction + order.size()) % order.size()));
    return true;
}

bool Page::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::KeyPress) {
        auto key = static_cast<QKeyEvent *>(event);
        auto focus = QApplication::focusWidget();
        if (watched == (focus ? focus : QApplication::activeWindow()) && key->modifiers() == Qt::NoModifier &&
            (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down))
            return key->isAutoRepeat() ? canStepVisual() : stepVisual(key->key() == Qt::Key_Up ? -1 : 1);
    }
    return QWidget::eventFilter(watched, event);
}

void Page::choose(int index, bool automatic) {
    if (index < 0 || index >= catalog().size() || index == settings.index())
        return;
    auto view = detached ? detached : tab;
    if (automatic) {
        view->canvas->beginTransition(settings.shuffleTransitionMs, settings.visual(), settings.look);
        history.discard();
    } else {
        if (view->canvas)
            view->canvas->finishTransition();
        shuffleBag.reset();
        animation = 0;
    }
    settings.select(index);
    if (settings.newTerrainOnOpen)
        settings.generateTerrain();
    adjustCapture();
    if (automatic)
        present();
    changed(true);
    scheduleShuffle();
}
void Page::changed(bool rebuild) {
    persist.start();
    for (auto v : {tab, detached})
        if (v && v->isVisible()) {
            if (rebuild) {
                v->fillSettings();
                if (v->mix->isVisible())
                    v->fillMix();
                QSignalBlocker blocker(v->list);
                int row = -1;
                for (int i = 0; i < v->list->count(); ++i)
                    if (v->list->item(i)->data(Qt::UserRole).toInt() == settings.index()) {
                        row = i;
                        break;
                    }
                v->list->setCurrentRow(row);
            }
            v->arrange();
        }
}
void Page::showView(bool full, QScreen *target) {
    if (!detached) {
        detached = new View(this, true);
        detached->setStyleSheet(styleSheet());
        detached->resize(size().expandedTo(QSize(640, 400)));
        if (tab->canvas && detached->canvas)
            detached->canvas->takeTransitionFrom(tab->canvas);
    }
    auto view = detached;
    view->expanded = full;
    view->fullscreenTarget = full ? target : nullptr;
    const bool wayland = QGuiApplication::platformName().startsWith("wayland");
    const bool mapFirst = full && target && wayland && QGuiApplication::screens().size() > 1 &&
                          (!view->isVisible() || view->screen() != target);
    if (target && !mapFirst) {
        view->setScreen(target);
        if (!wayland)
            view->move(target->availableGeometry().center() - QPoint(view->width() / 2, view->height() / 2));
    }
    if (mapFirst) {
        // KWin may move a newly mapped fullscreen surface to the active
        // output. Let placement settle, then target the requested output.
        view->showNormal();
        QTimer::singleShot(100, view, [view] {
            if (!view->expanded || !view->fullscreenTarget || !view->isVisible())
                return;
            view->setScreen(view->fullscreenTarget);
            view->showFullScreen();
        });
    } else if (full)
        view->showFullScreen();
    else
        view->showNormal();
    view->raise();
    view->activateWindow();
    view->setFocus();
    view->closeOverlays();
    if (full) {
        view->tools->hide();
        view->arrangeTracks();
    }
    tab->closeOverlays();
    tab->reveal();
    adjustCapture();
}
void Page::returnToTab() {
    if (!detached)
        return;
    auto old = detached;
    for (auto parent = parentWidget(); parent; parent = parent->parentWidget())
        if (auto tabs = qobject_cast<QTabWidget *>(parent)) {
            tabs->setCurrentWidget(this);
            break;
        }
    if (!window()->isVisible() || window()->isMinimized())
        window()->showNormal();
    // Install the destination before the floating window hides, so the
    // source session never sees an empty interval during the handoff.
    if (old->canvas && tab->canvas)
        tab->canvas->takeTransitionFrom(old->canvas);
    detached = nullptr;
    old->hide();
    old->deleteLater();
    window()->raise();
    window()->activateWindow();
    tab->sync();
    tab->reveal();
    tab->setFocus();
    adjustCapture();
}
} // namespace Viz
