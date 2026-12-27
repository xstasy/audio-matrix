#include <gio/gio.h>
#include <xkbcommon/xkbcommon.h>

#include "control_shortcuts.h"
#include <QtDBus>
#include <QtWidgets>
#include <utility>

namespace PlasmaWire {
// KGlobalAccel marshals a key sequence as a structure containing up to
// four combined Qt key codes. Audio Matrix assigns one combination at a time.
struct Key {
    QList<int> combinations;
};
using Keys = QList<Key>;

QDBusArgument &operator<<(QDBusArgument &dbus, const Key &key) {
    dbus.beginStructure();
    dbus << key.combinations;
    dbus.endStructure();
    return dbus;
}
const QDBusArgument &operator>>(const QDBusArgument &dbus, Key &key) {
    dbus.beginStructure();
    dbus >> key.combinations;
    dbus.endStructure();
    return dbus;
}

struct ExactMatch {};
QDBusArgument &operator<<(QDBusArgument &dbus, ExactMatch) {
    dbus.beginStructure();
    dbus << 0;
    dbus.endStructure();
    return dbus;
}
const QDBusArgument &operator>>(const QDBusArgument &dbus, ExactMatch &) {
    int match;
    dbus.beginStructure();
    dbus >> match;
    dbus.endStructure();
    return dbus;
}
}
Q_DECLARE_METATYPE(PlasmaWire::Key)
Q_DECLARE_METATYPE(PlasmaWire::ExactMatch)

namespace {
constexpr auto busName = "io.github.xstasy.AudioMatrix";
constexpr auto desktop = "org.freedesktop.portal.Desktop";
constexpr auto portal = "org.freedesktop.portal.GlobalShortcuts";
constexpr auto path = "/org/freedesktop/portal/desktop";
constexpr auto mediaKeys = "org.gnome.settings-daemon.plugins.media-keys";
constexpr auto customSchema = "org.gnome.settings-daemon.plugins.media-keys.custom-keybinding";
constexpr auto customList = "custom-keybindings";
constexpr auto kdeService = "org.kde.kglobalaccel";
constexpr auto kdePath = "/kglobalaccel";
constexpr auto kdeInterface = "org.kde.KGlobalAccel";
constexpr auto kdeComponentInterface = "org.kde.kglobalaccel.Component";
constexpr auto kdeId = "audio-matrix";
// Flags from KGlobalAccel's D-Bus interface.
constexpr uint kdePresent = 2, kdeNoAutoload = 4, kdeDefault = 8;

QDBusMessage kdeRequest(const QString &method, const QVariantList &args) {
    auto request = QDBusMessage::createMethodCall(kdeService, kdePath, kdeInterface, method);
    request.setAutoStartService(false);
    request.setArguments(args);
    return request;
}

QDBusMessage kdeCall(const QDBusConnection &bus, const QString &method, const QVariantList &args) {
    return bus.call(kdeRequest(method, args), QDBus::Block, 1500);
}

PlasmaWire::Key kdeKey(const QKeySequence &sequence) {
    PlasmaWire::Key key;
    for (uint i = 0; i < 4; ++i)
        key.combinations.append(i < sequence.count() ? sequence[i].toCombined() : 0);
    return key;
}

QKeySequence kdeSequence(const PlasmaWire::Keys &keys) {
    if (keys.isEmpty())
        return {};
    const auto &codes = keys.front().combinations;
    return QKeySequence(codes.value(0), codes.value(1), codes.value(2), codes.value(3));
}

QKeySequence defaultKey(const QString &id, bool gnome) {
    if (id == (gnome ? "next-channel" : "select-channel"))
        return Qt::Key_F22;
    if (id == "lower-channel-gain")
        return Qt::Key_F23;
    if (id == "raise-channel-gain")
        return Qt::Key_F24;
    return {};
}

// Use typed GSettings values. Never parse, rewrite or shell-expand another application's commands.
struct Settings {
    GSettingsSchema *schema = nullptr;
    GSettings *settings = nullptr;
    explicit Settings(const char *name, const QString &location = {}) {
        if (auto *source = g_settings_schema_source_get_default())
            schema = g_settings_schema_source_lookup(source, name, true);
        if (schema && (g_settings_schema_get_path(schema) || !location.isEmpty()))
            settings =
                g_settings_new_full(schema, nullptr, location.isEmpty() ? nullptr : qUtf8Printable(location));
    }
    ~Settings() {
        if (settings)
            g_object_unref(settings);
        if (schema)
            g_settings_schema_unref(schema);
    }
    QStringList values(const char *key) const {
        QStringList result;
        if (!settings || !g_settings_schema_has_key(schema, key))
            return result;
        auto *value = g_settings_get_value(settings, key);
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
            result << QString::fromUtf8(g_variant_get_string(value, nullptr));
        else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY)) {
            auto **strings = g_variant_get_strv(value, nullptr);
            for (int i = 0; strings[i]; ++i)
                result << QString::fromUtf8(strings[i]);
            g_free(strings);
        }
        g_variant_unref(value);
        return result;
    }
    bool put(const char *key, const QString &value) {
        return settings && g_settings_set_string(settings, key, qUtf8Printable(value));
    }
    bool setPaths(const QStringList &paths) {
        auto *builder = g_variant_builder_new(G_VARIANT_TYPE_STRING_ARRAY);
        for (const auto &entry : paths)
            g_variant_builder_add(builder, "s", qUtf8Printable(entry));
        const bool ok =
            settings && g_settings_set_value(settings, customList, g_variant_builder_end(builder));
        g_variant_builder_unref(builder);
        return ok;
    }
};

