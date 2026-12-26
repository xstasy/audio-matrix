#include "controls.h"
#include "control_devices.h"
#include "control_shortcuts.h"

#include <QtWidgets>
#include <algorithm>

namespace {
QString dataHome() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/audio-matrix";
}

QString launcher() {
    // Never persist a transient AppImage mount path or register tests and build trees on login.
    const auto root = dataHome();
    const auto image = root + "/appimage/Audio-Matrix.AppImage";
    if (qEnvironmentVariableIsSet("APPIMAGE"))
        return QFileInfo(image).isExecutable() ? image : QString{};
    if (QCoreApplication::applicationFilePath() == root + "/panel")
        return root + "/panel";
    return {};
}

bool belongs(const QString &id, const QString &prefix) {
    return id == prefix || id.startsWith(prefix.endsWith('.') ? prefix : prefix + '.');
}

QString desktopQuote(QString path) {
    path.replace('%', "%%");
    for (auto c : QString("\\\"`$"))
        path.replace(c, QString("\\") + c);
    return '"' + path.replace("\\", "\\\\") + '"';
}
} // namespace

Controls &Controls::instance() {
    static auto *controller = new Controls;
    return *controller;
}

Controls::Controls()
    : QObject(qApp), config(QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Controls"),
      keys(new ControlShortcuts(*this)), devices(new ControlDevices(*this)) {
    reconcile.setSingleShot(true);
    connect(&reconcile, &QTimer::timeout, this, [this] {
        if (started) {
            keys->refresh();
            devices->refresh();
        }
    });
}

void Controls::addAction(QString id, QString label, std::function<void()> trigger,
                         std::function<bool()> checked, std::function<void()> release) {
    actions.insert(id, {label, std::move(trigger), std::move(checked), std::move(release)});
    if (started)
        reconcile.start(0);
}

void Controls::addValue(QString id, QString label, int minimum, int maximum, int units,
                        std::function<int()> read, std::function<void(int)> write) {
    Q_ASSERT(maximum > minimum && units > 0);
    actions.insert(id, {label, {}, {}, {}, minimum, maximum, units, std::move(read), std::move(write)});
    const auto kind = id.endsWith(".gain") ? QString("Volume") : QString("Adjust");
    addAction(id + ".down", label + " · " + kind + " −", [this, id] { step(id, -1); });
    addAction(id + ".up", label + " · " + kind + " +", [this, id] { step(id, 1); });
}

void Controls::remove(QString id) {
    if (actions.take(id).write) {
        actions.remove(id + ".down");
        actions.remove(id + ".up");
    }
    if (started)
        reconcile.start(0);
}

void Controls::resetActions() {
    actions.clear();
    if (started)
        reconcile.start(0);
}

bool Controls::hasBindings(QString prefix) const {
    for (const auto &key : config.allKeys()) {
        if (key.startsWith("keys/") && belongs(key.mid(5), prefix) && !config.value(key).toString().isEmpty())
            return true;
    }
    for (const auto &id : devices->assignedIds())
        if (belongs(id, prefix))
            return true;
    return false;
}

void Controls::forgetBindings(QString prefix) {
    QSet<QString> ids;
    for (const auto &key : config.allKeys())
        if (key.startsWith("keys/") && belongs(key.mid(5), prefix))
            ids.insert(key.mid(5));
    for (const auto &id : actions.keys() + devices->assignedIds())
        if (belongs(id, prefix))
            ids.insert(id);
    for (const auto &id : ids) {
        keys->forget(id);
        devices->forget(id);
    }
    config.sync();
}

bool Controls::dispatch(QString id) {
    // Copy before invoking. A layout edit can synchronously rebuild all registrations.
    const auto a = actions.value(id);
    if (!a.trigger || !a.enabled())
        return false;
    a.trigger();
    if (a.release)
        a.release();
    return true;
}

bool Controls::setValue(const QString &id, int value) {
    const auto a = actions.value(id);
    if (!a.write || !a.enabled())
        return false;
    a.write(std::clamp(value, a.min, a.max));
    return true;
}

bool Controls::step(const QString &id, int ticks) {
    const auto a = actions.value(id);
    return a.read && a.enabled() && setValue(id, a.read() + std::clamp(ticks, -127, 127) * a.step);
}

void Controls::start(QWidget *mainWindow) {
    if (started)
        return;
    started = true;
    connect(mainWindow, &QObject::destroyed, this, [this] { resetActions(); });
    keys->start();
    devices->start();
    if (!launcher().isEmpty() && config.value("startup", true).toBool()) {
        const auto error = setAutostart(true);
        if (!error.isEmpty())
            qWarning().noquote() << error;
    }
}

QString Controls::setAutostart(bool enabled) {
    const auto executable = launcher();
    if (executable.isEmpty())
        return "Install Audio Matrix before enabling login startup.";
    const auto directory =
        QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart";
    const auto path = directory + "/audio-matrix-controls.desktop";
    const QByteArray marker = "[Desktop Entry]\nX-Audio-Matrix-Controls=true\n";
    QFile old(path);
    if (QFileInfo(path).isSymLink() ||
        (old.exists() && (!old.open(QFile::ReadOnly) || old.read(marker.size()) != marker)))
        return "The existing login entry belongs to another installation. It was left unchanged.";
    if (enabled) {
        QByteArray contents = marker + "Type=Application\nName=Audio Matrix controls\nExec=";
        contents += desktopQuote(executable).toUtf8();
        if (executable.endsWith(".AppImage"))
            contents += " --appimage-extract-and-run";
        contents += " --background\nTerminal=false\n";
        if (old.isOpen() && marker + old.readAll() == contents)
            return {};
        QSaveFile file(path);
        if (!QDir().mkpath(directory) || !file.open(QFile::WriteOnly) ||
            file.write(contents) != contents.size() || !file.commit())
            return "Could not save the Audio Matrix login entry.";
    } else if (old.exists() && !old.remove()) {
        return "Could not remove the Audio Matrix login entry.";
    }
    config.setValue("startup", enabled);
    config.sync();
    return {};
}

void Controls::attach(QWidget *widget, QString id) {
    if (actions.contains(id)) {
        const auto guard = [button = QPointer<QWidget>(widget)] { return button && button->isEnabled(); };
        actions[id].available = guard;
        if (actions[id].write)
            for (auto suffix : {".up", ".down"})
                actions[id + suffix].available = guard;
    }
    attachMenu(widget, id);
}

void Controls::attachMenu(QWidget *widget, QString id) {
    if (!widget->property("controlId").isValid()) {
        widget->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(widget, &QWidget::customContextMenuRequested, widget, [this, widget](const QPoint &pos) {
            QMenu context(widget);
            menu(context, widget->property("controlId").toString());
            context.exec(widget->mapToGlobal(pos));
        });
    }
    widget->setProperty("controlId", id);
}

void Controls::editKey(QWidget *parent, const QString &id) {
    if (!actions.contains(id))
        return;
    QDialog dialog(parent);
    dialog.setWindowTitle("Assign shortcut");
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(actions.value(id).label));
    auto *editor = new QKeySequenceEdit(keys->shortcut(id));
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    editor->setMaximumSequenceLength(1);
#endif
    layout->addWidget(editor);
    auto *status = new QLabel;
    status->setWordWrap(true);
    status->setMinimumWidth(350);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto *save = buttons->button(QDialogButtonBox::Save);
    if (keys->gnome())
        save->setText("Save and test");
    layout->addWidget(buttons);
    auto update = [&] {
        const auto error = keys->conflict(id, editor->keySequence());
        save->setEnabled(error.isEmpty());
        status->setText(
            !error.isEmpty() ? error
            : keys->gnome()
                ? "No known conflict. GNOME cannot report every shortcut. You will be asked for a test press."
                : keys->backendName());
    };
    update();
    connect(editor, &QKeySequenceEdit::keySequenceChanged, &dialog, update);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const auto error = keys->assign(id, editor->keySequence(), &dialog);
        if (error.isEmpty())
            dialog.accept();
        else
            status->setText(error + " Choose another key.");
    });
    keys->editing = true;
    dialog.exec();
    keys->editing = false;
}

