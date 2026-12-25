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
QIcon routeIcon(bool speaker, bool muted) {
    QPixmap pix(48, 48);
    pix.fill(Qt::transparent);
    pix.setDevicePixelRatio(2);
    QPainter pen(&pix);
    pen.setRenderHint(QPainter::Antialiasing);
    pen.setPen(QPen(QColor(muted ? "#ffffff" : "#dbd9ff"), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
        pen.drawRoundedRect(2, 3, 20, 15, 2, 2);
        line(8, 21, 16, 21);
        line(12, 18, 12, 21);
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

class PeakMeter : public QWidget {
  public:
    void showLevel(float peak, float holdLevel) {
        if (db == peak && hold == holdLevel)
            return;
        db = peak;
        hold = holdLevel;
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        int h = height() - 18;
        auto y = [h](float v) { return 9 + int(h * std::clamp(-v / 60.f, 0.f, 1.f)); };
        p.setBrush(QColor("#0a0b0f"));
        p.drawRoundedRect(4, 9, 10, h, 5, 5);
        p.setPen(QColor("#474851"));
        for (int i = 0; i <= 60; i += 6)
            p.drawLine(15, y(-i), 18, y(-i));
        QLinearGradient g(0, 9, 0, h + 9);
        g.setColorAt(0, QColor("#ff616a"));
        g.setColorAt(.09, QColor("#ffb945"));
        g.setColorAt(.21, QColor("#46d993"));
        g.setColorAt(1, QColor("#1dbb80"));
        p.fillRect(5, y(db), 8, 9 + h - y(db), g);
        if (hold > -60)
            p.fillRect(4, y(hold), 10, 2, Qt::white);
    }

  private:
    float db = -72.f;
    float hold = -72.f;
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
        strip.peak->showLevel(state.peak, state.peakHold);
        if (updateReadout && state.id != AudioSession::noDevice && state.peakHold > -72.f)
            strip.readout->setText(state.peakHold <= -60 ? "−∞"
                                                         : QString::number(qRound(state.peakHold)) + " dB");
    }
}
void MixerWidget::resetMeter(int index) {
    strips[index].peak->showLevel(-72.f, -72.f);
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
bool MixerWidget::isSpeaker(int slot) const {
    static const QRegularExpression headphones("maxwell|headphone|headset",
                                               QRegularExpression::CaseInsensitiveOption);
    return !outputs.selected[slot].contains(headphones);
}
QString MixerWidget::shortName(const QString &name) const {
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
    return "A" + QString::number(slot) + "   ·   " + outputs.choices.value(name, shortName(name));
}
void MixerWidget::addOutputEqGroup(QGroupBox *group) { eqGroups.append(group); }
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

        for (auto *button : findChildren<QPushButton *>("route"))
            if (button->property("output").toInt() == slot)
                button->setIcon(routeIcon(isSpeaker(slot), button->isChecked()));
        auto *button = outputButtons[slot];
        button->setText(
            button->fontMetrics().elidedText(shortName(outputs.selected[slot]), Qt::ElideRight, 92) +
            "  ▾");
        button->setToolTip(outputCaption(slot));
        for (int group = slot; group < eqGroups.size(); group += 2)
            eqGroups[group]->setTitle(outputCaption(slot));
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
    QStringList titles = {"Voice Mic", "Game", "Chat", "Media", "Aux", "A0", "A1"};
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
  QPushButton#route{padding:4px 0;background:transparent;border:none}
  QPushButton#route:hover{background:#434259}
  QPushButton#route:checked, QPushButton#mute:checked,QPushButton#mute:checked:hover,QPushButton#route:checked:hover{background:#872e42;border-color:#eb6074}
  QPushButton#detail{background:transparent;border:none;color:#b6b7c7;padding:4px}
  QPushButton#detail:hover{background:#343443;color:white}
  QSlider{background:transparent}
  QSlider::groove:vertical{width:8px;background:#34353b;border-radius:4px}
  QSlider::add-page:vertical{background:#7269f7;border-radius:4px}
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
    } else {
        auto hint = new QLabel(i == 7 ? "Stream" : "Processed");
        hint->setFixedHeight(26);
        hint->setStyleSheet("color:#b6b7c7;font-size:12px");
        col->addWidget(hint, 0, Qt::AlignCenter);
    }
    auto rails = new QHBoxLayout;
    rails->addStretch();
    strip.fader = new QSlider(Qt::Vertical);
    strip.fader->setFixedWidth(38);
    strip.fader->setMinimumHeight(150);
    strip.fader->setRange(0, 100);
    strip.fader->setEnabled(false);
    strip.fader->setAccessibleName(strip.title + " volume");
    rails->addWidget(strip.fader);
    rails->addSpacing(8);
    strip.peak = new PeakMeter;
    strip.peak->setFixedWidth(20);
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
                if (out != 2)
                    button->setIcon(routeIcon(isSpeaker(out), muted));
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
    } else
        col->addSpacing(41);
    if (group < 2) {
        auto b = new QPushButton(i ? "EQ  ›" : "Effects  ›");
        col->addWidget(b);
        connect(b, &QPushButton::clicked, this, [tabs, i] { tabs->setCurrentIndex(i ? i : 5); });
    } else {
        auto l = new QLabel(i == 7 ? "Discord" : "All channels");
        l->setStyleSheet("color:#c7ab80;font-size:12px");
        l->setFixedHeight(31);
        col->addWidget(l, 0, Qt::AlignCenter);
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
