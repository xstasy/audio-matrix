#include "layout_editor.h"
#include "channel_icons.h"
#include "controls.h"
#include "filter_settings.h"
#include "mixer_widget.h"
#include "output_icons.h"
#include <QtWidgets>
#include <algorithm>
#include <array>

namespace {
using namespace MatrixLayout;
using ChannelIcons::busIcon;

bool editBus(QWidget *parent, Layout &layout, int index) {
    const bool adding = index == layout.buses.size();
    auto bus = adding ? layout.newBus() : layout.buses[index];
    if (bus.slot < 0 || bus.fixed())
        return false;
    QDialog dialog(parent);
    dialog.setWindowTitle(adding ? "Add channel" : "Edit channel");
    auto form = new QFormLayout(&dialog);
    form->setContentsMargins(22, 22, 22, 22);
    auto name = new QLineEdit(bus.name);
    name->setMaxLength(36);
    name->setMinimumWidth(270);
    name->setPlaceholderText("Channel name");
    form->addRow("Name", name);
    auto icon = new QComboBox;
    for (const auto &choice : icons())
        icon->addItem(busIcon(choice, mixerTheme().icon), choice);
    icon->setCurrentText(bus.icon);
    form->addRow("Icon", icon);
    auto colors = new QHBoxLayout;
    auto color = new QPushButton;
    auto reset = new QPushButton("Use theme");
    colors->addWidget(color, 1);
    colors->addWidget(reset);
    form->addRow("Color", colors);
    auto update = [&] {
        color->setText(bus.color.isEmpty() ? "Theme" : bus.color);
        bus.icon = icon->currentText();
        color->setIcon(busIcon(bus));
    };
    QObject::connect(icon, &QComboBox::currentTextChanged, &dialog, update);
    QObject::connect(color, &QPushButton::clicked, &dialog, [&] {
        const auto pick = QColorDialog::getColor(
            bus.color.isEmpty() ? mixerTheme().accent : QColor(bus.color), &dialog, "Channel color");
        if (pick.isValid())
            bus.color = pick.name();
        update();
    });
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&] {
        bus.color.clear();
        update();
    });
    update();
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        bus.name = name->text().trimmed();
        auto next = layout;
        if (adding)
            next.buses.append(bus);
        else
            next.buses[index] = bus;
        if (!valid(next)) {
            QMessageBox::warning(&dialog, "Channel name", "Choose a unique, non-empty channel name.");
            return;
        }
        layout = next;
        dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return dialog.exec() == QDialog::Accepted;
}

QStringList affected(const Bus &bus, const MixerWidget &mixer, const Layout &layout) {
    QStringList result;
    int index = mixer.layoutConfig().index(bus.id);
    if (index >= 0) {
        const auto audio = mixer.session();
        for (const auto &app : audio->applications())
            if (audio->destination(app.sink) == bus.endpoint())
                result << "App  ·  " + app.caption();
    }
    for (const auto &v : layout.rules) {
        const auto rule = v.toObject();
        if (rule["bus"].toString() != bus.id)
            continue;
        QStringList fields;
        for (auto field : {"app", "binary", "title"})
            if (!rule[field].toString().isEmpty())
                fields << rule[field].toString();
        result << "Rule  ·  " + fields.join(" / ");
    }
    QFile f(QFileInfo(path()).dir().filePath("Nodes.json"));
    if (f.open(QIODevice::ReadOnly)) {
        for (const auto &v : QJsonDocument::fromJson(f.readAll()).array()) {
            const auto rule = v.toObject();
            auto endpoint = [&](const QString &key) {
                return QJsonDocument::fromJson(rule[key].toString().toUtf8()).array().at(2).toString();
            };
            if (endpoint("target") == bus.endpoint())
                result << "Saved connection  ·  " + endpoint("source");
            if (endpoint("source") == bus.endpoint())
                result << "Monitor connection  ·  " + endpoint("target");
        }
    }
    QProcess snapshot;
    snapshot.start(QCoreApplication::applicationDirPath() + "/audio-matrix-helper", {"nodes", "snapshot"});
    if (snapshot.waitForFinished(3000) && !snapshot.exitCode()) {
        const auto graph = QJsonDocument::fromJson(snapshot.readAllStandardOutput()).object();
        QHash<QString, QJsonObject> nodes;
        for (const auto &v : graph["nodes"].toArray())
            nodes.insert(v.toObject()["id"].toString(), v.toObject());
        for (const auto &link : graph["links"].toArray()) {
            const auto &from = nodes.value(link.toObject()["source"].toString());
            const auto &to = nodes.value(link.toObject()["target"].toString());
            if (from["node"] == bus.endpoint() && to["kind"] == "consumer")
                result << "Recording  ·  " + to["name"].toString();
        }
    }
    if (Controls::instance().hasBindings("bus." + bus.id))
        result << "Keyboard, MIDI or active Stream Deck assignments";
    return result;
}
} // namespace

