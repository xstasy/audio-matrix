#include <gio/gio.h>
#include "../src/panel/control_devices.h"
#include "../src/panel/control_shortcuts.h"

#include <alsa/asoundlib.h>
#include <QLocalSocket>
#include <QMenu>
#include <QTest>
#include <QTemporaryDir>
#include <QApplication>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QtDBus>

using Grants = QList<QPair<QString, QVariantMap>>;
class MockPortal : public QDBusVirtualObject {
  public:
    bool deny = false;
    QString session;

    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &bus) override {
        const auto method = message.member();
        if (method != "CreateSession" && method != "BindShortcuts")
            return false;
        const auto args = message.arguments();
        const auto options = qdbus_cast<QVariantMap>(args.last());
        const auto app = message.service().mid(1).replace('.', '_') + '/';
        const auto path = QString("/org/freedesktop/portal/desktop/request/") + app +
                          options.value("handle_token").toString();
        bus.send(message.createReply(QVariant::fromValue(QDBusObjectPath(path))));
        QVariantMap result;
        if (method == "CreateSession") {
            session = QString("/org/freedesktop/portal/desktop/session/") + app +
                      options.value("session_handle_token").toString();
            result.insert("session_handle", session);
        } else {
            Grants bound;
            for (const auto &binding : qdbus_cast<Grants>(args.at(1)))
                bound.append({binding.first, {{"trigger_description", "Ctrl+Shift+G"}}});
            result.insert("shortcuts", QVariant::fromValue(bound));
        }
        auto reply = QDBusMessage::createSignal(path, "org.freedesktop.portal.Request", "Response");
        reply << uint(deny && method == "BindShortcuts") << result;
        return bus.send(reply);
    }
};

struct TestBus : QProcess {
    ~TestBus() override {
        QDBusConnection::disconnectFromBus("mock-service");
        QDBusConnection::disconnectFromBus("mock-app");
        terminate();
        waitForFinished(1000);
    }
};

class ControlTests : public QObject {
    Q_OBJECT
    using Binding = ControlDevices::Binding;
    QTemporaryDir temp;
  private slots:
    void initTestCase() {
        QVERIFY(temp.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
        qunsetenv("APPIMAGE");
        qputenv("HOME", temp.path().toUtf8());
        qputenv("XDG_CONFIG_HOME", temp.path().toUtf8());
        qputenv("XDG_DATA_HOME", temp.path().toUtf8());
        qputenv("XDG_RUNTIME_DIR", temp.path().toUtf8());
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=" + temp.path().toUtf8() + "/no-session");
        qputenv("GSETTINGS_BACKEND", "memory");
        QVERIFY(ControlDevices::socketName().startsWith(temp.path() + '/'));
        QVERIFY(qApp->platformName() == "offscreen");
    }

    void sourceLogin() {
        // Exercise the actual applicationFilePath() check in both locations.
        const auto executable = QCoreApplication::applicationFilePath();
        if (!executable.endsWith("/panel")) {
            const auto root = temp.filePath("Test data/audio-matrix");
            QVERIFY(QDir().mkpath(root + "/build"));
            for (const auto &path : {root + "/build/panel", root + "/panel"}) {
                QVERIFY(QFile::copy(executable, path));
                QProcess child;
                child.setProcessChannelMode(QProcess::MergedChannels);
                child.start(path, {"sourceLogin"});
                QVERIFY(child.waitForFinished(5000));
                QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                         child.readAll().constData());
            }
            return;
        }
        QDir data(QCoreApplication::applicationDirPath());
        const bool build = data.dirName() == "build";
        if (build)
            QVERIFY(data.cdUp());
        QCOMPARE(data.dirName(), "audio-matrix");
        QVERIFY(data.cdUp());
        qputenv("XDG_DATA_HOME", data.path().toUtf8());
        QWidget window;
        QFile entry(temp.filePath("autostart/audio-matrix-controls.desktop"));
        {
            Controls c;
            QVERIFY(!c.config.contains("startup"));
            c.start(&window);
            if (build) {
                QVERIFY(!entry.exists());
                QVERIFY(!c.setAutostart(true).isEmpty());
                QVERIFY(!entry.exists());
                return;
            }
            QVERIFY(entry.open(QFile::ReadOnly));
            QVERIFY(entry.readAll().contains("\nExec=\"" + executable.toUtf8() + "\" --background\n"));
            entry.close();
            QVERIFY(c.setAutostart(false).isEmpty());
            QVERIFY(!entry.exists());
        }
        Controls restarted;
        restarted.start(&window);
        QVERIFY(!restarted.config.value("startup", true).toBool());
        QVERIFY(!entry.exists());
    }