QString customPath(const QString &id) {
    return "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/audio-matrix-" +
           QString::fromLatin1(id.toUtf8().toHex()) + '/';
}

QString command(const QString &id) {
    return "gdbus call --session --dest io.github.xstasy.AudioMatrix --object-path /Controls "
           "--method io.github.xstasy.AudioMatrix.Trigger " +
           id;
}

QString gnomeConflict(const QString &id, const QKeySequence &seq) {
    auto conflicts = [&](const QStringList &values) {
        for (const auto &value : values)
            if (ControlShortcuts::gtkSequence(value) == seq)
                return true;
        return false;
    };
    for (auto schema : {mediaKeys, "org.gnome.desktop.wm.keybindings", "org.gnome.shell.keybindings",
                        "org.gnome.mutter.keybindings", "org.gnome.mutter.wayland.keybindings",
                        "org.gnome.shell.extensions.dash-to-dock"}) {
        Settings system(schema);
        if (!system.settings)
            continue;
        auto **keys = g_settings_schema_list_keys(system.schema);
        QString match;
        for (int i = 0; keys[i]; ++i) {
            if (conflicts(system.values(keys[i]))) {
                match = QString("Already used by %1 · %2.").arg(schema, keys[i]);
                break;
            }
        }
        g_strfreev(keys);
        if (!match.isEmpty())
            return match;
    }
    for (auto item : Settings(mediaKeys).values(customList)) {
        if (!item.startsWith('/') || !item.endsWith('/') || item.contains("//"))
            continue;
        Settings shortcut(customSchema, item);
        if (item == customPath(id) && shortcut.values("command").value(0) == command(id))
            continue;
        if (conflicts(shortcut.values("binding")))
            return "Already used by " + shortcut.values("name").value(0) + '.';
    }
    return {};
}

const QMap<int, QString> specialKeys = {{Qt::Key_Escape, "Escape"},
                                        {Qt::Key_Tab, "Tab"},
                                        {Qt::Key_Backspace, "BackSpace"},
                                        {Qt::Key_Return, "Return"},
                                        {Qt::Key_Enter, "KP_Enter"},
                                        {Qt::Key_Insert, "Insert"},
                                        {Qt::Key_Delete, "Delete"},
                                        {Qt::Key_Home, "Home"},
                                        {Qt::Key_End, "End"},
                                        {Qt::Key_Left, "Left"},
                                        {Qt::Key_Up, "Up"},
                                        {Qt::Key_Right, "Right"},
                                        {Qt::Key_Down, "Down"},
                                        {Qt::Key_PageUp, "Page_Up"},
                                        {Qt::Key_PageDown, "Page_Down"},
                                        {Qt::Key_Pause, "Pause"},
                                        {Qt::Key_VolumeMute, "XF86AudioMute"},
                                        {Qt::Key_VolumeUp, "XF86AudioRaiseVolume"},
                                        {Qt::Key_VolumeDown, "XF86AudioLowerVolume"},
                                        {Qt::Key_MicMute, "XF86AudioMicMute"},
                                        {Qt::Key_MediaPlay, "XF86AudioPlay"},
                                        {Qt::Key_MediaNext, "XF86AudioNext"},
                                        {Qt::Key_MediaPrevious, "XF86AudioPrev"},
                                        {Qt::Key_MediaStop, "XF86AudioStop"}};

using PortalList = QList<QPair<QString, QVariantMap>>;
} // namespace

