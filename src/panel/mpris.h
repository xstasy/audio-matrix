#pragma once

#include <QMap>
#include <QObject>
#include <QUrl>
#include <QVariantMap>

class QDBusMessage;

namespace Viz {
struct Player {
    QString service, identity, desktopEntry, artist, title;
    QUrl artUrl;
    qint64 pid = 0;
};

class Mpris final : public QObject {
    Q_OBJECT
  public:
    explicit Mpris(QObject *parent = nullptr);
    void setActive(bool active);
    QList<Player> players() const;

  signals:
    void changed();

  private slots:
    void ownerChanged(const QString &name, const QString &oldOwner, const QString &owner);
    void propertiesChanged(const QString &interface, const QVariantMap &updates, const QStringList &invalidated,
                           const QDBusMessage &message);

  private:
    struct Service;
    QObject *session = nullptr;
    QMap<QString, Service *> services;
    void add(const QString &name, const QString &owner = {});
    void watch(Service *service, const QString &owner);
    void read(Service *service, const QString &interface);
};
} // namespace Viz