    void appRunLogin() {
        // Run the shipped launcher with harmless stand-ins. Calling the setup
        // helper even once would leave a marker, including on an error path.
        const auto wrapper = temp.filePath("Fake AppDir/AppRun");
        const auto bin = temp.filePath("Fake AppDir/usr/bin/");
        const auto install = temp.filePath("audio-matrix/appimage/");
        QVERIFY(QDir().mkpath(bin));
        QVERIFY(QDir().mkpath(install));
        QVERIFY(QFile::copy(QFINDTESTDATA("../tools/appimage/AppRun"), wrapper));
        auto stub = [](const QString &path, const QByteArray &script) {
            QFile file(path);
            return file.open(QFile::WriteOnly) && file.write(script) == script.size() &&
                   file.setPermissions(QFile::ReadOwner | QFile::ExeOwner);
        };
        QVERIFY(stub(bin + "audio-matrix-helper", "#!/bin/sh\n: >\"$HOME/helper-called\"\nexit 1\n"));
        QVERIFY(stub(bin + "panel", "#!/bin/sh\nprintf '%s\\n' \"$AUDIO_MATRIX_CONFIG\" \"$@\"\n"));
        QProcessEnvironment env;
        env.insert("HOME", temp.path());
        env.insert("PATH", "/usr/bin:/bin");
        env.insert("XDG_DATA_HOME", temp.path());
        env.insert("APPIMAGE", install + "Audio-Matrix.AppImage");
        QFile config(install + "matrix.conf");
        QVERIFY(config.open(QFile::WriteOnly));
        config.close();
        const auto custom = temp.filePath("custom path.conf");
        QVERIFY(config.copy(custom));
        for (const auto &path : {config.fileName(), custom, QString{}}) {
            if (path == custom)
                env.insert("AUDIO_MATRIX_CONFIG", path);
            if (path.isEmpty()) {
                env.remove("AUDIO_MATRIX_CONFIG");
                QVERIFY(config.remove());
            }
            for (const QStringList &args :
                 {QStringList{"--background"}, QStringList{"--action", "mic.mute"}}) {
                QProcess launch;
                launch.setProcessEnvironment(env);
                launch.start(wrapper, args);
                QVERIFY(launch.waitForFinished(3000));
                QVERIFY(!QFileInfo::exists(temp.filePath("helper-called")));
                QCOMPARE(launch.exitStatus(), QProcess::NormalExit);
                QCOMPARE(launch.exitCode(), path.isEmpty() ? 1 : 0);
                const auto expected = path.isEmpty() ? QString{} : path + '\n' + args.join('\n') + '\n';
                QCOMPARE(launch.readAllStandardOutput(), expected.toUtf8());
            }
        }
    }