QString ControlShortcuts::triggerName(const QKeySequence &key, bool gtk) {
    if (key.count() != 1)
        return {};
    const auto combination = key[0];
    const auto mods = combination.keyboardModifiers();
    QString prefix;
    if (mods & Qt::ControlModifier)
        prefix += gtk ? "<Control>" : "CTRL+";
    if (mods & Qt::ShiftModifier)
        prefix += gtk ? "<Shift>" : "SHIFT+";
    if (mods & Qt::AltModifier)
        prefix += gtk ? "<Alt>" : "ALT+";
    if (mods & Qt::MetaModifier)
        prefix += gtk ? "<Super>" : "LOGO+";
    const int code = combination.key();
    QString symbol = specialKeys.value(code);
    if (code >= Qt::Key_F1 && code <= Qt::Key_F35)
        symbol = "F" + QString::number(code - Qt::Key_F1 + 1);
    else if (code >= 32 && code <= 0xffff) {
        char name[80]{};
        if (xkb_keysym_get_name(xkb_utf32_to_keysym(QChar(code).toLower().unicode()), name, sizeof(name)) > 0)
            symbol = QString::fromLatin1(name);
    }
    if (mods & Qt::KeypadModifier && !symbol.startsWith("KP_")) {
        static const QMap<int, QString> pad{
            {'+', "Add"}, {'-', "Subtract"}, {'*', "Multiply"}, {'/', "Divide"}, {'.', "Decimal"}};
        symbol = "KP_" + pad.value(code, symbol);
    }
    return symbol.isEmpty() ||
                   xkb_keysym_from_name(qUtf8Printable(symbol), XKB_KEYSYM_NO_FLAGS) == XKB_KEY_NoSymbol
               ? QString{}
               : prefix + symbol;
}

QKeySequence ControlShortcuts::gtkSequence(QString text) {
    Qt::KeyboardModifiers mods{};
    while (text.startsWith('<') && text.contains('>')) {
        const auto mod = text.section('>', 0, 0).mid(1).toLower();
        if (mod == "control" || mod == "ctrl" || mod == "primary")
            mods |= Qt::ControlModifier;
        else if (mod == "alt" || mod == "mod1")
            mods |= Qt::AltModifier;
        else if (mod == "shift")
            mods |= Qt::ShiftModifier;
        else if (mod == "super" || mod == "meta" || mod == "mod4")
            mods |= Qt::MetaModifier;
        else
            return {};
        text.remove(0, text.indexOf('>') + 1);
    }
    const auto symbol = xkb_keysym_from_name(qUtf8Printable(text), XKB_KEYSYM_CASE_INSENSITIVE);
    if (!symbol)
        return {};
    int code = specialKeys.key(text, 0);
    if (text.startsWith("KP_"))
        mods |= Qt::KeypadModifier;
    if (symbol >= XKB_KEY_F1 && symbol <= XKB_KEY_F35)
        code = Qt::Key_F1 + symbol - XKB_KEY_F1;
    else if (!code)
        code = xkb_keysym_to_utf32(xkb_keysym_to_upper(symbol));
    return code ? QKeySequence(QKeyCombination(mods, Qt::Key(code))) : QKeySequence{};
}

// A portal session permits one BindShortcuts attempt. Keep the active session alive
// until the replacement returns its actual grants. Ignore stale request responses.
class PortalSession : public QObject {
    Q_OBJECT
  public:
    explicit PortalSession(ControlShortcuts *owner) : QObject(owner), keys(owner), bus(owner->dbus) {
        qDBusRegisterMetaType<QPair<QString, QVariantMap>>();
        qDBusRegisterMetaType<PortalList>();
        for (auto name : {"Activated", "Deactivated", "ShortcutsChanged"})
            bus.connect(desktop, path, portal, name, this, SLOT(signalReceived(QDBusMessage)));
    }
    ~PortalSession() override {
        if (!handle.isEmpty())
            bus.asyncCall(
                QDBusMessage::createMethodCall(desktop, handle, "org.freedesktop.portal.Session", "Close"));
    }
    PortalList wanted;
    QMap<QString, QString> grants;
    void begin() { request("CreateSession", {}, {{"session_handle_token", token()}}); }
  signals:
    void finished(bool ok);

