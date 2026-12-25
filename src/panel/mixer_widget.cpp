#include "mixer_widget.h"
#include "filter_settings.h"

#include <QtWidgets>
#include <algorithm>
#include <utility>

namespace {
void drawOutput(QPainter &pen, bool speaker, bool muted = false) {
    if (speaker) {
        QPolygonF cone;
        cone << QPointF(2, 9) << QPointF(6, 9) << QPointF(12, 4) << QPointF(12, 20) << QPointF(6, 15)
             << QPointF(2, 15);
        pen.drawPolygon(cone);
        if (!muted) {
            pen.drawArc(9, 6, 9, 12, -52 * 16, 104 * 16);
            pen.drawArc(4, 2, 18, 20, -46 * 16, 92 * 16);
        }
    } else {
        pen.drawArc(3, 3, 18, 18, 0, 180 * 16);
        pen.drawRoundedRect(3, 12, 5, 8, 2, 2);
        pen.drawRoundedRect(16, 12, 5, 8, 2, 2);
    }
    if (muted)
        pen.drawLine(3, 2, 22, 21);
}
void drawStream(QPainter &pen, bool muted = false) {
    pen.drawRoundedRect(2, 3, 20, 15, 2, 2);
    pen.drawLine(8, 21, 16, 21);
    pen.drawLine(12, 18, 12, 21);
    if (muted)
        pen.drawLine(3, 2, 22, 21);
}

QIcon routeIcon(bool speaker, bool muted, bool stream = false) {
    QPixmap pix(48, 48);
    pix.fill(Qt::transparent);
    pix.setDevicePixelRatio(2);
    QPainter pen(&pix);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.setPen(QPen(QColor(muted ? "#ffffff" : "#dbd9ff"), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (stream)
        drawStream(pen, muted);
    else
        drawOutput(pen, speaker, muted);
    pen.end();
    return QIcon(pix);
}

QPixmap stripIcon(int index, int group) {
    QPixmap pic(48, 48);
    pic.fill(Qt::transparent);
    pic.setDevicePixelRatio(2);
    QPainter pen(&pic);
    pen.setRenderHint(QPainter::Antialiasing);
    QColor ink(group == 2 ? "#ffb342" : group ? "#dfdfe8" : "#aaa6ff");
    pen.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int x, int y, int a, int b) { pen.drawLine(x, y, a, b); };
    auto dot = [&](int x, int y, int r) {
        pen.setBrush(ink);
        pen.drawEllipse(QPoint(x, y), r, r);
        pen.setBrush(Qt::NoBrush);
    };
    switch (index) {
    case 0:
        pen.drawRoundedRect(9, 2, 6, 12, 3, 3);
        pen.drawArc(5, 4, 14, 14, 180 * 16, 180 * 16);
        line(12, 18, 12, 22);
        break;
    case 1: {
        QPainterPath pad;
        pad.moveTo(5, 6);
        pad.cubicTo(3, 6, 0, 19, 3, 19);
        pad.lineTo(8, 15);
        pad.lineTo(16, 15);
        pad.lineTo(21, 19);
        pad.cubicTo(24, 19, 21, 6, 19, 6);
        pad.closeSubpath();
        pen.drawPath(pad);
        line(5, 11, 9, 11);
        line(7, 9, 7, 13);
        dot(16, 12, 1);
        dot(19, 9, 1);
        break;
    }
    case 2:
        pen.drawRoundedRect(3, 4, 18, 13, 3, 3);
        line(7, 17, 7, 21);
        line(7, 21, 12, 17);
        line(7, 9, 17, 9);
        line(7, 12, 14, 12);
        break;
    case 3:
        line(9, 17, 9, 5);
        line(9, 5, 19, 3);
        line(19, 3, 19, 15);
        dot(6, 17, 3);
        dot(16, 15, 3);
        break;
    case 4:
        for (int k = 0; k < 5; k++) {
            int h = std::array{3, 7, 10, 5, 2}[k];
            line(4 + k * 4, 12 - h, 4 + k * 4, 12 + h);
        }
        break;
    case 7:
        drawStream(pen);
        break;
    case 5:
    case 6:
        drawOutput(pen, index == 6);
        break;
    }
    pen.end();
    return pic;
}
} // namespace

class VolumeSlider : public QSlider {
  public:
    explicit VolumeSlider(QWidget *parent = nullptr) : QSlider(Qt::Vertical, parent) {}

  protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            setValue(100);
            event->accept();
            return;
        }
        QSlider::mouseDoubleClickEvent(event);
    }
};

class PeakMeter : public QWidget {
  public:
    void showLevel(const Peaks &peaks) {
        if (db == peaks.level && hold == peaks.hold)
            return;
        db = peaks.level;
        hold = peaks.hold;
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const int h = height() - 20;
        auto y = [h](float v) { return 10 + qRound(h * std::clamp(-v / 60.f, 0.f, 1.f)); };
        p.setFont(QFont("Noto Sans", 9));
        p.setPen(QColor("#cbccd5"));
        for (int i = 0; i <= 60; i += 6) {
            p.drawLine(38, y(-i), 42, y(-i));
            p.drawText(45, y(-i) + 4, QString::number(-i));
        }
        QLinearGradient g(0, 10, 0, h + 10);
        g.setColorAt(0, QColor("#ff695f"));
        g.setColorAt(.08, QColor("#fff069"));
        g.setColorAt(.23, QColor("#b9fc71"));
        g.setColorAt(.55, QColor("#6df181"));
        g.setColorAt(1, QColor("#42e68e"));
        const int segments = std::max(1, h / 8);
        for (int k = 0; k < 2; k++) {
            int x = 2 + k * 19;
            p.fillRect(x, 10, 12, h, QColor("#292b31"));
            for (int i = 0; i < segments; i++) {
                int top = 10 + i * h / segments;
                int bottom = 10 + (i + 1) * h / segments;
                if (bottom > y(db[k]))
                    p.fillRect(x, top, 12, bottom - top - 2, g);
            }
            if (hold[k] > -60)
                p.fillRect(x, y(hold[k]), 12, 2, QColor("#fffbd6"));
        }
    }

  private:
    Peaks::Pair db{-72, -72}, hold{-72, -72};
};

void MixerWidget::showEndpoint(int index) {
    auto &strip = strips[index];
    const auto &state = audio.endpoint(index);
    const bool available = state.id != AudioSession::noDevice;
    strip.fader->setEnabled(available);
    strip.mute->setEnabled(available);
    if (!available) {
        strip.value->setText(state.offline ? "Offline" : "—");
        return;
    }
    if (strip.fader->isSliderDown() || (strip.edit.isValid() && strip.edit.elapsed() <= 350))
        return;
    QSignalBlocker faderBlock(strip.fader), muteBlock(strip.mute);
    strip.fader->setValue(state.volume);
    strip.value->setText(QString::number(state.volume) + "%");
    strip.mute->setChecked(state.muted);
    strip.mute->setText(state.muted ? "Muted" : "Mute");
}
void MixerWidget::showApplicationCounts() {
    for (int index = 1; index <= 4; ++index) {
        const auto &state = audio.endpoint(index);
        if (state.offline)
            continue;
        QSet<QString> names;
        for (const auto &app : audio.applications())
            if (app.sink == state.id)
                names.insert(app.name);
        strips[index].detail->setText(QString::number(names.size()) +
                                      (names.size() == 1 ? " app  ▾" : " apps  ▾"));
    }
}
void MixerWidget::showMeters(bool updateReadout) {
    for (int index = 0; index < AudioSession::endpointCount; ++index) {
        auto &strip = strips[index];
        const auto &state = audio.endpoint(index);
        strip.peak->showLevel(state.peaks);
        float peak = std::max(state.peaks.hold[0], state.peaks.hold[1]);
        if (updateReadout && state.id != AudioSession::noDevice)
            strip.readout->setText(peak <= -60 ? "−∞" : QString::number(peak, 'f', 1) + " dB");
    }
}
void MixerWidget::resetMeter(int index) {
    strips[index].peak->showLevel({});
    strips[index].readout->setText("—");
}
void MixerWidget::showApplicationMenu(int index) {
    QMenu menu(this);
    menu.addSection("Route playback to " + strips[index].title);
    if (audio.applications().isEmpty())
        menu.addAction("No playback streams")->setEnabled(false);
    for (const auto &app : audio.applications()) {
        QString from = "Other";
        for (int endpoint = 1; endpoint < AudioSession::endpointCount; ++endpoint)
            if (audio.endpoint(endpoint).id == app.sink)
                from = strips[endpoint].title;
        auto *action = menu.addAction(app.name + "   ·   " + from);
        action->setCheckable(true);
        action->setChecked(app.sink == audio.endpoint(index).id);
        connect(action, &QAction::triggered, this,
                [this, index, application = app.index] { audio.moveApplication(application, index); });
    }
    auto *button = strips[index].detail;
    menu.exec(button->mapToGlobal(QPoint(0, button->height())));
}
namespace {
class BalanceSlider : public QSlider {
  public:
    BalanceSlider() : QSlider(Qt::Horizontal) {
        setRange(-100, 100);
        setFixedSize(110, 28);
        setAccessibleName("Crossfader");
        setToolTip("Double-click to restore the normal mix");
    }

  protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton)
            setValue(0);
        else
            QSlider::mouseDoubleClickEvent(event);
    }
};
} // namespace

QWidget *MixerWidget::createCrossfader(FilterSettings &settings) {
    auto bar = new QWidget;
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    bar->setStyleSheet(R"(
        QFrame#balance {background:transparent;border:1px solid transparent}
        QPushButton {background:transparent;margin:0;padding:0;border-radius:14px}
        QPushButton:hover {background:#41424b}
        QPushButton:checked {background:#504888;border:1px solid #9087ff}
        QSlider {background:transparent}
        QSlider::groove:horizontal,QSlider::sub-page:horizontal {background:#101115;height:4px;border-radius:2px}
        QSlider::handle:horizontal {background:#786fff;border:2px solid #e3e1ff;width:9px;margin:-5px 0;border-radius:6px}
    )");
    auto group = [row] {
        auto frame = new QFrame;
        frame->setObjectName("balance");
        row->addWidget(frame);
        auto layout = new QHBoxLayout(frame);
        layout->setContentsMargins(3, 1, 3, 1);
        layout->setSpacing(1);
        return layout;
    };
    auto outputsRow = group();
    auto selector = new QButtonGroup(bar);
    for (int i = 0; i < 2; ++i) {
        auto button = fadeOutputs[i] = new QPushButton;
        button->setFixedSize(30, 28);
        button->setCheckable(true);
        button->setIcon(routeIcon(isSpeaker(i), false));
        button->setToolTip(outputCaption(i));
        button->setAccessibleName(QString("Crossfade A%1").arg(i));
        selector->addButton(button, i);
        outputsRow->addWidget(button);
    }
    fadeOutputs[0]->setChecked(true);
    row->addSpacing(6);
    auto sliderRow = group();
    auto slider = new BalanceSlider;
    std::array<QPushButton *, 2> sides{new QPushButton, new QPushButton};
    sliderRow->addWidget(sides[0]);
    sliderRow->addWidget(slider);
    sliderRow->addWidget(sides[1]);

    // Coalesce drag events before issuing PipeWire control updates.
    auto timer = new QTimer(bar);
    timer->setSingleShot(true);
    timer->setInterval(25);
    auto apply = [=, &settings] {
        timer->stop();
        if (!settings.crossfade(sides[0]->property("bus").toString(),
                                sides[1]->property("bus").toString(),
                                selector->checkedId(), slider->value())) {
            slider->setValue(0);
            settings.crossfade({}, {}, 0, 0);
            QToolTip::showText(slider->mapToGlobal(QPoint()), "Could not apply crossfade", slider);
        }
    };
    connect(timer, &QTimer::timeout, bar, apply);
    connect(slider, &QSlider::valueChanged, bar, [timer] {
        if (!timer->isActive())
            timer->start();
    });
    connect(selector, &QButtonGroup::idClicked, bar, apply);
    connect(qApp, &QCoreApplication::aboutToQuit, bar, [timer, &settings] {
        timer->stop();
        settings.crossfade({}, {}, 0, 0);
    });

    for (int side = 0; side < 2; ++side) {
        auto button = sides[side];
        button->setFixedSize(30, 28);
        auto choose = [this, button, side](int index) {
            const auto title = strips[index].title;
            button->setIcon(stripIcon(index, 1));
            button->setProperty("bus", strips[index].bus);
            button->setToolTip(title);
            button->setAccessibleName((side ? "Right channel: " : "Left channel: ") + title);
        };
        choose(side + 1);
        connect(button, &QPushButton::clicked, bar, [this, button, side, sides, choose, apply] {
            QMenu menu(button);
            for (int i = 1; i <= 4; ++i) {
                const auto title = strips[i].title;
                if (strips[i].bus == sides[1 - side]->property("bus").toString())
                    continue;
                auto action = menu.addAction(stripIcon(i, 1), title);
                action->setData(i);
                action->setCheckable(true);
                action->setChecked(strips[i].bus == button->property("bus").toString());
            }
            if (auto action = menu.exec(button->mapToGlobal(QPoint(0, button->height())))) {
                choose(action->data().toInt());
                apply();
            }
        });
    }
    return bar;
}

bool MixerWidget::isSpeaker(int slot) const {
    static const QRegularExpression headphones("maxwell|headphone|headset",
                                               QRegularExpression::CaseInsensitiveOption);
    int choice = QSettings("LocalAudio", "Display").value(outputs.selected[slot] + "/icon").toInt();
    if (choice)
        return choice == 2;
    return !outputs.selected[slot].contains(headphones);
}
QString MixerWidget::shortName(const QString &name) const {
    auto custom = QSettings("LocalAudio", "Display").value(name + "/name").toString();
    if (!custom.isEmpty())
        return custom;
    if (name.contains("Audeze_Maxwell"))
        return "Maxwell";
    if (name.contains("__SPDIF__"))
        return "S/PDIF";
    if (name.contains("hdmi"))
        return "HDMI";
    if (name.contains("__Headphones__"))
        return "Headphones";
    if (name.contains("__Speaker__"))
        return "Speakers";
    return outputs.choices.value(name, "Offline");
}

bool MixerWidget::scanOutputs() {
    auto devices = outputClient.list();
    if (!devices)
        return false;
    outputs = std::move(*devices);
    return true;
}
QString MixerWidget::outputCaption(int slot) const {
    const auto &name = outputs.selected[slot];
    return "A" + QString::number(slot) + "   ·   " + shortName(name).left(24);
}
void MixerWidget::addOutputEqGroup(QPushButton *group) {
    eqGroups.append(group);
    updateOutputDisplays();
}
void MixerWidget::updateOutputDisplays() {
    for (int slot = 0; slot < 2; ++slot) {
        const int index = 5 + slot;
        auto &strip = strips[index];
        if (audio.bindEndpoint(index, outputs.selected[slot].toUtf8())) {
            strip.edit.invalidate();
            showEndpoint(index);
        }

        QPixmap pixmap(48, 48);
        pixmap.fill(Qt::transparent);
        pixmap.setDevicePixelRatio(2);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor("#ffb342"), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        drawOutput(painter, isSpeaker(slot));
        painter.end();
        outputIcons[slot]->setPixmap(pixmap);
        if (auto *button = fadeOutputs[slot]) {
            button->setIcon(routeIcon(isSpeaker(slot), false));
            button->setToolTip(outputCaption(slot));
        }

        for (auto *button : findChildren<QPushButton *>("route"))
            if (button->property("output").toInt() == slot)
                button->setIcon(routeIcon(isSpeaker(slot), button->isChecked()));
        auto *button = outputButtons[slot];
        button->setText(
            button->fontMetrics().elidedText(shortName(outputs.selected[slot]), Qt::ElideRight, 92) +
            "  ▾");
        button->setToolTip(outputCaption(slot));
        for (int group = slot; group < eqGroups.size(); group += 2) {
            eqGroups[group]->setText(outputCaption(slot));
            eqGroups[group]->setIcon(routeIcon(isSpeaker(slot), false));
        }
    }
}
void MixerWidget::chooseOutput(int slot) {
    if (!scanOutputs()) {
        QMessageBox::warning(this, "Outputs", "Could not read the output devices.");
        return;
    }
    updateOutputDisplays();

    QMenu menu(this);
    menu.addSection("A" + QString::number(slot) + "   ·   All four channels");
    for (auto it = outputs.choices.cbegin(); it != outputs.choices.cend(); ++it) {
        auto *action = menu.addAction(
            it.value() + (it.key() == outputs.selected[1 - slot] ? "   (swap A0 and A1)" : ""));
        action->setData(it.key());
        action->setCheckable(true);
        action->setChecked(it.key() == outputs.selected[slot]);
    }
    auto *button = outputButtons[slot];
    auto *action = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
    if (!action || action->data().toString() == outputs.selected[slot])
        return;
    if (!outputClient.select(slot, action->data().toString()))
        QMessageBox::warning(this, "Outputs",
                             "Could not switch devices. Check that the device is connected.");
    if (scanOutputs())
        updateOutputDisplays();
}

MixerWidget::MixerWidget(QTabWidget *tabs, FilterSettings &settings) : QWidget(tabs) {
    QString hp = "usb-Audeze_LLC_Audeze_Maxwell_XBOX_Dongle_0000000000000000-00.";
    QStringList devices = {"voice_out",
                           "bus_game",
                           "bus_chat",
                           "bus_media",
                           "bus_aux",
                           "alsa_output." + hp + "analog-stereo",
                           "alsa_output.usb-Generic_USB_Audio-00.HiFi__SPDIF__sink"};
    QStringList titles = {"Microphone", "Game", "Chat", "Media", "Aux", "A0", "A1"};
    outputs.selected = devices.mid(5);
    devices << "bus_stream";
    titles << "A2";
    scanOutputs();
    devices[5] = outputs.selected[0];
    devices[6] = outputs.selected[1];
    setObjectName("mixer");
    setStyleSheet(R"(
  QWidget#mixer,QFrame#strip,QLabel{background:transparent;border:none}
  QPushButton{background:transparent;border:none;color:#b8b4ff;padding:6px 9px;margin:0;font-size:13px}
  QPushButton#mute{background:#292a32;color:#f1f1f6}
  QPushButton:hover,QPushButton#mute:hover{background:#393946;color:white}
  QPushButton#route{padding:5px 0;background:#292a32;border:none;color:#eee}
  QPushButton#eqLink{border:1px solid #454650;color:#e9e9f1;padding:7px;background:#202127}
  QPushButton#route:hover{background:#434259}
  QPushButton#route:checked, QPushButton#mute:checked,QPushButton#mute:checked:hover,QPushButton#route:checked:hover{background:#872e42;border-color:#eb6074}
  QPushButton#detail{background:transparent;border:none;color:#b6b7c7;padding:4px}
  QPushButton#detail:hover{background:#343443;color:white}
  QSlider{background:transparent}
  QSlider::groove:vertical{width:8px;background:#34353b;border-radius:4px}

  QSlider::handle:vertical{height:17px;margin:0 -11px;background:#ececf4;border:1px solid #adadbb;border-radius:5px}
  QMenu{background:#212228;color:white;border:1px solid #484953;padding:6px}
  QMenu::item{padding:7px 20px} QMenu::item:selected{background:#514bc4}
  )");
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 24, 0, 10);
    root->setSpacing(12);

    auto row = new QHBoxLayout;
    row->setSpacing(16);
    root->addLayout(row, 1);
    for (int group = 0; group < 3; group++) {
        if (group) {
            auto rule = new QFrame;
            rule->setFixedWidth(1);
            rule->setStyleSheet("background:#36373e");
            row->addWidget(rule);
        }
        auto section = new QVBoxLayout;
        section->setSpacing(9);
        row->addLayout(section, group == 1 ? 4 : group == 2 ? 3 : 1);
        auto head = new QLabel(QStringList{"CAPTURE", "CHANNELS", "OUTPUTS"}[group]);
        head->setStyleSheet("color:#a5a6b5;font-size:11px;font-weight:700;letter-spacing:1px");
        section->addWidget(head, 0, Qt::AlignCenter);
        auto bank = new QHBoxLayout;
        bank->setSpacing(10);
        section->addLayout(bank, 1);
        for (int i = group == 0 ? 0 : group == 1 ? 1 : 5; i < (group == 0 ? 1 : group == 1 ? 5 : 8); i++) {
            bank->addWidget(createStrip(tabs, settings, group, i, devices[i], titles[i]), 1);
        }
    }
    connect(&audio, &AudioSession::endpointChanged, this, &MixerWidget::showEndpoint);
    connect(&audio, &AudioSession::applicationsChanged, this, &MixerWidget::showApplicationCounts);
    connect(&audio, &AudioSession::metersUpdated, this, &MixerWidget::showMeters);
    connect(&audio, &AudioSession::meterReset, this, &MixerWidget::resetMeter);
    updateOutputDisplays();
    audio.start();
}

QFrame *MixerWidget::createStrip(QTabWidget *tabs, FilterSettings &settings, int group, int i,
                                 const QString &name, const QString &title) {
    auto &strip = strips[i];
    audio.bindEndpoint(i, name.toUtf8());
    strip.title = title;
    strip.bus = name;
    auto card = new QFrame;
    card->setObjectName("strip");
    card->setProperty("role", QString::number(group));
    auto col = new QVBoxLayout(card);
    col->setContentsMargins(9, 16, 9, 12);
    col->setSpacing(8);
    auto icon = new QLabel;
    if (i >= 5 && i < 7)
        outputIcons[i - 5] = icon;
    icon->setFixedSize(32, 32);
    icon->setAlignment(Qt::AlignCenter);
    icon->setPixmap(stripIcon(i, group));
    col->addWidget(icon, 0, Qt::AlignHCenter);
    auto titleLabel = new QLabel(strip.title);
    titleLabel->setStyleSheet("font-weight:650;font-size:15px");
    col->addWidget(titleLabel, 0, Qt::AlignCenter);
    if (group == 1) {
        strip.detail = new QPushButton("0 apps  ▾");
        strip.detail->setObjectName("detail");
        col->addWidget(strip.detail);
        connect(strip.detail, &QPushButton::clicked, this, [this, i] { showApplicationMenu(i); });
    } else if (group == 2 && i < 7) {
        auto b = outputButtons[i - 5] = new QPushButton;
        b->setObjectName("detail");
        col->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, i] { chooseOutput(i - 5); });
    } else if (!i) {
        auto b = new QPushButton("Input  ▾");
        b->setObjectName("detail");
        col->addWidget(b);
        auto select = [b](bool open) {
            QString path = QCoreApplication::applicationDirPath() + "/routing/microphones.py";
            QProcess proc;
            proc.start("/usr/bin/python3", {path});
            if (!proc.waitForFinished(3000) || proc.exitCode()) {
                b->setText("Offline  ▾");
                return;
            }
            auto obj = QJsonDocument::fromJson(proc.readAllStandardOutput()).object();
            auto choices = obj["devices"].toObject();
            QString key = obj["selected"].toString();
            if (open) {
                QMenu menu(b);
                for (auto k : choices.keys()) {
                    auto a = menu.addAction(choices[k].toString());
                    a->setData(k);
                    a->setCheckable(true);
                    a->setChecked(k == key);
                }
                if (choices.isEmpty())
                    menu.addAction("No inputs available")->setEnabled(false);
                if (auto a = menu.exec(b->mapToGlobal(QPoint(0, b->height()))); a && a->isEnabled()) {
                    auto name = a->data().toString();
                    bool switched = QProcess::execute("/usr/bin/python3", {path, name}) == 0;
                    if (!switched && QMessageBox::question(b, "Microphone",
                            "Voice Mic could not connect to this input live. Reload Audio Matrix filters "
                            "to retry? This briefly interrupts mixer audio.", QMessageBox::Yes | QMessageBox::No,
                            QMessageBox::No) == QMessageBox::Yes) {
                        switched = QProcess::execute("/usr/bin/python3", {path, name, "--reload"}) == 0;
                        if (!switched)
                            QMessageBox::warning(b, "Microphone",
                                "Could not verify the input after reload. Check the device connection.");
                    }
                    if (switched)
                        key = name;
                }
            }
            QString label = choices[key].toString("Offline");
            b->setToolTip(label);
            b->setText(b->fontMetrics().elidedText(label, Qt::ElideRight, 96) + "  ▾");
        };
        select(false);
        connect(&audio, &AudioSession::captureDevicesChanged, b, [select] { select(false); },
                Qt::QueuedConnection);
        connect(b, &QPushButton::clicked, this, [select] { select(true); });
    } else {
        auto hint = new QLabel("Stream");
        hint->setFixedHeight(26);
        hint->setStyleSheet("color:#b6b7c7;font-size:12px");
        col->addWidget(hint, 0, Qt::AlignCenter);
    }
    auto rails = new QHBoxLayout;
    rails->addStretch();
    strip.fader = new VolumeSlider;
    strip.fader->setToolTip("Double-click to reset volume to 100%");
    strip.fader->setFixedWidth(38);
    strip.fader->setMinimumHeight(150);
    strip.fader->setRange(0, 100);
    strip.fader->setEnabled(false);
    strip.fader->setAccessibleName(strip.title + " volume");
    rails->addWidget(strip.fader);
    rails->addSpacing(8);
    strip.peak = new PeakMeter;
    strip.peak->setFixedWidth(70);
    strip.peak->setToolTip(i == 0 ? "Mono microphone · both rails" : "Left / Right · dBFS");
    rails->addWidget(strip.peak);
    rails->addStretch();
    col->addLayout(rails, 1);
    auto numbers = new QHBoxLayout;
    strip.value = new QLabel("—");
    strip.value->setStyleSheet("font-weight:650");
    strip.readout = new QLabel("—");
    strip.readout->setStyleSheet("font-size:11px;color:#adb0bf");
    strip.readout->setToolTip("Peak level in dBFS");
    numbers->addStretch();
    numbers->addWidget(strip.value);
    numbers->addSpacing(5);
    numbers->addWidget(strip.readout);
    numbers->addStretch();
    col->addLayout(numbers);
    strip.mute = new QPushButton("Mute");
    strip.mute->setEnabled(false);
    strip.mute->setObjectName("mute");
    strip.mute->setCheckable(true);
    col->addWidget(strip.mute);
    if (group == 1) {
        auto pair = new QHBoxLayout;
        pair->setSpacing(6);
        col->addLayout(pair);
        strip.mute->setToolTip("Mute " + strip.title + " on all outputs");
        for (int out = 0; out < 3; out++) {
            QString dev = QString("A%1").arg(out);
            QString node = name + (out == 2 ? "_stream_in" : out ? "_spdif_in" : "_maxwell_in");
            const QString path = strip.title + " → " + dev;
            auto button = new QPushButton;
            button->setCheckable(true);
            button->setObjectName("route");
            button->setAccessibleName("Mute " + path);
            button->setProperty("path", node);
            button->setIconSize(QSize(20, 20));
            button->setFixedHeight(33);
            pair->addWidget(button, 1);
            button->setProperty("output", out);
            button->setText(dev);
            auto showState = [this, button, out, path](bool muted) {
                button->setChecked(muted);
                button->setIcon(routeIcon(out < 2 && isSpeaker(out), muted, out == 2));
                button->setToolTip((muted ? "Unmute " : "Mute ") + path);
            };
            showState(settings.routeMuted(node));
            connect(button, &QPushButton::clicked, this, [&settings, node, showState, path](bool muted) {
                settings.setValue(node, "routeMuted", muted);
                if (!settings.sync() || !settings.apply(node)) {
                    settings.setValue(node, "routeMuted", !muted);
                    settings.sync();
                    showState(!muted);
                    QToolTip::showText(QCursor::pos(), "Could not change " + path);
                    return;
                }
                showState(muted);
            });
        }
    } else if (group == 0) {
        col->addSpacing(41);
    }
    if (group < 2) {
        auto b = new QPushButton(i ? "EQ  ›" : "Effects  ›");
        b->setObjectName("eqLink");
        col->addWidget(b);
        connect(b, &QPushButton::clicked, this, [tabs, i] { tabs->setCurrentIndex(i ? i : 5); });
    } else {
        strip.mute->setMinimumHeight(40);
    }

    connect(strip.fader, &QSlider::valueChanged, this, [this, i](int percent) {
        if (!audio.setVolume(i, percent))
            return;
        auto &strip = strips[i];
        strip.edit.restart();
        strip.value->setText(QString::number(percent) + "%");
    });
    connect(strip.mute, &QPushButton::toggled, this, [this, i](bool muted) {
        if (!audio.setMuted(i, muted))
            return;
        auto &strip = strips[i];
        strip.edit.restart();
        strip.mute->setText(muted ? "Muted" : "Mute");
    });
    return card;
}

void MixerWidget::preferences() {
    QSettings prefs("LocalAudio", "Display");
    QDialog d(this);
    d.setWindowTitle("Settings");
    d.setMinimumWidth(530);
    auto form = new QFormLayout(&d);
    form->setSpacing(16);
    form->setContentsMargins(24, 22, 24, 22);
    auto theme = new QComboBox;
    theme->addItems({"Original", "Tokyo Night", "Gruvbox"});
    theme->setIconSize({60, 18});
    for (int i = 0; i < 3; i++) {
        QPixmap swatch(60, 18);
        QPainter p(&swatch);
        p.fillRect(0, 0, 20, 18, QColor(QStringList{"#15161a", "#171b2d", "#282828"}[i]));
        p.fillRect(20, 0, 20, 18, QColor(QStringList{"#817afa", "#7aa2f7", "#fabd2f"}[i]));
        p.fillRect(40, 0, 20, 18, QColor(QStringList{"#d9ccff", "#bc9aff", "#fe8019"}[i]));
        p.end();
        theme->setItemIcon(i, QIcon(swatch));
    }
    theme->setCurrentIndex(prefs.value("theme", 0).toInt());
    form->addRow("Theme", theme);
    QLineEdit *names[2];
    QComboBox *icons[2];
    auto devices = outputs.selected;
    for (int i = 0; i < 2; i++) {
        auto row = new QHBoxLayout;
        auto key = devices[i];
        auto edit = names[i] = new QLineEdit(prefs.value(key + "/name").toString());
        edit->setPlaceholderText(outputs.choices.value(key, key));
        edit->setMaxLength(48);
        row->addWidget(edit);
        auto icon = icons[i] = new QComboBox;
        icon->addItem("Auto");
        icon->addItem(routeIcon(false, false), "Headphones");
        icon->addItem(routeIcon(true, false), "Speakers");
        icon->setCurrentIndex(prefs.value(key + "/icon", 0).toInt());
        row->addWidget(icon);
        form->addRow(QString("A%1 output name").arg(i), row);
    }
    QSettings recovery(QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Recovery");
    auto group = new QGroupBox("Audio Recovery");
    auto layout = new QFormLayout(group);
    auto automatic = new QCheckBox("Automatic Discord recovery");
    auto full = new QCheckBox("Allow full audio restart if soft recovery fails");
    automatic->setChecked(recovery.value("automatic", true).toBool());
    full->setChecked(recovery.value("full", true).toBool());
    layout->addRow(automatic);
    layout->addRow(full);
    auto status = new QLabel;
    status->setWordWrap(true);
    auto repair = new QPushButton("Recover audio services");
    repair->setToolTip("Restarts screen-sharing portals and may interrupt audio. Uses saved settings.");
    layout->addRow("Recovery status", status);
    layout->addRow(repair);
    form->addRow(group);

    auto timer = new QTimer(group);
    auto refresh = [status, repair] {
        QFile file(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)
                   + "/audio-matrix-recovery/status");
        bool live = file.open(QIODevice::ReadOnly)
                    && file.fileTime(QFileDevice::FileModificationTime).secsTo(QDateTime::currentDateTime()) < 90;
        auto message = live ? QString::fromUtf8(file.readAll()) : QString("Watchdog unavailable");
        status->setText(message);
        repair->setEnabled(live && !message.endsWith("…") && !message.startsWith("Recovery cooldown"));
    };
    connect(timer, &QTimer::timeout, group, refresh);
    timer->start(1000);
    refresh();
    connect(repair, &QPushButton::clicked, group, [group, status, repair, full, &recovery] {
        if (full->isChecked() != recovery.value("full", true).toBool()) {
            QMessageBox::information(group, "Audio Recovery", "Save the restart setting before recovering.");
            return;
        }
        if (QMessageBox::question(group, "Audio Recovery",
                "Restart screen-sharing portals now? This can stop active shares and interrupt audio.")
            != QMessageBox::Yes)
            return;
        repair->setEnabled(false);
        status->setText("Requesting recovery…");
        auto process = new QProcess(group);
        connect(process, &QProcess::finished, group, [group, process](int code) {
            if (code)
                QMessageBox::warning(group, "Audio Recovery", "Could not contact the recovery service.");
            process->deleteLater();
        });
        process->start("systemctl", {"--user", "reload", "audio-matrix-recovery.service"});
    });
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    if (d.exec() != QDialog::Accepted)
        return;
    for (int i = 0; i < 2; i++) {
        prefs.setValue(devices[i] + "/name", names[i]->text().trimmed());
        prefs.setValue(devices[i] + "/icon", icons[i]->currentIndex());
    }
    recovery.setValue("automatic", automatic->isChecked());
    recovery.setValue("full", full->isChecked());
    prefs.setValue("theme", theme->currentIndex());
    prefs.sync();
    updateOutputDisplays();
}