    void login() {
        Controls c;
        c.config.clear();
        const auto root = temp.filePath("audio-matrix/appimage");
        const auto entry = temp.filePath("autostart/audio-matrix-controls.desktop");
        QVERIFY(QDir().mkpath(root));
        QFile image(root + "/Audio-Matrix.AppImage");
        QVERIFY(image.open(QFile::WriteOnly));
        image.close();
        QVERIFY(image.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        qputenv("APPIMAGE", image.fileName().toUtf8());
        QVERIFY(c.setAutostart(true).isEmpty());
        QFile desktop(entry);
        QVERIFY(desktop.open(QFile::ReadOnly));
        const auto data = desktop.readAll();
        QVERIFY(data.contains(image.fileName().toUtf8()));
        QVERIFY(data.contains("--appimage-extract-and-run --background"));
        desktop.close();
        QVERIFY(c.setAutostart(false).isEmpty());
        QVERIFY(!desktop.exists());
        QVERIFY(!c.config.value("startup", true).toBool());
        QVERIFY(desktop.open(QFile::WriteOnly));
        desktop.write("[Desktop Entry]\nName=External\n");
        desktop.close();
        QVERIFY(!c.setAutostart(true).isEmpty());
        QVERIFY(!c.setAutostart(false).isEmpty());
        QVERIFY(desktop.exists());
        qunsetenv("APPIMAGE");
    }

    void actionIdentity() {
        Controls c;
        c.config.clear();
        int game = -60, chat = -10, writes = 0;
        auto setup = [&](const QString &label) {
            c.addValue(
                "bus.game.gain", label, -600, 0, 10, [&] { return game; },
                [&](int n) {
                    game = n;
                    ++writes;
                });
            c.addValue("bus.chat.gain", "Chat", -600, 0, 10, [&] { return chat; }, [&](int n) { chat = n; });
        };
        setup("Game");
        const QString down = "bus.game.gain.down";
        const auto key = QKeySequence("Ctrl+F5");
        QVERIFY(c.keys->assign(down, key, nullptr).isEmpty());
        QVERIFY(c.hasBindings("bus.game"));
        QVERIFY(!c.hasBindings("bus.gam"));
        QVERIFY(c.keys->assign("bus.chat.gain.up", QKeySequence("F6"), nullptr).isEmpty());
        QVERIFY(!c.keys->assign("bus.chat.gain.up", key, nullptr).isEmpty());
        QCOMPARE(c.keys->shortcut("bus.chat.gain.up"), QKeySequence("F6"));
        QVERIFY(c.dispatch(down));
        QCOMPARE(game, -70);
        QCOMPARE(chat, -10);
        QCOMPARE(writes, 1);
        QWidget fader;
        c.attach(&fader, "bus.game.gain");
        fader.setDisabled(true);
        QVERIFY(!c.dispatch(down));
        QVERIFY(!c.devices->state("bus.game.gain").value("available").toBool());
        fader.setEnabled(true);
        QMenu menu;
        c.menu(menu, "bus.game.gain");
        QCOMPARE(menu.actions().count(), 5);
        QVERIFY(menu.actions().at(1)->text().contains("Volume +"));
        QVERIFY(menu.actions().at(2)->text().contains("Volume −"));
        QVERIFY(c.step("bus.game.gain", 25));
        QCOMPARE(game, 0);
        c.resetActions();
        QVERIFY(!c.dispatch(down));
        setup("Renamed");
        QCOMPARE(c.keys->shortcut(down), key);
        QCOMPARE(c.devices->state("bus.game.gain").value("label").toString(), "Renamed");
        c.forgetBindings("bus.game");
        QVERIFY(!c.hasBindings("bus.game"));
        QVERIFY(c.hasBindings("bus.chat"));
        c.remove("bus.game.gain");
        QVERIFY(!c.dispatch(down));
        QVERIFY(!c.devices->state("bus.game.gain").value("available").toBool());
    }

    void keys() {
        for (auto text : {"Ctrl+Shift+F22", "Meta+Alt+A", "F24", "Ctrl+Left", "Alt+Space", "Shift+1"}) {
            const QKeySequence seq(text);
            const auto name = ControlShortcuts::triggerName(seq, true);
            QCOMPARE(ControlShortcuts::gtkSequence(name), seq);
        }
        QCOMPARE(ControlShortcuts::triggerName(QKeySequence("Ctrl+Meta+P"), false), "CTRL+LOGO+p");
        QCOMPARE(ControlShortcuts::gtkSequence("<Primary><Super>p"), QKeySequence("Ctrl+Meta+P"));

        Controls c;
        c.config.clear();
        QWidget w;
        int pressed = 0, released = 0, selected = 0;
        c.addAction("select-channel", "Next", [&] { ++pressed; }, {}, [&] { ++released; });
        c.addAction("lower-channel-gain", "Lower", [&] { --selected; });
        c.addAction("raise-channel-gain", "Raise", [&] { ++selected; });
        c.keys->start();
        QVERIFY(c.keys->display("select-channel").contains("Focus only"));
        QTest::keyClick(&w, Qt::Key_F22);
        QCOMPARE(pressed, 1);
        QCOMPARE(released, 1);
        QTest::keyClick(&w, Qt::Key_F23);
        QCOMPARE(selected, -1);
        QTest::keyClick(&w, Qt::Key_F24);
        QCOMPARE(selected, 0);
        QVERIFY(c.keys->assign("lower-channel-gain", {}, &w).isEmpty());
        QTest::keyClick(&w, Qt::Key_F23);
        QCOMPARE(selected, 0);
        c.keys->backend = ControlShortcuts::Gnome;
        QCOMPARE(c.keys->shortcut("next-channel"), QKeySequence("F22"));
        QVERIFY(!c.keys->conflict("select-channel", QKeySequence("F5")).isEmpty());
    }

    void gnomeCustomBindings() {
        const QString compiler = QStandardPaths::findExecutable("glib-compile-schemas");
        if (compiler.isEmpty())
            QSKIP("GSettings schema compiler unavailable");
        QFile xml(temp.filePath("test.gschema.xml"));
        QVERIFY(xml.open(QIODevice::WriteOnly));
        xml.write(R"xml(<schemalist>
            <schema id="org.gnome.settings-daemon.plugins.media-keys" path="/test/">
                <key name="custom-keybindings" type="as"><default>[]</default></key>
                <key name="system-reserved" type="as"><default>['F4']</default></key>
            </schema>
            <schema id="org.gnome.settings-daemon.plugins.media-keys.custom-keybinding">
                <key name="name" type="s"><default>''</default></key>
                <key name="command" type="s"><default>''</default></key>
                <key name="binding" type="s"><default>''</default></key>
            </schema>
        </schemalist>)xml");
        xml.close();
        QCOMPARE(QProcess::execute(compiler, {"--strict", temp.path()}), 0);
        qputenv("GSETTINGS_SCHEMA_DIR", temp.path().toUtf8());
        qputenv("GSETTINGS_BACKEND", "memory");
        auto *input = g_settings_new("org.gnome.settings-daemon.plugins.media-keys");
        auto *other = g_settings_new_with_path(
            "org.gnome.settings-daemon.plugins.media-keys.custom-keybinding", "/test/other/");
        const char *paths[]{"/test/other/", nullptr};
        QVERIFY(g_settings_set_strv(input, "custom-keybindings", paths));
        QVERIFY(g_settings_set_string(other, "command", "my-other-action"));
        QVERIFY(g_settings_set_string(other, "binding", "<Control>F7"));
        Controls c;
        c.config.clear();
        int toggles = 0;
        c.addAction("mic.mute", "Mute", [&] { ++toggles; });
        auto &keys = *c.keys;
        keys.backend = ControlShortcuts::Gnome;
        QVERIFY(!keys.conflict("mic.mute", QKeySequence("F4")).isEmpty());
        QVERIFY(!keys.conflict("mic.mute", QKeySequence("Ctrl+F7")).isEmpty());
        const QKeySequence chosen("Ctrl+Shift+F8");
        QWidget parent;
        QTimer::singleShot(50, &parent, [&] { keys.Trigger("mic.mute"); });
        QVERIFY(keys.assign("mic.mute", chosen, &parent).isEmpty());
        QCOMPARE(toggles, 0);
        QVERIFY(keys.Trigger("mic.mute"));
        QCOMPARE(toggles, 1);
        QCOMPARE(keys.shortcut("mic.mute"), chosen);
        QVERIFY(!keys.assign("mic.mute", QKeySequence("F4"), &parent).isEmpty());
        QCOMPARE(keys.shortcut("mic.mute"), chosen);
        keys.refresh();
        c.remove("mic.mute");
        keys.refresh();
        QVERIFY(!keys.actual.contains("mic.mute"));
        QCOMPARE(keys.shortcut("mic.mute"), chosen);
        c.addAction("mic.mute", "Mute", [&] { ++toggles; });
        keys.refresh();
        QVERIFY(keys.Trigger("mic.mute"));
        QCOMPARE(toggles, 2);
        QVERIFY(keys.assign("mic.mute", {}, &parent).isEmpty());
        auto **left = g_settings_get_strv(input, "custom-keybindings");
        QCOMPARE(g_strv_length(left), unsigned(1));
        QCOMPARE(QByteArray(left[0]), QByteArray("/test/other/"));
        g_strfreev(left);
        auto *cmd = g_settings_get_string(other, "command");
        QCOMPARE(QByteArray(cmd), QByteArray("my-other-action"));
        g_free(cmd);
        g_object_unref(other);
        g_object_unref(input);
    }

    void portalAssignments() {
        const auto daemon = QStandardPaths::findExecutable("dbus-daemon");
        if (daemon.isEmpty())
            QSKIP("D-Bus test daemon unavailable");
        TestBus process;
        process.start(daemon, {"--session", "--nofork", "--print-address=1",
                               "--address=unix:path=" + temp.filePath("private-bus")});
        QVERIFY2(process.waitForReadyRead(3000), process.readAllStandardError().constData());
        const auto address = QString::fromUtf8(process.readLine()).trimmed();
        QVERIFY(address.startsWith("unix:path=" + temp.filePath("private-bus")));
        auto service = QDBusConnection::connectToBus(address, "mock-service");
        MockPortal portal;
        QVERIFY(service.registerService("org.freedesktop.portal.Desktop"));
        const auto path = QString("/org/freedesktop/portal/desktop");
        QVERIFY(service.registerVirtualObject(path, &portal));
        Controls c;
        c.config.clear();
        int calls = 0;
        const QString id("bus.game.gain.down");
        c.addAction(id, "Game Volume −", [&] { ++calls; });
        auto &keys = *c.keys;
        keys.dbus = QDBusConnection::connectToBus(address, "mock-app");
        keys.backend = ControlShortcuts::Portal;
        QWidget w;
        const QKeySequence wanted("Ctrl+F10");
        QVERIFY(keys.assign(id, wanted, &w).isEmpty());
        QCOMPARE(keys.display(id), "Ctrl+Shift+G");
        const auto active = portal.session;
        auto key = QDBusMessage::createSignal(path, "org.freedesktop.portal.GlobalShortcuts", "Activated");
        key << QVariant::fromValue(QDBusObjectPath(active)) << id << quint64(12) << QVariantMap{};
        QVERIFY(service.send(key));
        QTRY_COMPARE(calls, 1);
        portal.deny = true;
        QVERIFY(!keys.assign(id, QKeySequence("Alt+F10"), &w).isEmpty());
        QCOMPARE(keys.shortcut(id), wanted);
        QCOMPARE(keys.display(id), "Ctrl+Shift+G");
        auto changed =
            QDBusMessage::createSignal(path, "org.freedesktop.portal.GlobalShortcuts", "ShortcutsChanged");
        changed << QVariant::fromValue(QDBusObjectPath(active))
                << QVariant::fromValue(Grants{{id, {{"trigger_description", "Meta+F2"}}}});
        QVERIFY(service.send(changed));
        QTRY_COMPARE(keys.display(id), "Meta+F2");
        QVERIFY(service.send(key));
        QTRY_COMPARE(calls, 2);
    }

    void hardware() {
        Controls c;
        c.config.clear();
        int game = 63, writes = 0, toggles = 0;
        bool muted = false;
        c.addValue(
            "bus.game.gain", "Game", 0, 127, 1, [&] { return game; },
            [&](int n) {
                game = n;
                ++writes;
            });
        c.addAction(
            "mic.mute", "Mute",
            [&] {
                muted = !muted;
                ++toggles;
            },
            [&] { return muted; });
        auto &midi = *c.devices;
        const Binding knob{"A", "bus.game.gain", SND_SEQ_EVENT_CONTROLLER, 1, 2, Binding::Pickup};
        const Binding motor{"B", "bus.game.gain", SND_SEQ_EVENT_PITCHBEND, 0, 0, Binding::Mackie, true};
        const Binding button{"A", "mic.mute", SND_SEQ_EVENT_NOTEON, 0, 16, Binding::Button, true};
        midi.bindings = {knob, motor, button};
        midi.incoming(knob, 5);
        midi.incoming(knob, 10);
        QCOMPARE(game, 63);
        midi.incoming(knob, 65);
        QCOMPARE(game, 65);
        QCOMPARE(writes, 1);
        midi.incoming(motor, 16383);
        QCOMPARE(game, 127);
        midi.incoming(knob, 66);
        QCOMPARE(game, 127);
        QCOMPARE(writes, 2);
        midi.incoming(knob, 127);
        midi.incoming(knob, 124);
        QCOMPARE(game, 124);
        midi.resetDevice("A");
        midi.incoming(knob, 1);
        QCOMPARE(game, 124);
        midi.bindings[1].lastOutput = midi.clock.elapsed();
        midi.bindings[1].lastValue = 8192;
        midi.incoming(motor, 8192);
        QCOMPARE(game, 124);
        midi.incoming(button, 127);
        midi.incoming(button, 127);
        QVERIFY(muted);
        QCOMPARE(toggles, 1);
        midi.incoming(button, 0);
        midi.incoming(button, 127);
        midi.bindings[2].lastOutput = midi.clock.elapsed();
        midi.bindings[2].lastValue = 0;
        midi.incoming(button, 0);
        QVERIFY(!midi.bindings[2].down);
        QCOMPARE(toggles, 2);
        c.dispatch("mic.mute");
        QCOMPARE(button.normalized(c.actions["mic.mute"]), 127);
        QVERIFY(midi.state("mic.mute").value("active").toBool());
        midi.save();
        Controls restored;
        QCOMPARE(restored.devices->bindings.size(), 3);
        QVERIFY(restored.devices->bindings[1].matches(motor));
        QCOMPARE(restored.devices->bindings[1].mode, Binding::Mackie);
        c.forgetBindings("bus.game");
        QCOMPARE(midi.bindings.size(), 1);
    }

    void deckSocket() {
        Controls c;
        c.config.clear();
        int game = -10;
        const QString id = "bus.game.gain";
        c.addValue(id, "Game", -600, 0, 10, [&] { return game; }, [&](int v) { game = v; });
        c.devices->start();
        QVERIFY2(c.devices->server.isListening(), qPrintable(c.devices->server.errorString()));
        QLocalSocket deck, other;
        for (auto *client : {&deck, &other}) {
            client->connectToServer(ControlDevices::socketName());
            QVERIFY(client->waitForConnected(1000));
            client->write("{\"op\":\"watch\",\"id\":\"bus.game.gain\"}\n");
            QTRY_VERIFY(client->canReadLine());
            const auto reply = QJsonDocument::fromJson(client->readLine()).object();
            QCOMPARE(reply.value("value").toInt(), -10);
            QCOMPARE(reply.value("text").toString(), "-1.0 dB");
        }
        deck.write("{\"op\":\"step\",\"id\":\"bus.game.gain\",\"ticks\":-1}\n");
        QTRY_VERIFY(other.canReadLine());
        QCOMPARE(game, -20);
        QCOMPARE(QJsonDocument::fromJson(other.readLine()).object().value("value").toInt(), -20);
        c.remove(id);
        QTRY_VERIFY(other.canReadLine());
        QVERIFY(!QJsonDocument::fromJson(other.readLine()).object().value("available").toBool());
        deck.disconnectFromServer();
        other.disconnectFromServer();
        QTRY_VERIFY(c.devices->subscribers.isEmpty());
    }
};

QTEST_MAIN(ControlTests)
#include "controls.moc"