void Controls::addKeyMenu(QMenu &parent, const QString &id) {
    const auto action = actions.value(id);
    auto *menu = parent.addMenu(action.label + "   ·   " + keys->display(id));
    auto *window = parent.parentWidget();
    menu->addAction("Set or change shortcut…", [this, window, id] { editKey(window, id); });
    auto *clear = menu->addAction("Clear shortcut", [this, id, window] {
        const auto error = keys->assign(id, {}, window);
        if (!error.isEmpty())
            QMessageBox::warning(window, "Shortcut", error);
    });
    clear->setEnabled(!keys->shortcut(id).isEmpty());
    menu->addAction("MIDI Learn…", [this, id, window] { devices->learn(window, id); });
    for (const auto &name : devices->descriptions(id))
        menu->addAction(name)->setEnabled(false);
    if (!devices->descriptions(id).isEmpty())
        menu->addAction("Clear MIDI assignments", [this, id] { devices->forget(id); });
}

void Controls::menu(QMenu &menu, QString id) {
    if (!actions.contains(id))
        return;
    menu.addSection("Controls");
    if (actions.value(id).write) {
        addKeyMenu(menu, id + ".up");
        addKeyMenu(menu, id + ".down");
        auto *parent = menu.parentWidget();
        menu.addAction("MIDI Learn · fader or knob…", [this, parent, id] { devices->learn(parent, id); });
        for (const auto &name : devices->descriptions(id))
            menu.addAction(name)->setEnabled(false);
        if (!devices->descriptions(id).isEmpty())
            menu.addAction("Clear fader MIDI assignments", [this, id] { devices->forget(id); });
    } else {
        addKeyMenu(menu, id);
    }
    menu.addAction("All shortcuts and controllers…",
                   [this, parent = menu.parentWidget()] { settings(parent); });
}