  private:
    ControlShortcuts *keys;
    QDBusConnection bus;
    QString handle, pending;
    static QString token() { return "matrix" + QUuid::createUuid().toString(QUuid::Id128); }
    void request(QString method, QVariantList args, QVariantMap options = {}) {
        const auto name = token();
        options.insert("handle_token", name);
        args << options;
        pending = QString(path) + "/request/" + bus.baseService().mid(1).replace('.', '_') + '/' + name;
        bus.connect(desktop, pending, "org.freedesktop.portal.Request", "Response", this,
                    SLOT(response(uint, QVariantMap, QDBusMessage)));
        auto message = QDBusMessage::createMethodCall(desktop, path, portal, method);
        message.setArguments(args);
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, expected = pending] {
            watcher->deleteLater();
            if (pending == expected && watcher->isError())
                emit finished(false);
        });
    }
    void update(const QVariant &items) {
        grants.clear();
        const auto list = qdbus_cast<PortalList>(items);
        for (const auto &[id, data] : list) {
            const auto trigger = data.value("trigger_description").toString();
            if (!trigger.isEmpty())
                grants.insert(id, trigger);
        }
    }
  private slots:
    void response(uint code, QVariantMap result, QDBusMessage message) {
        if (message.path() != pending)
            return;
        pending.clear();
        if (code != 0) {
            emit finished(false);
        } else if (handle.isEmpty()) {
            handle = result.value("session_handle").toString();
            if (!handle.startsWith(QString(path) + "/session/")) {
                handle.clear();
                emit finished(false);
                return;
            }
            request("BindShortcuts",
                    {QVariant::fromValue(QDBusObjectPath(handle)), QVariant::fromValue(wanted), QString{}});
        } else {
            update(result.value("shortcuts"));
            emit finished(true);
        }
    }
    void signalReceived(QDBusMessage message) {
        const auto args = message.arguments();
        if (keys->session != this || args.size() < 2 || args[0].value<QDBusObjectPath>().path() != handle)
            return;
        if (message.member() == "ShortcutsChanged") {
            update(args[1]);
            keys->actual = grants;
        } else if (grants.contains(args[1].toString())) {
            keys->keyEvent(args[1].toString(), message.member() == "Activated");
        }
    }
};

ControlShortcuts::ControlShortcuts(Controls &controls) : QObject(&controls), c(controls) {}

ControlShortcuts::~ControlShortcuts() {
    for (const auto &action : std::as_const(kdeActions))
        dbus.asyncCall(kdeRequest("setInactive", {action}));
}

void ControlShortcuts::startKde() {
    qDBusRegisterMetaType<PlasmaWire::Key>();
    qDBusRegisterMetaType<PlasmaWire::Keys>();
    qDBusRegisterMetaType<PlasmaWire::ExactMatch>();
    backend = Kde;
    dbus.connect(kdeService, kdePath, kdeInterface, "yourShortcutsChanged",
                 this, SLOT(kdeBindingChanged(QDBusMessage)));
    auto *watcher = new QDBusServiceWatcher(kdeService, dbus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
                if (!kdeComponentPath.isEmpty()) {
                    for (auto signal : {"pressed", "released", "globalShortcutPressed", "globalShortcutReleased"})
                        dbus.disconnect(kdeService, kdeComponentPath, kdeComponentInterface, signal,
                                        this, SLOT(kdeKeyEvent(QDBusMessage)));
                }
                kdeComponentPath.clear();
                kdeModernSignals = false;
                kdeActions.clear();
                actual.clear();
                warnings.clear();
                initialized.clear();
                kdeOnline = !owner.isEmpty();
                if (kdeOnline)
                    refresh();
            });
    kdeOnline = dbus.interface()->isServiceRegistered(kdeService).value();
}

void ControlShortcuts::start() {
    qApp->installEventFilter(this);
    if (qApp->platformName() == "offscreen" || qApp->platformName() == "minimal") {
        refresh();
        return;
    }
    dbus = QDBusConnection::sessionBus();
    auto &bus = dbus;
    if (bus.isConnected()) {
        if (bus.interface()->isServiceRegistered(kdeService).value() ||
            qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE", Qt::CaseInsensitive))
            startKde();
        if (backend == Local) {
            auto method =
                QDBusMessage::createMethodCall(desktop, path, "org.freedesktop.DBus.Properties", "Get");
            method << QString(portal) << QString("version");
            const QDBusReply<QDBusVariant> reply = bus.call(method, QDBus::Block, 1500);
            if (reply.isValid() && reply.value().variant().toUInt() > 0) {
                backend = Portal;
            } else if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("GNOME", Qt::CaseInsensitive) &&
                       Settings(mediaKeys).settings && Settings(customSchema, customPath("probe")).settings &&
                       !QStandardPaths::findExecutable("gdbus").isEmpty() && bus.registerService(busName) &&
                       bus.registerObject("/Controls", this, QDBusConnection::ExportAllSlots)) {
                backend = Gnome;
            }
        }
    }
    refresh();
    if (gnome()) {
        // GNOME shortcut settings can be edited outside the mixer. Treat a
        // removed binding as an explicit clear instead of reinstalling it.
        connect(&checkDesktop, &QTimer::timeout, this, [this] {
            if (editing || !testId.isEmpty())
                return;
            const auto paths = Settings(mediaKeys).values(customList);
            for (const auto &id : actual.keys()) {
                const auto location = customPath(id);
                Settings entry(customSchema, location);
                if (!paths.contains(location) || entry.values("command").value(0) != command(id)) {
                    remember(id, {});
                    continue;
                }
                const auto current = gtkSequence(entry.values("binding").value(0));
                if (current != shortcut(id))
                    remember(id, current);
            }
        });
        checkDesktop.start(3000);
    }
}

