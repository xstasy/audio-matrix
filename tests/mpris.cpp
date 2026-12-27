#include "mpris.h"
#include <QtDBus>
#include <QTest>
#include <QSignalSpy>

namespace {
constexpr auto path = "/org/mpris/MediaPlayer2";
constexpr auto player = "org.mpris.MediaPlayer2.Player";
constexpr auto properties = "org.freedesktop.DBus.Properties";

class FakePlayer : public QDBusVirtualObject {
  public:
    QDBusConnection bus;
    QString service;
    QVariantMap state{{"PlaybackStatus", "Playing"},
                      {"Metadata", QVariantMap{{"xesam:title", "First song"},
                                               {"xesam:artist", QStringList{"A", "B"}},
                                               {"mpris:artUrl", "file:///cover.jpg"}}}};
    bool delay = false;
    QDBusMessage held;
    int reads = 0;

    explicit FakePlayer(const QString &name)
        : bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, name)),
          service("org.mpris.MediaPlayer2." + name) {}

    bool start() { return bus.registerVirtualObject(path, this) && bus.registerService(service); }

    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override {
        if (message.interface() != properties || message.member() != "GetAll")
            return false;
        if (message.arguments().value(0).toString() != player)
            return connection.send(
                message.createReply(QVariantMap{{"Identity", "Test player"}, {"DesktopEntry", "test"}}));
        ++reads;
        if (!delay)
            return connection.send(message.createReply(state));
        message.setDelayedReply(true);
        held = message.createReply(state);
        return true;
    }

    bool send(const QVariantMap &updates, const QStringList &invalidated = {}) {
        for (auto it = updates.cbegin(); it != updates.cend(); ++it)
            state.insert(it.key(), it.value());
        auto message = QDBusMessage::createSignal(path, properties, "PropertiesChanged");
        message << QString(player) << updates << invalidated;
        return bus.send(message);
    }
};
} // namespace

class MprisTests : public QObject {
    Q_OBJECT
  private slots:
    void monitor() {
        FakePlayer first("TestFirst"), second("TestSecond");
        QVERIFY(first.start());
        Viz::Mpris monitor;
        QSignalSpy spy(&monitor, &Viz::Mpris::changed);
        QVERIFY(monitor.players().isEmpty());
        monitor.setActive(true);
        QTRY_VERIFY(monitor.players().size() == 1 && monitor.players().first().pid &&
                    !monitor.players().first().identity.isEmpty());
        const auto playing = monitor.players().first();
        QCOMPARE(playing.service, first.service);
        QCOMPARE(playing.identity, "Test player");
        QCOMPARE(playing.desktopEntry, "test");
        QCOMPARE(playing.title, "First song");
        QCOMPARE(playing.artist, "A, B");
        QCOMPARE(playing.artUrl, QUrl("file:///cover.jpg"));
        QCOMPARE(playing.pid, QCoreApplication::applicationPid());
        QVERIFY(!spy.isEmpty());

        second.delay = true;
        QVERIFY(second.start());
        QTRY_COMPARE(second.reads, 1);
        QVERIFY(second.send({{"PlaybackStatus", "Paused"}}));
        QVERIFY(second.bus.send(second.held));
        QVERIFY(first.send({{"Metadata", QVariantMap{{"xesam:title", "Next"}}}}));
        QTRY_COMPARE(monitor.players().first().title, "Next");
        QCOMPARE(monitor.players().size(), 1);
        QVERIFY(monitor.players().first().artist.isEmpty());
        QVERIFY(monitor.players().first().artUrl.isEmpty());
        QVERIFY(second.send({{"PlaybackStatus", "Playing"}}));
        QTRY_COMPARE(monitor.players().size(), 2);
        QCOMPARE(monitor.players().last().title, "First song");

        first.state.insert("Metadata", QVariantMap{{"xesam:title", "Refreshed"}});
        QVERIFY(first.send({}, {"Metadata"}));
        QTRY_COMPARE(monitor.players().first().title, "Refreshed");
        QCOMPARE(first.reads, 2);
        QVERIFY(first.send({{"PlaybackStatus", "Stopped"}}));
        QTRY_COMPARE(monitor.players().size(), 1);
        QCOMPARE(monitor.players().first().service, second.service);
        QVERIFY(second.bus.unregisterService(second.service));
        QTRY_VERIFY(monitor.players().isEmpty());

        QVERIFY(first.send({{"PlaybackStatus", "Playing"}}));
        QTRY_COMPARE(monitor.players().size(), 1);
        monitor.setActive(false);
        QVERIFY(monitor.players().isEmpty());
        first.delay = true;
        monitor.setActive(true);
        QTRY_COMPARE(first.reads, 3);
        monitor.setActive(false);
        QVERIFY(first.bus.send(first.held));
        first.delay = false;
        first.state.insert("PlaybackStatus", "Paused");
        monitor.setActive(true);
        QTRY_COMPARE(first.reads, 4);
        QVERIFY(monitor.players().isEmpty());
        QVERIFY(first.send({{"PlaybackStatus", "Playing"}}));
        QTRY_COMPARE(monitor.players().size(), 1);
        monitor.setActive(false);
    }
};

QTEST_GUILESS_MAIN(MprisTests)
#include "mpris.moc"
