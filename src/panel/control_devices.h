#pragma once

#include "controls.h"
#include <QJsonObject>
#include <QLocalServer>
#include <QPointer>
#include <QElapsedTimer>
#include <optional>

typedef struct _snd_seq snd_seq_t;
class ControlDevices : public QObject {
    Q_OBJECT
  public:
    explicit ControlDevices(Controls &controls);
    ~ControlDevices();
    void start();
    void learn(QWidget *parent, const QString &id);
    QStringList descriptions(const QString &id) const;
    QStringList assignedIds() const;
    void forget(const QString &id);
    QString status() const;
    void refresh();
    static QString socketName();
  signals:
    void learned();

  private:
    friend class ControlTests;
    struct Binding {
        QString device, id;
        int type = 0, channel = 0, number = 0;
        enum Mode { Button, Pickup, Motor, Relative, Mackie } mode = Button;
        bool feedback = false;
        int previous = -1;
        bool caught = false, down = false;
        int lastValue = -1;
        qint64 lastOutput = -1;
        bool feedbackEcho(int value, qint64 now) const;
        QString lastLabel;
        int resolution() const;
        int normalized(const Controls::Action &a) const;
        bool matches(const Binding &other) const;
    };
    struct Port {
        int client, port;
        QString name;
        bool duplex;
    };
    Controls &c;
    QLocalServer server;
    QHash<QLocalSocket *, QString> subscribers;
    QHash<QLocalSocket *, QByteArray> delivered;
    QTimer update, scan;
    QTimer hotplug;
    QElapsedTimer clock;
    snd_seq_t *seq = nullptr;
    int local = -1;
    QList<Port> ports;
    QList<Binding> bindings;
    QString learnId;
    std::optional<Binding> candidate;
    QString error;
    void scanPorts();
    void receive();
    void save();
    void respond(QLocalSocket *client, const QJsonObject &request);
    void sendState(QLocalSocket *client, const QString &id);
    QJsonObject state(const QString &id) const;
    void incoming(const Binding &key, int value);
    void feedback(Binding &binding, const Port &port);
    void resetDevice(const QString &name);
};