QString ControlShortcuts::backendName() const {
    if (backend == Kde && kdeOnline)
        return "KDE Plasma · Global shortcuts";
    if (backend == Portal)
        return "Desktop portal · Check the granted shortcuts below";
    if (backend == Gnome)
        return "GNOME · No key releases. Assign Next channel and Voice Mic mute separately.";
    return "Focus only · Global shortcuts are unavailable on this desktop";
}

QKeySequence ControlShortcuts::shortcut(const QString &id) const {
    return QKeySequence::fromString(
        c.config.value("keys/" + id, defaultKey(id, gnome()).toString(QKeySequence::PortableText)).toString(),
        QKeySequence::PortableText);
}

void ControlShortcuts::remember(const QString &id, const QKeySequence &seq) {
    c.config.setValue("keys/" + id, seq.toString(QKeySequence::PortableText));
    if (seq.isEmpty())
        actual.remove(id);
    else
        actual.insert(id, seq.toString(QKeySequence::NativeText));
}

QString ControlShortcuts::display(const QString &id) const {
    if (warnings.contains(id))
        return warnings.value(id);
    if (actual.contains(id))
        return actual.value(id);
    const auto seq = shortcut(id);
    if (seq.isEmpty())
        return "Unassigned";
    return seq.toString(QKeySequence::NativeText) + " · Focus only";
}

void ControlShortcuts::refresh() {
    bool bind = false;
    // Rebuilds can retire an entire output. Release its desktop grabs, but
    // keep the requested bindings for the next time that output is enabled.
    const auto registered = initialized;
    for (const auto &id : registered) {
        if (c.actions.contains(id))
            continue;
        const auto saved = c.config.value("keys/" + id);
        forget(id);
        if (saved.isValid())
            c.config.setValue("keys/" + id, saved);
    }
    if (session) {
        for (const auto &id : session->grants.keys())
            if (!c.actions.contains(id))
                bind = true;
    }
    for (const auto &id : c.actions.keys()) {
        if (!c.actions.value(id).trigger)
            continue;
        if (initialized.contains(id))
            continue;
        initialized.insert(id);
        const auto seq = shortcut(id);
        if (seq.isEmpty())
            continue;
        QString error;
        if (backend == Kde)
            error = kdeBind(id, seq, true);
        else if (backend == Gnome)
            error = gnomeBind(id, seq, nullptr);
        else if (backend == Portal)
            bind = true;
        if (!error.isEmpty())
            warnings[id] = error + " · Focus only";
    }
    if (bind)
        portalBind({}, {}, nullptr);
}

void ControlShortcuts::forget(const QString &id) {
    if (kdeActions.remove(id))
        kdeCall(dbus, "unregister", {QString(kdeId), id});
    if (gnome() && actual.contains(id))
        gnomeBind(id, {}, nullptr);
    initialized.remove(id);
    c.config.remove("keys/" + id);
    actual.remove(id);
    warnings.remove(id);
}

QString ControlShortcuts::conflict(const QString &id, const QKeySequence &seq) const {
    if (seq.isEmpty())
        return {};
    if (seq.count() != 1)
        return "Use a single key combination.";
    for (auto it = c.actions.cbegin(); it != c.actions.cend(); ++it)
        if (it.key() != id && it->trigger &&
            (shortcut(it.key()) == seq ||
             QKeySequence::fromString(actual.value(it.key()), QKeySequence::NativeText) == seq))
            return "Already assigned to " + it->label + '.';
    if (backend == Portal || backend == Gnome) {
        if (triggerName(seq, gnome()).isEmpty())
            return "This key has no supported desktop name.";
        if (gnome() && c.actions.value(id).release)
            return "GNOME cannot report releases. Choose Next channel or Voice Mic mute.";
        if (gnome())
            return gnomeConflict(id, seq);
    }
    if (backend == Kde && kdeOnline)
        return kdeConflict(id, seq);
    return {};
}

