#include "mpris.h"
#include <QtDBus>
#include <utility>

namespace Viz {
namespace {
constexpr auto dbus = "org.freedesktop.DBus";
constexpr auto dbusPath = "/org/freedesktop/DBus";
constexpr auto prefix = "org.mpris.MediaPlayer2.";
constexpr auto path = "/org/mpris/MediaPlayer2";
constexpr auto root = "org.mpris.MediaPlayer2";
constexpr auto player = "org.mpris.MediaPlayer2.Player";
constexpr auto properties = "org.freedesktop.DBus.Properties";

QDBusMessage busRequest(const QString &method, const QString &name = {}) {
    auto message = QDBusMessage::createMethodCall(dbus, dbusPath, dbus, method);
    if (!name.isEmpty())
        message << name;
    return message;
}

// Each outstanding call belongs to its service or discovery session. Removing
// the owner cancels all its callbacks, including replies from replaced players.
template <typename T, typename Callback> void request(QObject *owner, const QDBusMessage &message, Callback done) {
    auto pending = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 2500), owner);
    QObject::connect(pending, &QDBusPendingCallWatcher::finished, owner, [pending, done] {
        pending->deleteLater();
        const QDBusPendingReply<T> reply = *pending;
        if (reply.isValid())
            done(reply.value());
    });
}
} // namespace

struct Mpris::Service : QObject {
    using QObject::QObject;
    Player info;
    QString owner;
    bool playing = false;
    bool update(const QVariantMap &updates);
    // Keep changes delivered between GetAll and its reply ahead of that snapshot.
    struct Snapshot {
        int generation = 0;
        QSet<QString> updated;
    } identity, playback;
    Snapshot &snapshot(const QString &interface) { return interface == root ? identity : playback; }
};

Mpris::Mpris(QObject *parent) : QObject(parent) {}

QList<Player> Mpris::players() const {
    QList<Player> result;
    for (const auto service : services)
        if (service->playing)
            result.append(service->info);
    return result;
}

void Mpris::setActive(bool active) {
    if (active == bool(session))
        return;
    auto bus = QDBusConnection::sessionBus();
    const auto ownership = SLOT(ownerChanged(QString, QString, QString));
    const auto slot = SLOT(propertiesChanged(QString, QVariantMap, QStringList, QDBusMessage));
    if (!active) {
        bus.disconnect(dbus, dbusPath, dbus, "NameOwnerChanged", this, ownership);
        bus.disconnect({}, path, properties, "PropertiesChanged", this, slot);
        services.clear();
        delete session;
        session = nullptr;
        emit changed();
        return;
    }
    if (!bus.isConnected())
        return;
    bus.connect({}, path, properties, "PropertiesChanged", this, slot);
    bus.connect(dbus, dbusPath, dbus, "NameOwnerChanged", this, ownership);
    session = new QObject(this);
    request<QStringList>(session, busRequest("ListNames"), [this](const QStringList &names) {
        for (const auto &name : names)
            if (name.startsWith(prefix) && !services.contains(name))
                add(name);
    });
}

void Mpris::ownerChanged(const QString &name, const QString &, const QString &owner) {
    if (!session || !name.startsWith(prefix))
        return;
    const auto previous = services.take(name);
    const bool removed = previous && previous->playing;
    delete previous;
    if (!owner.isEmpty())
        add(name, owner);
    if (removed)
        emit changed();
}

void Mpris::add(const QString &name, const QString &owner) {
    auto service = new Service(session);
    services.insert(name, service);
    service->info.service = name;
    if (!owner.isEmpty())
        watch(service, owner);
    else
        request<QString>(service, busRequest("GetNameOwner", name),
                         [this, service](const QString &id) { watch(service, id); });
}

void Mpris::watch(Service *service, const QString &owner) {
    service->owner = owner;
    request<uint>(service, busRequest("GetConnectionUnixProcessID", owner), [this, service](uint pid) {
        service->info.pid = pid;
        if (service->playing)
            emit changed();
    });
    read(service, root);
    read(service, player);
}

void Mpris::read(Service *service, const QString &interface) {
    auto message = QDBusMessage::createMethodCall(service->owner, path, properties, "GetAll");
    message << interface;
    auto &snapshot = service->snapshot(interface);
    snapshot.updated.clear();
    const auto generation = ++snapshot.generation;
    request<QVariantMap>(service, message, [this, service, interface, generation](QVariantMap reply) {
        const auto &snapshot = service->snapshot(interface);
        if (snapshot.generation != generation)
            return;
        for (const auto &key : snapshot.updated)
            reply.remove(key);
        if (service->update(reply))
            emit changed();
    });
}

void Mpris::propertiesChanged(const QString &interface, const QVariantMap &updates, const QStringList &invalidated,
                              const QDBusMessage &message) {
    if (interface != root && interface != player)
        return;
    const QStringList keys =
        interface == root ? QStringList{"Identity", "DesktopEntry"} : QStringList{"PlaybackStatus", "Metadata"};
    bool notify = false;
    for (auto service : std::as_const(services)) {
        if (service->owner != message.service())
            continue;
        QVariantMap values;
        bool refresh = false;
        for (const auto &key : keys) {
            if (invalidated.contains(key)) {
                refresh = true;
                values.insert(key, {});
            } else if (updates.contains(key)) {
                service->snapshot(interface).updated.insert(key);
                values.insert(key, updates.value(key));
            }
        }
        if (refresh)
            read(service, interface);
        notify |= service->update(values);
    }
    if (notify)
        emit changed();
}

bool Mpris::Service::update(const QVariantMap &updates) {
    const bool wasPlaying = playing;
    if (updates.contains("Identity"))
        info.identity = updates.value("Identity").toString();
    if (updates.contains("DesktopEntry"))
        info.desktopEntry = updates.value("DesktopEntry").toString();
    if (updates.contains("PlaybackStatus"))
        playing = updates.value("PlaybackStatus").toString() == "Playing";
    if (updates.contains("Metadata")) {
        const auto metadata = qdbus_cast<QVariantMap>(updates.value("Metadata"));
        info.title = metadata.value("xesam:title").toString();
        info.artist = qdbus_cast<QStringList>(metadata.value("xesam:artist")).join(", ");
        info.artUrl = metadata.value("mpris:artUrl").toUrl();
    }
    return !updates.isEmpty() && (playing || wasPlaying);
}
} // namespace Viz