void Controls::settings(QWidget *parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Shortcuts and controllers");
    dialog.resize(820, 545);
    auto *layout = new QVBoxLayout(&dialog);
    auto *login = new QCheckBox("Start controls in the background at login");
    login->setEnabled(!launcher().isEmpty());
    if (!login->isEnabled())
        login->setToolTip("Available from an installed panel or AppImage.");
    login->setChecked(login->isEnabled() && config.value("startup", true).toBool());
    connect(login, &QCheckBox::clicked, &dialog, [this, login](bool enabled) {
        const auto error = setAutostart(enabled);
        if (!error.isEmpty()) {
            login->setChecked(!enabled);
            QMessageBox::warning(login, "Login startup", error);
        }
    });
    layout->addWidget(login);
    auto *status = new QLabel;
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *search = new QLineEdit;
    search->setPlaceholderText("Find an action or device");
    layout->addWidget(search);
    auto *table = new QTreeWidget;
    table->setColumnCount(3);
    table->setHeaderLabels({"Action", "Shortcut", "MIDI"});
    table->setRootIsDecorated(false);
    table->setColumnWidth(0, 325);
    table->setColumnWidth(1, 190);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(table, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *assign = buttons->addButton("Set key…", QDialogButtonBox::ActionRole);
    auto *clear = buttons->addButton("Clear key", QDialogButtonBox::ActionRole);
    auto *learn = buttons->addButton("MIDI Learn…", QDialogButtonBox::ActionRole);
    auto *forget = buttons->addButton("Clear MIDI", QDialogButtonBox::ActionRole);
    auto *copy = buttons->addButton("Copy ID", QDialogButtonBox::ActionRole);
    copy->setToolTip("Copy this action ID for OpenDeck or StreamController.");
    layout->addWidget(buttons);
    auto selected = [&]() {
        const auto *item = table->currentItem();
        return item ? item->data(0, Qt::UserRole).toString() : QString{};
    };
    auto select = [&] {
        const auto id = selected();
        const auto a = actions.value(id);
        assign->setEnabled(bool(a.trigger));
        clear->setEnabled(a.trigger && !keys->shortcut(id).isEmpty());
        learn->setEnabled(!id.isEmpty());
        forget->setEnabled(!devices->descriptions(id).isEmpty());
        copy->setEnabled(!id.isEmpty());
    };
    auto refresh = [&] {
        status->setText(keys->backendName() + "   ·   " + devices->status());
        const auto previous = selected();
        table->clear();
        for (auto it = actions.cbegin(); it != actions.cend(); ++it) {
            const QStringList columns{it->label,
                                      it->trigger ? keys->display(it.key()) : QString("Fader or dial"),
                                      devices->descriptions(it.key()).join(", ")};
            if (!columns.join(" ").contains(search->text(), Qt::CaseInsensitive) &&
                !it.key().contains(search->text(), Qt::CaseInsensitive))
                continue;
            auto *item = new QTreeWidgetItem(table, columns);
            item->setData(0, Qt::UserRole, it.key());
            item->setToolTip(0, it.key());
            item->setToolTip(1, columns[1]);
            item->setToolTip(2, columns[2]);
            if (it.key() == previous)
                table->setCurrentItem(item);
        }
        if (!table->currentItem())
            table->setCurrentItem(table->topLevelItem(0));
        select();
    };
    connect(table, &QTreeWidget::currentItemChanged, &dialog, select);
    connect(search, &QLineEdit::textChanged, &dialog, refresh);
    connect(copy, &QPushButton::clicked, &dialog, [&] { QApplication::clipboard()->setText(selected()); });
    connect(assign, &QPushButton::clicked, &dialog, [&] {
        editKey(&dialog, selected());
        refresh();
    });
    connect(clear, &QPushButton::clicked, &dialog, [&] {
        const auto error = keys->assign(selected(), {}, &dialog);
        if (!error.isEmpty())
            QMessageBox::warning(&dialog, "Shortcut", error);
        refresh();
    });
    connect(learn, &QPushButton::clicked, &dialog, [&] {
        devices->learn(&dialog, selected());
        refresh();
    });
    connect(forget, &QPushButton::clicked, &dialog, [&] {
        devices->forget(selected());
        refresh();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
    QTimer external;
    connect(&external, &QTimer::timeout, &dialog, [&] {
        status->setText(keys->backendName() + "   ·   " + devices->status());
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            auto *item = table->topLevelItem(i);
            const auto id = item->data(0, Qt::UserRole).toString();
            if (actions.value(id).trigger) {
                item->setText(1, keys->display(id));
                item->setToolTip(1, item->text(1));
            }
        }
        select();
    });
    external.start(1000);
    refresh();
    dialog.exec();
}