QString ControlShortcuts::assign(const QString &id, QKeySequence seq, QWidget *parent) {
    if (!c.actions.value(id).trigger)
        return "This control is no longer available.";
    auto error = conflict(id, seq);
    if (!error.isEmpty())
        return error;
    switch (backend) {
    case Local:
        c.config.setValue("keys/" + id, seq.toString(QKeySequence::PortableText));
        break;
    case Kde:
        error = kdeBind(id, seq, false);
        break;
    case Gnome:
        error = gnomeBind(id, seq, parent);
        break;
    case Portal:
        error = portalBind(id, seq, parent);
        break;
    }
    if (error.isEmpty()) {
        warnings.remove(id);
        c.config.sync();
    }
    return error;
}

QString ControlShortcuts::kdeConflict(const QString &id, const QKeySequence &seq) const {
    const auto key = QVariant::fromValue(kdeKey(seq));
    const auto reply = kdeCall(dbus, "globalShortcutsByKey", {key, QVariant::fromValue(PlasmaWire::ExactMatch{})});
    if (reply.signature() != "a(ssssssaiai)")
        return "Could not check this shortcut in Plasma.";
    const auto owners = reply.arguments().constFirst().value<QDBusArgument>();
    owners.beginArray();
    const bool found = !owners.atEnd();
    while (!owners.atEnd()) {
        QString action, label, component, name, context, contextName;
        QList<int> keys, defaults;
        owners.beginStructure();
        owners >> action >> label >> component >> name >> context >> contextName >> keys >> defaults;
        owners.endStructure();
        if (component != kdeId || action != id)
            return "Already used by " + name + " · " + label + '.';
    }
    owners.endArray();
    if (!found) {
        const QDBusReply<bool> available = kdeCall(dbus, "globalShortcutAvailable", {key, QString(kdeId)});
        if (!available.isValid())
            return "Could not check this shortcut in Plasma.";
        if (!available.value())
            return "Plasma reports that this combination is unavailable.";
    }
    return {};
}

bool ControlShortcuts::watchKdeComponent() {
    if (!kdeComponentPath.isEmpty())
        return true;
    const QDBusReply<QDBusObjectPath> component = kdeCall(dbus, "getComponent", {QString(kdeId)});
    if (!component.isValid())
        return false;
    kdeComponentPath = component.value().path();
    for (auto signal : {"pressed", "released", "globalShortcutPressed", "globalShortcutReleased"})
        dbus.connect(kdeService, kdeComponentPath, kdeComponentInterface, signal,
                     this, SLOT(kdeKeyEvent(QDBusMessage)));
    return true;
}

QString ControlShortcuts::kdeBind(const QString &id, const QKeySequence &seq, bool startup) {
    if (!kdeOnline)
        return "Plasma shortcuts are unavailable.";
    const QStringList action{kdeId, id, "Audio Matrix", c.actions.value(id).label};
    const QDBusReply<PlasmaWire::Keys> previous = kdeCall(dbus, "shortcutKeys", {action});
    if (!previous.isValid())
        return "Could not read this shortcut from Plasma.";
    if (startup && previous.value().isEmpty()) {
        const auto collision = conflict(id, seq);
        if (!collision.isEmpty())
            return collision;
    }
    if (kdeCall(dbus, "doRegister", {action}).type() == QDBusMessage::ErrorMessage || !watchKdeComponent())
        return "Could not register this shortcut with Plasma.";
    if (startup) {
        const auto def = defaultKey(id, false);
        if (!def.isEmpty())
            kdeCall(dbus, "setShortcutKeys", {action, QVariant::fromValue(PlasmaWire::Keys{kdeKey(def)}), kdeDefault});
    }
    const auto requested = seq.isEmpty() ? PlasmaWire::Keys{} : PlasmaWire::Keys{kdeKey(seq)};
    const uint flags = kdePresent | (startup ? 0u : kdeNoAutoload);
    const QDBusReply<PlasmaWire::Keys> result =
        kdeCall(dbus, "setShortcutKeys", {action, QVariant::fromValue(requested), flags});
    if (!result.isValid() || (!startup && kdeSequence(result.value()) != seq)) {
        if (kdeActions.contains(id))
            kdeCall(dbus, "setShortcutKeys",
                    {action, QVariant::fromValue(previous.value()), kdePresent | kdeNoAutoload});
        else
            kdeCall(dbus, "setInactive", {action});
        return "Plasma did not grant this shortcut.";
    }
    kdeActions.insert(id, action);
    remember(id, kdeSequence(result.value()));
    return {};
}