void editLayout(MixerWidget &mixer, FilterSettings &settings, QWidget *parent) {
    using namespace MatrixLayout;
    const Layout start = load();
    auto layout = start;
    QDialog d(parent);
    d.setWindowTitle("Channels and outputs");
    d.resize(590, 490);
    auto root = new QVBoxLayout(&d);
    root->setContentsMargins(20, 20, 20, 20);
    auto outputs = new QGroupBox("Active outputs");
    auto switches = new QGridLayout(outputs);
    switches->setHorizontalSpacing(14);
    auto a0 = new QCheckBox("A0   Main");
    a0->setChecked(true);
    a0->setEnabled(false);
    auto a1 = new QCheckBox("A1   Second device");
    auto a2 = new QCheckBox("A2   Stream");
    a2->setToolTip("Keep Chat off A2 to exclude callers. Disable A2 to use Fluxer’s own selections.");
    a1->setObjectName("enableA1");
    a2->setObjectName("enableA2");
    a1->setChecked(layout.a1);
    a2->setChecked(layout.a2);
    QSettings display("LocalAudio", "Display");
    struct OutputPicker {
        QString device, initial;
        QComboBox *picker;
        bool changed() const { return picker->currentText() != initial; }
    };
    std::array<OutputPicker, 3> icons;
    const std::array buttonsBySlot{a0, a1, a2};
    for (int slot = 0; slot < 3; ++slot) {
        auto button = buttonsBySlot[slot];
        auto picker = new QComboBox;
        picker->setObjectName(QString("outputIcon%1").arg(slot));
        picker->setAccessibleName(button->text().simplified() + " icon");
        picker->setIconSize({20, 20});
        const auto device = mixer.configuredOutput(slot);
        icons[slot] = {device, OutputIcons::preference(display, device), picker};
        for (const auto &choice : OutputIcons::choices())
            picker->addItem(ChannelIcons::routeIcon(OutputIcons::resolve(device, choice)), choice);
        picker->setCurrentText(icons[slot].initial);
        picker->setEnabled(button->isChecked());
        QObject::connect(button, &QCheckBox::toggled, picker, &QWidget::setEnabled);
        switches->addWidget(button, 0, slot);
        switches->addWidget(picker, 1, slot);
        switches->setColumnStretch(slot, 1);
    }
    root->addWidget(outputs);
    root->addWidget(new QLabel("Mixer channels"));
    auto channels = new QListWidget;
    channels->setObjectName("channelList");
    channels->setIconSize({24, 24});
    channels->setSpacing(2);
    root->addWidget(channels, 1);
    auto row = new QHBoxLayout;
    auto add = new QPushButton("Add…");
    auto edit = new QPushButton("Edit…");
    auto up = new QPushButton("Move up");
    auto down = new QPushButton("Move down");
    auto remove = new QPushButton("Remove…");
    for (auto b : {add, edit, up, down, remove}) {
        b->setAutoDefault(false);
        row->addWidget(b);
    }
    root->addLayout(row);
    auto note = new QLabel("New channels start with A2 off. Disabling an output keeps its settings.\n"
                           "With A2 enabled, Fluxer shares the full A2 mix even if you select individual apps.");
    note->setWordWrap(true);
    note->setTextFormat(Qt::PlainText);
    root->addWidget(note);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
    auto apply = buttons->button(QDialogButtonBox::Apply);
    root->addWidget(buttons);

    QString replacement, removed;
    auto iconsChanged = [&] {
        return std::any_of(icons.begin(), icons.end(), [](const auto &icon) { return icon.changed(); });
    };
    auto update = [&] {
        const int i = channels->currentRow();
        const bool movable = i >= 2;
        edit->setEnabled(movable);
        up->setEnabled(i > 2);
        down->setEnabled(movable && i + 1 < layout.buses.size());
        remove->setEnabled(movable && removed.isEmpty());
        add->setEnabled(removed.isEmpty() && layout.buses.size() < MaxBuses);
        layout.a1 = a1->isChecked();
        layout.a2 = a2->isChecked();
        apply->setEnabled(iconsChanged() || toJson(layout) != toJson(start));
    };
    auto populate = [&](int current) {
        channels->clear();
        for (const auto &bus : layout.buses) {
            auto entry =
                new QListWidgetItem(busIcon(bus), bus.name + (bus.fixed() ? "    ·    Fixed" : ""), channels);
            entry->setSizeHint({0, 35});
            entry->setToolTip(bus.endpoint());
        }
        channels->setCurrentRow(std::min(current, int(layout.buses.size()) - 1));
        update();
    };
    QObject::connect(channels, &QListWidget::currentRowChanged, &d, update);
    for (auto button : {a1, a2})
        QObject::connect(button, &QCheckBox::toggled, &d, update);
    for (const auto &icon : icons)
        QObject::connect(icon.picker, &QComboBox::currentTextChanged, &d, update);
    QObject::connect(add, &QPushButton::clicked, &d, [&] {
        if (editBus(&d, layout, layout.buses.size()))
            populate(layout.buses.size() - 1);
    });
    QObject::connect(edit, &QPushButton::clicked, &d, [&] {
        int i = channels->currentRow();
        if (editBus(&d, layout, i))
            populate(i);
    });
    QObject::connect(channels, &QListWidget::itemDoubleClicked, edit, &QPushButton::click);
    for (auto button : {up, down})
        QObject::connect(button, &QPushButton::clicked, &d, [&, button] {
            int i = channels->currentRow(), next = i + (button == up ? -1 : 1);
            layout.buses.swapItemsAt(i, next);
            populate(next);
        });
    QObject::connect(remove, &QPushButton::clicked, &d, [&] {
        const int index = channels->currentRow();
        const auto bus = layout.buses[index];
        if (start.index(bus.id) < 0) {
            layout.buses.removeAt(index);
            populate(index);
            return;
        }
        QDialog dialog(&d);
        dialog.setWindowTitle("Remove " + bus.name);
        auto form = new QFormLayout(&dialog);
        auto list = new QListWidget;
        list->setMinimumWidth(430);
        list->addItems(affected(bus, mixer, layout));
        if (!list->count())
            list->addItem("No active apps or saved rules detected");
        form->addRow(list);
        auto target = new QComboBox;
        for (const auto &other : layout.buses)
            if (other.id != bus.id)
                target->addItem(busIcon(other), other.name, other.id);
        target->setPlaceholderText("Choose replacement");
        target->setCurrentIndex(-1);
        form->addRow("Move apps and rules to", target);
        auto warning = new QLabel(
            "Recording connections from this channel will be disconnected. "
            "Its hotkeys and controller bindings will be cleared. Reassign Stream Deck actions in the host.");
        warning->setWordWrap(true);
        form->addRow(warning);
        auto confirm = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        confirm->button(QDialogButtonBox::Ok)->setEnabled(false);
        form->addRow(confirm);
        QObject::connect(target, &QComboBox::currentIndexChanged, &dialog,
                         [=](int row) { confirm->button(QDialogButtonBox::Ok)->setEnabled(row >= 0); });
        QObject::connect(confirm, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(confirm, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted)
            return;
        removed = bus.id;
        replacement = target->currentData().toString();
        layout.buses.removeAt(index);
        for (int i = 0; i < layout.rules.size(); ++i) {
            auto r = layout.rules[i].toObject();
            if (r["bus"] == removed) {
                r["bus"] = replacement;
                layout.rules[i] = r;
            }
        }
        note->setText("Apply to remove " + bus.name + " and transfer playback to " + target->currentText() +
                      ".");
        populate(index);
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    QObject::connect(apply, &QPushButton::clicked, &d, [&] {
        if (toJson(layout) == toJson(start)) {
            d.accept();
            return;
        }
        if (toJson(load()) != toJson(start)) {
            QMessageBox::warning(&d, "Layout changed", "Reopen Channels to review the latest layout.");
            return;
        }
        bool confirmA2 = false;
        auto confirm = [&](const QString &text) {
            return QMessageBox::warning(&d, "Screen sharing and A2", text, QMessageBox::Ok | QMessageBox::Cancel,
                                        QMessageBox::Cancel) == QMessageBox::Ok;
        };
        if (start.a2 && !layout.a2 &&
            !confirm("Fluxer will switch live shares to its own audio selections. Apps excluded from A2 "
                     "may become audible immediately. Mute A2 instead to silence the share.\n\n"
                     "Discord will use normal system audio for new shares. End any Discord share first."))
            return;
        if (!removed.isEmpty() && layout.a2) {
            const auto &from = start.buses[start.index(removed)];
            const auto &to = layout.buses[layout.index(replacement)];
            if ((!start.a2 || settings.routeMuted(from.send(2))) && !settings.routeMuted(to.send(2))) {
                if (!confirm("Moving playback from " + from.name + " to " + to.name +
                             " will add it to A2 Stream. Allow sharing this audio?"))
                    return;
                confirmA2 = true;
            }
        }
        auto request = toJson(layout);
        request["confirmA2"] = confirmA2;
        QStringList args{"layout-apply",
                         QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact))};
        if (!replacement.isEmpty())
            args.append(replacement);
        QProcess helper;
        helper.start(QCoreApplication::applicationDirPath() + "/audio-matrix-helper", args);
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool done = helper.waitForFinished(30000) && helper.exitStatus() == QProcess::NormalExit &&
                          !helper.exitCode();
        QApplication::restoreOverrideCursor();
        if (!done && toJson(load()) != toJson(layout)) {
            const auto reason = QString::fromUtf8(helper.readAllStandardError()).trimmed();
            QMessageBox::warning(&d, "Could not apply layout",
                                 reason.isEmpty() ? helper.errorString() : reason);
            return;
        }
        if (!removed.isEmpty())
            Controls::instance().forgetBindings("bus." + removed);
        d.accept();
    });
    populate(2);
    if (d.exec() != QDialog::Accepted)
        return;
    if (iconsChanged()) {
        for (const auto &icon : icons)
            if (icon.changed())
                display.setValue(icon.device + "/outputIcon", icon.picker->currentText());
        display.sync();
        if (display.status() != QSettings::NoError)
            QMessageBox::warning(parent, "Output icons", "Could not save output icons.");
    }
    if (toJson(layout) != toJson(start))
        mixer.reloadLayout(removed, replacement);
    else
        mixer.refreshOutputIcons();
}