void ControlShortcuts::kdeKeyEvent(const QDBusMessage &message) {
    const bool modern = message.member() == "pressed" || message.member() == "released";
    if (!modern && kdeModernSignals)
        return;
    const auto args = message.arguments();
    if (args.isEmpty() || (!modern && (args.size() < 2 || args[0].toString() != kdeId)))
        return;
    kdeModernSignals |= modern; // Newer versions emit both forms for one key press.
    const auto id = args[modern ? 0 : 1].toString();
    if (kdeActions.contains(id) && actual.contains(id))
        keyEvent(id, message.member() == "pressed" || message.member() == "globalShortcutPressed");
}

void ControlShortcuts::kdeBindingChanged(const QDBusMessage &message) {
    const auto args = message.arguments();
    if (args.size() != 2)
        return;
    const auto action = args[0].toStringList();
    if (action.size() != 4 || action[0] != kdeId || !kdeActions.contains(action[1]))
        return;
    remember(action[1], kdeSequence(qdbus_cast<PlasmaWire::Keys>(args[1])));
    warnings.remove(action[1]);
}

QString ControlShortcuts::portalBind(const QString &id, const QKeySequence &seq, QWidget *parent) {
    auto *candidate = new PortalSession(this);
    for (auto it = c.actions.cbegin(); it != c.actions.cend(); ++it) {
        const auto value = it.key() == id ? seq : shortcut(it.key());
        if (it->trigger && !value.isEmpty())
            candidate->wanted.append(
                {it.key(), {{"description", it->label}, {"preferred_trigger", triggerName(value, false)}}});
    }
    if (candidate->wanted.isEmpty()) {
        delete candidate;
        delete session;
        session = nullptr;
        actual.clear();
        if (!id.isEmpty())
            remember(id, {});
        return {};
    }
    // The first request is asynchronous so login never blocks the mixer.
    if (id.isEmpty()) {
        connect(candidate, &PortalSession::finished, this, [this, candidate, previous = session](bool ok) {
            for (const auto &key : actual.keys())
                if (c.actions.contains(key) && !candidate->grants.contains(key))
                    ok = false;
            if (!ok || session != previous) {
                candidate->deleteLater();
                return;
            }
            delete session;
            session = candidate;
            actual = session->grants;
        });
        candidate->begin();
        return {};
    }
    QProgressDialog waiting("Confirm shortcuts in desktop settings", "Cancel", 0, 0, parent);
    waiting.setWindowModality(Qt::WindowModal);
    waiting.setMinimumDuration(0);
    QEventLoop loop;
    bool accepted = false;
    connect(&waiting, &QProgressDialog::canceled, &loop, &QEventLoop::quit);
    connect(candidate, &PortalSession::finished, &loop, [&](bool ok) {
        accepted = ok;
        loop.quit();
    });
    QTimer::singleShot(90000, &loop, &QEventLoop::quit);
    candidate->begin();
    loop.exec();
    for (const auto &previous : actual.keys())
        if (previous != id && c.actions.contains(previous) && !candidate->grants.contains(previous))
            accepted = false;
    if (!accepted || (candidate->grants.contains(id) == seq.isEmpty())) {
        delete candidate;
        return "The desktop did not grant these shortcuts.";
    }
    delete session;
    session = candidate;
    remember(id, seq);
    actual = candidate->grants;
    return {};
}

QString ControlShortcuts::gnomeBind(const QString &id, const QKeySequence &seq, QWidget *parent) {
    if (!QRegularExpression("^[a-zA-Z0-9._-]+$").match(id).hasMatch())
        return "Unsupported shortcut ID.";
    const auto location = customPath(id);
    Settings list(mediaKeys), entry(customSchema, location);
    if (!list.settings || !entry.settings)
        return "GNOME custom shortcuts are unavailable.";
    const bool registered = list.values(customList).contains(location);
    const auto oldCommand = entry.values("command").value(0);
    const auto oldBinding = entry.values("binding").value(0);
    const auto oldName = entry.values("name").value(0);
    if ((registered || !oldCommand.isEmpty() || !oldBinding.isEmpty() || !oldName.isEmpty()) &&
        oldCommand != command(id))
        return "A custom shortcut already owns this entry.";
    if (!parent && registered && !seq.isEmpty()) {
        remember(id, gtkSequence(oldBinding));
        return {};
    }
    if (!parent && !registered && c.config.contains("keys/" + id) && c.config.value("gnome/" + id).toBool()) {
        remember(id, {});
        return {};
    }
    if (!seq.isEmpty()) {
        const auto error = conflict(id, seq);
        if (!error.isEmpty())
            return error;
    }
    auto change = [&](QString name, QString cmd, QString binding, bool present) {
        g_settings_delay(entry.settings);
        if (!entry.put("name", name) || !entry.put("command", cmd) || !entry.put("binding", binding)) {
            g_settings_revert(entry.settings);
            return false;
        }
        g_settings_apply(entry.settings);
        auto all = list.values(customList);
        if (present && !all.contains(location))
            all.append(location);
        if (!present)
            all.removeAll(location);
        if (all != list.values(customList) && !list.setPaths(all))
            return false;
        g_settings_sync();
        return list.values(customList).contains(location) == present &&
               entry.values("binding").value(0) == binding;
    };
    bool ok = seq.isEmpty() ? change({}, {}, {}, false)
                            : change("Audio Matrix · " + c.actions.value(id).label, command(id),
                                     triggerName(seq, true), true);
    if (ok && parent && !seq.isEmpty()) {
        QProgressDialog prompt("No known conflict. Press " + seq.toString() + " to test it in GNOME.",
                               "Cancel", 0, 20, parent);
        prompt.setWindowModality(Qt::WindowModal);
        prompt.setMinimumDuration(0);
        testId = id;
        testPassed = false;
        QEventLoop loop;
        QTimer timer;
        connect(&timer, &QTimer::timeout, &loop, [&] {
            if (testPassed || prompt.value() >= 19)
                loop.quit();
            else
                prompt.setValue(prompt.value() + 1);
        });
        connect(&prompt, &QProgressDialog::canceled, &loop, &QEventLoop::quit);
        timer.start(1000);
        prompt.setValue(0);
        loop.exec();
        testId.clear();
        ok = testPassed;
    }
    if (!ok) {
        if (entry.values("command").value(0) == command(id) || entry.values("command").value(0).isEmpty())
            change(oldName, oldCommand, oldBinding, registered);
        return "GNOME did not confirm this shortcut.";
    }
    remember(id, seq);
    c.config.setValue("gnome/" + id, !seq.isEmpty());
    return {};
}

bool ControlShortcuts::Trigger(QString id) {
    if (id == testId && !testId.isEmpty()) {
        testPassed = true;
        return true;
    }
    return gnome() && !editing && actual.contains(id) && c.dispatch(id);
}

void ControlShortcuts::keyEvent(const QString &id, bool pressed) {
    const auto action = c.actions.value(id);
    if (pressed && !editing && action.trigger && action.enabled())
        action.trigger();
    if (!pressed && action.release && action.enabled())
        action.release();
}

bool ControlShortcuts::eventFilter(QObject *, QEvent *event) {
    const auto type = event->type();
    if (type == QEvent::ApplicationDeactivate) {
        for (const auto &id : held)
            keyEvent(id, false);
        held.clear();
    }
    if (editing ||
        (type != QEvent::ShortcutOverride && type != QEvent::KeyPress && type != QEvent::KeyRelease))
        return false;
    const auto *key = static_cast<QKeyEvent *>(event);
    int code = key->key();
    if (code == Qt::Key_TouchpadOn && key->nativeScanCode() == 200)
        code = Qt::Key_F22;
    if (code == Qt::Key_TouchpadOff && key->nativeScanCode() == 201)
        code = Qt::Key_F23;
    if (type == QEvent::KeyRelease && held.contains(code)) {
        if (!key->isAutoRepeat())
            keyEvent(held.take(code), false);
        return true;
    }
    if (type == QEvent::KeyRelease)
        return false;
    const QKeySequence seq(QKeyCombination(key->modifiers(), Qt::Key(code)));
    for (auto it = c.actions.cbegin(); it != c.actions.cend(); ++it) {
        const auto id = it.key();
        if (!it->trigger || actual.contains(id) || shortcut(id) != seq)
            continue;
        event->accept();
        if (type == QEvent::KeyPress && !key->isAutoRepeat() && !held.contains(code)) {
            held.insert(code, id);
            keyEvent(id, true);
        }
        return true;
    }
    return false;
}
#include "control_shortcuts.moc"
