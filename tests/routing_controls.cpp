#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <csignal>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
const QByteArray originalMicrophone = R"({"node.name": "voice_in", "target.object": "alsa_input.old"})";
const QStringList surround{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};
const QByteArray matrixRestart = "restart audio-matrix.service audio-matrix-defaults.service";
const QByteArray portalRestart = "restart plasma-xdg-desktop-portal-kde.service xdg-desktop-portal.service";
const QByteArray fullRestart = "restart pipewire.service pipewire-pulse.service wireplumber.service "
                               "audio-matrix.service audio-matrix-defaults.service";

class Fixture {
public:
    bool initialize() {
        if (!root.isValid() || !QDir().mkpath(path("bin")) || !QDir().mkpath(path("settings/LocalAudio")) ||
            !QDir().mkpath(path("runtime/audio-matrix-recovery")))
            return false;
        environment.insert("HOME", root.path());
        environment.insert("XDG_CONFIG_HOME", path("settings"));
        environment.insert("XDG_RUNTIME_DIR", path("runtime"));
        environment.insert("AUDIO_MATRIX_CONFIG", path("matrix.conf"));
        environment.insert("PIPEWIRE_RUNTIME_DIR", path("runtime"));
        environment.insert("PULSE_SERVER", "unix:" + path("unavailable-pulse"));
        environment.insert("PATH", path("bin") + ":/usr/bin:/bin");
        environment.insert("FIXTURE", root.path());
        environment.insert("QT_FORCE_STDERR_LOGGING", "1");
        environment.remove("DBUS_SESSION_BUS_ADDRESS");
        for (const auto &program : {"pactl", "pw-dump", "pw-link", "pw-cli", "pw-loopback", "systemctl", "journalctl"}) {
            if (!script(program, "exit 1\n"))
                return false;
        }
        return put("matrix.conf", originalMicrophone);
    }

    QString path(const QString &name) const { return root.filePath(name); }

    bool put(const QString &name, const QByteArray &data) const {
        QFile file(path(name));
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
    }

    QByteArray read(const QString &name) const {
        QFile file(path(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

    QList<QByteArray> lines(const QString &name) const {
        const auto data = read(name).trimmed();
        return data.isEmpty() ? QList<QByteArray>{} : data.split('\n');
    }

    bool script(const QString &name, const QByteArray &body) const {
        const auto file = "bin/" + name;
        return put(file, "#!/bin/sh\n" + body) &&
               QFile::setPermissions(path(file), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }

    bool fifo(const QString &name, QFile &file) const {
        file.setFileName(path(name));
        return ::mkfifo(QFile::encodeName(file.fileName()).constData(), 0600) == 0 &&
               file.open(QIODevice::ReadWrite | QIODevice::Unbuffered);
    }

    void start(QProcess &process, const QStringList &args) const {
        process.setWorkingDirectory(root.path());
        process.setProcessEnvironment(environment);
        process.start(qEnvironmentVariable("AUDIO_MATRIX_NATIVE_HELPER"), args);
    }

private:
    QTemporaryDir root;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
};

// Keep the monitor FIFO open while the helper runs. Closing it lets the fake
// monitor exit, which also lets the helper reap the child process.
class Watcher {
public:
    ~Watcher() {
        events.close();
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(1500)) {
            process.kill();
            process.waitForFinished(1000);
        }
    }

    bool send(const QByteArray &data) { return events.write(data) == data.size(); }

    bool send(const QJsonObject &entry) { return send(QJsonDocument(entry).toJson(QJsonDocument::Compact) + '\n'); }

    QProcess process;
    QFile events;
};

bool microphoneTools(const Fixture &fixture, const QByteArray &target = "alsa_input.old") {
    return fixture.script("pactl", QByteArray(R"sh(
case "$*" in
    '-f json list sources')
        printf . >> "$FIXTURE/source-checks"
        if test -f "$FIXTURE/pending" || test -f "$FIXTURE/replugging"; then
            if test -f "$FIXTURE/replugging"; then
                mv "$FIXTURE/replugging" "$FIXTURE/offline"
            fi
            printf . >> "$FIXTURE/missing-source"
            printf '%s\n' '[{"name":"alsa_input.new","index":2}]'
            exit 0
        fi
        printf '%s\n' '[{"name":"alsa_input.old","index":1},{"name":"alsa_input.new","index":2}]' ;;
    '-f json list source-outputs')
        if test -f "$FIXTURE/other-source" && ! test -f "$FIXTURE/moved"; then
            source=2
            : > "$FIXTURE/checked"
        elif test -f "$FIXTURE/moved" && test -f "$FIXTURE/delayed"; then
            if ! test -f "$FIXTURE/missing"; then
                : > "$FIXTURE/missing"
                printf '%s\n' '[]'
                exit 0
            fi
            source=2
        else
            source=1
        fi
        printf '[{"index":6,"source":%s,"properties":{"node.name":"voice_in"}}]\n' "$source" ;;
    'move-source-output 6 alsa_input.old'|'move-source-output 6 alsa_input.new'|'move-source-output 6 1')
        printf '%s\n' "$*" >> "$FIXTURE/commands"
        if test -f "$FIXTURE/delayed"; then
            cp "$FIXTURE/delayed" "$FIXTURE/graph"
        fi
        : > "$FIXTURE/moved" ;;
    *) printf '%s\n' "$*" >> "$FIXTURE/commands"; exit 1 ;;
esac
)sh").replace("alsa_input.old", target)) &&
           fixture.script("pw-dump", R"sh(
printf . >> "$FIXTURE/graph-checks"
exec cat "$FIXTURE/graph"
)sh") &&
           fixture.script("pw-link", R"sh(
if test "$*" = '-mioIl'; then
    exec cat "$FIXTURE/ports"
fi
printf 'pw-link %s\n' "$*" >> "$FIXTURE/commands"
if test "$*" = '-d 100 300'; then
    exec cp "$FIXTURE/unlinked" "$FIXTURE/graph"
fi
test "$*" = '-P 100 300' || exit 1
cp "$FIXTURE/linked" "$FIXTURE/graph"
)sh") && fixture.script("systemctl", R"sh(
printf '%s\n' "$*" >> "$FIXTURE/commands"
test "$*" = '--user restart audio-matrix.service' || exit 1
)sh");
}

bool recoveryTools(const Fixture &fixture, bool micMissing, bool streamMissing) {
    QJsonArray sinks{{QJsonObject{{"name", "alsa_output.a0"}, {"index", 1}}},
                     {QJsonObject{{"name", "alsa_output.a1"}, {"index", 2}}}};
    auto completeSinks = sinks;
    completeSinks.append(QJsonObject{{"name", "bus_stream"}, {"index", 3}});
    QJsonArray routes;
    for (const auto &channel : {"game", "chat", "media", "aux"}) {
        int sink = 1;
        for (const auto &output : {"maxwell", "spdif", "stream"}) {
            const auto name = QStringLiteral("bus_%1_%2_out").arg(channel, output);
            routes.append(QJsonObject{{"sink", sink++}, {"properties", QJsonObject{{"node.name", name}}}});
        }
    }
    return fixture.put("matrix.conf", R"({"target.object":"alsa_output.a0","other":{"target.object":"alsa_output.a1"}})") &&
           fixture.put("sinks", QJsonDocument(streamMissing ? sinks : completeSinks).toJson()) &&
           fixture.put("complete-sinks", QJsonDocument(completeSinks).toJson()) &&
           fixture.put("routes", QJsonDocument(routes).toJson()) &&
           fixture.put("sources", micMissing ? "[]" : R"([{"name":"voice_out"}])") &&
           fixture.script("pw-dump", "printf '%s\\n' '[]'\n") &&
           fixture.script("journalctl", "exec cat \"$FIXTURE/journal\"\n") &&
           fixture.script("pactl", R"sh(
case "$*" in
    '-f json list sinks') exec cat "$FIXTURE/sinks" ;;
    '-f json list sink-inputs') exec cat "$FIXTURE/routes" ;;
    '-f json list sources') exec cat "$FIXTURE/sources" ;;
    *) exit 1 ;;
esac
)sh") && fixture.script("systemctl", R"sh(
test "$1" = '--user' || exit 1
shift
case "$1" in
    show) printf 'active\nactive\nactive\nactive\nactive\nactive\nactive\nactive\n' ;;
    restart)
        printf '%s\n' "$*" >> "$FIXTURE/commands"
        case "$2" in
            audio-matrix.service) printf '%s\n' '[{"name":"voice_out"}]' > "$FIXTURE/sources" ;;
            pipewire.service) cp "$FIXTURE/complete-sinks" "$FIXTURE/sinks" ;;
        esac ;;
    *) exit 1 ;;
esac
)sh");
}

bool defaultsTools(const Fixture &fixture) {
    return fixture.script("pw-link", R"sh(
if test "$*" = '-mioIl'; then
    exec cat "$FIXTURE/ports"
fi
test "$#" -eq 2 || exit 1
printf '%s\n' "$*" >> "$FIXTURE/links"
)sh") && fixture.script("pw-dump", R"sh(
: > "$FIXTURE/graph-read"
exec cat "$FIXTURE/graph"
)sh");
}

void appendNode(QJsonArray &graph, int id, const QString &name) {
    graph.append(QJsonObject{{"id", id}, {"type", "PipeWire:Interface:Node"},
                             {"info", QJsonObject{{"props", QJsonObject{{"node.name", name}}}}}});
}

void appendPorts(QJsonArray &graph, QByteArray &events, int node, const QString &name,
                 const QString &prefix, const QStringList &channels, int offset = 0) {
    int id = node * 100 + offset;
    for (const auto &channel : channels) {
        const auto port = prefix + channel;
        graph.append(QJsonObject{{"id", id}, {"type", "PipeWire:Interface:Port"},
                                 {"info", QJsonObject{{"props", QJsonObject{{"node.id", node}, {"port.name", port}}}}}});
        events += QStringLiteral("+ %1 %2:%3\n").arg(id++).arg(name, port).toUtf8();
    }
}

QByteArray microphoneGraph(int source, bool duplicate = false, const QString &target = "alsa_input.old") {
    QJsonArray graph;
    QByteArray events;
    const auto endpoint = [&](int id, const QString &name, bool capture) {
        QJsonObject props{{"node.name", name}, {"object.serial", id + 1000},
                          {"media.class", capture ? "Audio/Source" : "Stream/Input/Audio"}};
        graph.append(QJsonObject{{"id", id}, {"type", "PipeWire:Interface:Node"},
                                 {"info", QJsonObject{{"props", props}}}});
        const auto output = name.startsWith("bluez_input.") ? "output_" : "capture_";
        appendPorts(graph, events, id, name, capture ? output : "input_", {"MONO"});
    };
    endpoint(1, target, true);
    endpoint(2, "alsa_input.new", true);
    endpoint(3, "voice_in", false);
    if (duplicate)
        endpoint(4, target, true);
    if (source)
        graph.append(QJsonObject{{"id", 10}, {"type", "PipeWire:Interface:Link"},
                                 {"info", QJsonObject{{"output-port-id", source * 100}, {"input-port-id", 300},
                                                     {"state", "paused"}}}});
    return QJsonDocument(graph).toJson();
}

QByteArray recoveryStatus(const Fixture &fixture) { return fixture.read("runtime/audio-matrix-recovery/status"); }
}

class RoutingControls : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        const QFileInfo helper(qEnvironmentVariable("AUDIO_MATRIX_NATIVE_HELPER"));
        QVERIFY2(helper.isAbsolute() && helper.isExecutable(), "Set AUDIO_MATRIX_NATIVE_HELPER to the native executable");
    }

    void legacyPlaybackRate() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(fixture.put("buses.conf", "context.objects = []"));
        QVERIFY(fixture.script("pw-dump", R"(echo '[{"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"bus_stream"}}}]'
)"));
        const QByteArray original = R"([
            {"audio.rate": 48000, "filter.graph": {"nodes":[{"type":"lv2","name":"pre","plugin":"urn:local:matrixeq"}]}},
            {"audio.rate": 48000, "filter.graph": {"nodes":[{"type":"lv2","name":"mic","plugin":"urn:local:routevoice"}]}}
        ])";
        QVERIFY(fixture.put("matrix.conf",original));
        QProcess helper;
        fixture.start(helper, {"prepare-graph", "buses.conf", "matrix.conf", "runtime.conf"});
        QVERIFY(helper.waitForFinished(5000));
        QCOMPARE(helper.exitCode(),0);
        QCOMPARE(fixture.read("matrix.conf"),original);
        const auto runtime = QJsonDocument::fromJson(fixture.read("runtime.conf")).array();
        QCOMPARE(runtime.size(),2);
        QVERIFY(!runtime.first().toObject().contains("audio.rate"));
        QCOMPARE(runtime.last().toObject()["audio.rate"].toInt(),48000);
    }

    void snapshotAppliesRemovals() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(fixture.script("pw-dump", R"(
echo '[
  {"id":10,"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"bus_game","media.class":"Audio/Sink","object.serial":10}}},
  {"id":12,"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"bus_chat","media.class":"Audio/Sink","object.serial":12}}}
]'
echo '[{"id":12,"info":null}]'
echo '[{"id":504,"info":null}]'
)"));
        QProcess helper;
        fixture.start(helper, {"nodes", "snapshot"});
        QVERIFY(helper.waitForFinished(5000));
        QVERIFY2(helper.exitCode() == 0, helper.readAllStandardError().constData());
        const auto nodes = QJsonDocument::fromJson(helper.readAllStandardOutput()).object()["nodes"].toArray();
        QCOMPARE(nodes.size(), 1);
        QCOMPARE(nodes.first().toObject()["node"].toString(), "bus_game");
    }

    void disconnectedMicDoesNotAutoconnect() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(fixture.put("buses.conf", "context.objects = []"));
        // Retry a partial update. The fresh snapshot also contains client
        // removal events, which must be applied without another retry.
        QVERIFY(fixture.script("pw-dump", R"(
if [ ! -e retry ]; then
    touch retry
    echo '[]'
    echo '[{"id":507,"info":{"state":"running"}}]'
else
    echo '[{"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"bus_stream"}}},{"id":507}]'
    echo '[{"id":507,"info":null}]'
    echo '[{"id":508,"info":null}]'
fi
)"));
        for (bool disconnected : {true, false}) {
            auto source = originalMicrophone;
            if (disconnected)
                source.replace("alsa_input.old", "matrix_voice_disconnected");
            QVERIFY(fixture.put("matrix.conf", source));
            QProcess helper;
            fixture.start(helper, {"prepare-graph", "buses.conf", "matrix.conf", "runtime.conf"});
            QVERIFY(helper.waitForFinished(5000));
            QVERIFY2(helper.exitCode() == 0, helper.readAllStandardError().constData());
            QCOMPARE(fixture.read("matrix.conf"), source);
            const auto runtime = QJsonDocument::fromJson(fixture.read("runtime.conf")).object();
            QCOMPARE(runtime["node.name"].toString(), "voice_in");
            QCOMPARE(runtime["node.autoconnect"].toBool(true), !disconnected);
        }
    }

    void microphoneVolumeMapping() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(fixture.put("buses.conf", "context.objects = []"));
        QVERIFY(fixture.script("pw-dump", R"(echo '[{"type":"PipeWire:Interface:Node","info":{"props":{"node.name":"bus_stream"}}}]'
)"));
        // Old AppImage configurations lack a volume mapping. Preserve an
        // existing mapping and never rewrite the user's source configuration.
        for (bool existing : {false, true}) {
            QByteArray source = R"({"filter.graph":{"nodes":[{"type":"lv2","name":"mic","plugin":"urn:local:routevoice"}])";
            if (existing)
                source += R"(,"playback.volumes":[{"control":"mic:volume","max":2}])";
            source += R"(},"capture.props":{"node.name":"voice_in"}})";
            QVERIFY(fixture.put("matrix.conf", source));
            QProcess helper;
            fixture.start(helper, {"prepare-graph", "buses.conf", "matrix.conf", "runtime.conf"});
            QVERIFY(helper.waitForFinished(5000));
            QVERIFY2(helper.exitCode() == 0, helper.readAllStandardError().constData());
            QCOMPARE(fixture.read("matrix.conf"), source);
            const auto runtime = fixture.read("runtime.conf");
            QCOMPARE(runtime.count("playback.volumes"), 1);
            const auto graph = QJsonDocument::fromJson(runtime).object()["filter.graph"].toObject();
            QCOMPARE(graph["nodes"].toArray().first().toObject()["label"].toString(), "audio_matrix_voice");
            const auto volume = graph["playback.volumes"].toArray().first().toObject();
            QCOMPARE(volume["control"].toString(), "mic:volume");
            QCOMPARE(volume.contains("max"), existing);
        }
    }

    void microphoneMoves_data() {
        QTest::addColumn<bool>("delayed");
        QTest::addColumn<bool>("reload");
        QTest::newRow("delayed-source-published") << true << false;
        QTest::newRow("live-move-rollback") << false << false;
        QTest::newRow("reload-rollback") << false << true;
    }

    void microphoneMoves() {
        QFETCH(bool, delayed);
        QFETCH(bool, reload);
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture));
        QVERIFY(fixture.put("graph", microphoneGraph(1)));
        if (delayed)
            QVERIFY(fixture.put("delayed", microphoneGraph(2)));
        QStringList args{"microphones", "alsa_input.new"};
        if (reload)
            args.append("--reload");
        QProcess helper;
        fixture.start(helper, args);
        QVERIFY(helper.waitForStarted());
        QVERIFY(helper.waitForFinished(8000));
        QCOMPARE(helper.exitStatus(), QProcess::NormalExit);
        if (delayed) {
            QCOMPARE(helper.exitCode(), 0);
            QVERIFY(fixture.read("matrix.conf").contains("alsa_input.new"));
            QCOMPARE(fixture.lines("commands"), (QList<QByteArray>{"move-source-output 6 alsa_input.new"}));
        } else {
            QVERIFY(helper.exitCode() != 0);
            QCOMPARE(fixture.read("matrix.conf"), originalMicrophone);
            const QByteArray restart = "--user restart audio-matrix.service";
            const QList<QByteArray> commands = reload ? QList<QByteArray>{restart, restart}
                : QList<QByteArray>{"move-source-output 6 alsa_input.new", "move-source-output 6 1"};
            QCOMPARE(fixture.lines("commands"), commands);
        }
    }

    void defaultsRepairMissingMicLinkAfterReplug_data() {
        QTest::addColumn<bool>("otherSource");
        QTest::addColumn<QByteArray>("target");
        QTest::newRow("matching-index-without-link") << false << QByteArray("alsa_input.old");
        QTest::newRow("stale-index-and-move-without-link") << true << QByteArray("alsa_input.old");
        QTest::newRow("bluetooth-output-port") << false << QByteArray("bluez_input.12:34:56:78:90:AB");
    }

    void defaultsRepairMissingMicLinkAfterReplug() {
        QFETCH(bool, otherSource);
        QFETCH(QByteArray, target);
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture, target));
        const auto config = QByteArray(originalMicrophone).replace("alsa_input.old", target);
        QVERIFY(fixture.put("matrix.conf", config));
        // The first Pulse snapshot lists only the webcam. The headset then
        // returns, but even an acknowledged move leaves Voice Mic unlinked.
        QVERIFY(fixture.put("replugging", {}));
        if (otherSource)
            QVERIFY(fixture.put("other-source", {}));
        const auto linked = microphoneGraph(1, false, QString::fromUtf8(target));
        QVERIFY(fixture.put("graph", microphoneGraph(0, false, QString::fromUtf8(target))));
        QVERIFY(fixture.put("linked", linked));
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        const auto port = target.startsWith("bluez_input.") ? ":output_MONO\n" : ":capture_MONO\n";
        QVERIFY(watcher.send("+ 100 " + target + port));
        fixture.start(watcher.process, {"defaults", "--saved-only"});
        QVERIFY(watcher.process.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(fixture.path("offline")), 4000);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.read("graph"), linked, 5000);
        QList<QByteArray> expected{"pw-link -P 100 300"};
        if (otherSource)
            expected.prepend("move-source-output 6 " + target);
        QCOMPARE(fixture.lines("commands"), expected);
        QCOMPARE(fixture.read("matrix.conf"), config);
        QByteArray log;
        QTRY_VERIFY_WITH_TIMEOUT((log += watcher.process.readAllStandardError()).contains("event=linked"), 2000);
        QVERIFY(log.contains("direct_link=yes"));
        QVERIFY(log.contains(otherSource ? "move=accepted" : "move=none"));
        QCOMPARE(log.contains("event=move-request"), otherSource);
        QVERIFY(!log.contains(target));
    }

    void defaultsLogExistingMicOwnerAndMute() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture));
        auto graph = QJsonDocument::fromJson(microphoneGraph(1)).array();
        auto link = graph.last().toObject();
        auto info = link["info"].toObject();
        info["output-node-id"] = 1;
        info["input-node-id"] = 3;
        info["props"] = QJsonObject{{"client.id", 42}};
        link["info"] = info;
        graph[graph.size() - 1] = link;
        graph.append(QJsonObject{{"id", 42}, {"type", "PipeWire:Interface:Client"},
            {"info", QJsonObject{{"props", QJsonObject{{"application.process.binary", "wireplumber"}}}}}});
        const QJsonArray props{QJsonObject{{"mute", true}}};
        const QJsonObject voice{{"state", "suspended"}, {"props", QJsonObject{{"node.name", "voice_out"}}},
                                {"params", QJsonObject{{"Props", props}}}};
        graph.append(QJsonObject{{"id", 4}, {"type", "PipeWire:Interface:Node"}, {"info", voice}});
        QVERIFY(fixture.put("graph", QJsonDocument(graph).toJson()));
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        fixture.start(watcher.process, {"defaults", "--saved-only"});
        QVERIFY(watcher.process.waitForStarted());
        QVERIFY(watcher.send("- 100 alsa_input.old:capture_MONO\n+ 200 alsa_input.new:capture_MONO\n"
                             "+ 101 alsa_input.old:capture_MONO\n"));
        QByteArray log;
        QTRY_VERIFY_WITH_TIMEOUT((log += watcher.process.readAllStandardError()).contains("event=linked"), 2000);
        QCOMPARE(log.count("event=port "), 1);
        QVERIFY(log.contains("event=port-removed"));
        QVERIFY(log.contains("offline_ms="));
        QVERIFY(log.contains("trigger=port-returned"));
        QVERIFY(log.contains("event=linked direct_link=no"));
        QVERIFY(log.contains("move=none"));
        QVERIFY(log.contains("owner=wireplumber link=paused voice_out=suspended voice_mute=yes"));
        QVERIFY(fixture.lines("commands").isEmpty());
    }

    void defaultsRetrySlowMicrophone() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture));
        QVERIFY(fixture.put("pending", {}));
        QVERIFY(fixture.put("graph", microphoneGraph(0)));
        const auto linked = microphoneGraph(1);
        QVERIFY(fixture.put("linked", linked));
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        fixture.start(watcher.process, {"defaults", "--saved-only"});
        QVERIFY(watcher.process.waitForStarted());
        QVERIFY(watcher.send("+ 100 alsa_input.old:capture_MONO\n"));
        // PipeWire has the port but Pulse still only lists the webcam. No
        // second port event will arrive when the headset finally shows up.
        QTRY_COMPARE_WITH_TIMEOUT(fixture.read("missing-source"), QByteArray("."), 1500);
        QElapsedTimer elapsed;
        elapsed.start();
        QTRY_COMPARE_WITH_TIMEOUT(fixture.read("missing-source"), QByteArray("...."), 4500);
        QVERIFY(elapsed.elapsed() >= 2500);
        QVERIFY(QFile::remove(fixture.path("pending")));
        QTRY_COMPARE_WITH_TIMEOUT(fixture.read("graph"), linked, 1800);
        QTest::qWait(1250);
        QCOMPARE(fixture.read("source-checks"), QByteArray("....."));
        const auto log = watcher.process.readAllStandardError();
        QCOMPARE(log.count("event=waiting reason=source-not-ready"), 1);
        const auto match = QRegularExpression("event=linked .*elapsed_ms=([0-9]+) attempt=5").match(QString::fromUtf8(log));
        QVERIFY2(match.hasMatch(), log.constData());
        QVERIFY(match.captured(1).toInt() >= 3500);
        QCOMPARE(fixture.lines("commands"), (QList<QByteArray>{"pw-link -P 100 300"}));
        QCOMPARE(watcher.process.state(), QProcess::Running);
    }

    void defaultsCancelMicrophoneRetryOnUnplug() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture));
        QVERIFY(fixture.put("pending", {}));
        QVERIFY(fixture.put("graph", microphoneGraph(0)));
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        fixture.start(watcher.process, {"defaults", "--saved-only"});
        QVERIFY(watcher.process.waitForStarted());
        QVERIFY(watcher.send("+ 100 alsa_input.old:capture_MONO\n"));
        QTRY_COMPARE_WITH_TIMEOUT(fixture.read("missing-source"), QByteArray("."), 1500);
        QVERIFY(fixture.put("graph", microphoneGraph(0, false, "alsa_input.other")));
        QVERIFY(watcher.send("- 100 alsa_input.old:capture_MONO\n"));
        // Allow one retry to notice the missing mic. Neither the graph nor
        // Pulse should be polled every second while the headset is off.
        QTest::qWait(1500);
        const auto graphChecks = fixture.read("graph-checks");
        const auto sourceChecks = fixture.read("source-checks");
        QTest::qWait(2300);
        QCOMPARE(fixture.read("graph-checks"), graphChecks);
        QCOMPARE(fixture.read("source-checks"), sourceChecks);
        QVERIFY(fixture.lines("commands").isEmpty());
        QCOMPARE(watcher.process.state(), QProcess::Running);
    }

    void defaultsLeaveOtherConnectedMicAlone() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture));
        QVERIFY(fixture.put("other-source", {}));
        QVERIFY(fixture.put("graph", microphoneGraph(2)));
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        QVERIFY(watcher.send("+ 100 alsa_input.old:capture_MONO\n"));
        fixture.start(watcher.process, {"defaults", "--saved-only"});
        QVERIFY(watcher.process.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(fixture.path("checked")), 4000);
        // Wait for the watcher to finish its check before inspecting commands.
        QFile lock(fixture.path("runtime/audio-matrix-mic.lock"));
        QVERIFY(lock.open(QIODevice::ReadWrite));
        QTRY_VERIFY_WITH_TIMEOUT(::flock(lock.handle(), LOCK_EX | LOCK_NB) == 0, 4000);
        QVERIFY(fixture.lines("commands").isEmpty());
        QCOMPARE(fixture.read("graph"), microphoneGraph(2));
        QCOMPARE(fixture.read("matrix.conf"), originalMicrophone);
    }

    void reselectMicrophone_data() {
        QTest::addColumn<int>("source");
        QTest::addColumn<bool>("duplicate");
        QTest::addColumn<bool>("failed");
        QTest::newRow("missing-link") << 0 << false << false;
        QTest::newRow("healthy-but-paused") << 1 << false << false;
        QTest::newRow("failed-link") << 1 << false << true;
        QTest::newRow("ambiguous-device") << 0 << true << false;
    }

    void reselectMicrophone() {
        QFETCH(int, source);
        QFETCH(bool, duplicate);
        QFETCH(bool, failed);
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(microphoneTools(fixture));
        auto before = microphoneGraph(source, duplicate);
        if (failed) {
            before.replace("paused", "error");
            QVERIFY(fixture.put("unlinked", microphoneGraph(0)));
        }
        QVERIFY(fixture.put("graph", before));
        QVERIFY(fixture.put("linked", microphoneGraph(1)));
        QProcess helper;
        fixture.start(helper, {"microphones", "alsa_input.old"});
        QVERIFY(helper.waitForFinished(5000));
        QCOMPARE(helper.exitStatus(), QProcess::NormalExit);
        QCOMPARE(helper.exitCode() == 0, !duplicate);
        const bool repair = !duplicate && (!source || failed);
        QCOMPARE(fixture.read("graph"), repair ? microphoneGraph(1) : before);
        QList<QByteArray> expected;
        if (failed) expected << "pw-link -d 100 300";
        if (repair) expected << "pw-link -P 100 300";
        QCOMPARE(fixture.lines("commands"), expected);
        QCOMPARE(fixture.read("matrix.conf"), originalMicrophone);
    }

    void recoveryIgnoresUnrelatedEventsAndRecoversSoftly() {
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(recoveryTools(fixture, true, false));
        Watcher watcher;
        QVERIFY(fixture.fifo("journal", watcher.events));
        fixture.start(watcher.process, {"recovery"});
        QVERIFY(watcher.process.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(recoveryStatus(fixture), QByteArray("Voice Mic"), 4000);
        const auto uid = QString::number(::getuid());
        QVERIFY(watcher.send({{"_UID", "-1"}, {"SYSLOG_IDENTIFIER", "discord"},
                             {"MESSAGE", "render-process-gone { reason: 'crashed' }"}}));
        QVERIFY(watcher.send({{"_UID", uid}, {"SYSLOG_IDENTIFIER", "discord"},
                             {"MESSAGE", "11 render-process-gone listeners added"}}));
        QTest::qWait(300);
        QCOMPARE(recoveryStatus(fixture), QByteArray("Voice Mic"));
        QVERIFY(fixture.lines("commands").isEmpty());
        QVERIFY(watcher.send({{"_UID", uid}, {"_SYSTEMD_USER_UNIT", "plasma-xdg-desktop-portal-kde.service"},
                             {"MESSAGE", "PipeWire remote error: -2 no global"}}));
        QVERIFY(watcher.send({{"COREDUMP_COMM", "Discord"}, {"COREDUMP_UID", uid}}));
        QTRY_COMPARE_WITH_TIMEOUT(recoveryStatus(fixture), QByteArray("Healthy"), 7000);
        QCOMPARE(fixture.lines("commands"), (QList<QByteArray>{portalRestart, matrixRestart}));
        const auto pid = watcher.process.processId();
        QVERIFY(pid > 0);
        QCOMPARE(::kill(pid, SIGUSR1), 0);
        QTRY_VERIFY_WITH_TIMEOUT(recoveryStatus(fixture).startsWith("Recovery cooldown"), 4000);
        QCOMPARE(fixture.lines("commands"), (QList<QByteArray>{portalRestart, matrixRestart}));
    }

    void recoveryEscalation_data() {
        QTest::addColumn<bool>("full");
        QTest::newRow("enabled") << true;
        QTest::newRow("disabled") << false;
    }

    void recoveryEscalation() {
        QFETCH(bool, full);
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(recoveryTools(fixture, false, true));
        if (!full)
            QVERIFY(fixture.put("settings/LocalAudio/Recovery.ini", "[General]\nfull=false\n"));
        Watcher watcher;
        QVERIFY(fixture.fifo("journal", watcher.events));
        fixture.start(watcher.process, {"recovery"});
        QVERIFY(watcher.process.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(recoveryStatus(fixture), QByteArray("A2"), 4000);
        const auto uid = QString::number(::getuid());
        QVERIFY(watcher.send({{"_UID", uid}, {"SYSLOG_IDENTIFIER", "discord"},
                             {"MESSAGE", "render-process-gone { reason: 'crashed' }"}}));
        QByteArray output;
        auto finished = [&] {
            output += watcher.process.readAllStandardOutput();
            return output.contains("Recovery finished:");
        };
        QTRY_VERIFY_WITH_TIMEOUT(finished(), 10000);
        if (full) {
            QCOMPARE(recoveryStatus(fixture), QByteArray("Healthy"));
            QCOMPARE(fixture.lines("commands"), (QList<QByteArray>{fullRestart, portalRestart}));
        } else {
            QCOMPARE(recoveryStatus(fixture), QByteArray("A2"));
            QVERIFY(fixture.lines("commands").isEmpty());
        }
    }

    void defaultsMatchSurroundPositionsAndKeepRadioStereo_data() {
        QTest::addColumn<bool>("savedOnly");
        QTest::newRow("legacy-defaults") << false;
        QTest::newRow("saved-only") << true;
    }

    void defaultsMatchSurroundPositionsAndKeepRadioStereo() {
        QFETCH(bool, savedOnly);
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(defaultsTools(fixture));
        QJsonArray graph;
        QByteArray events;
        appendNode(graph, 1, "pengvin-audio");
        appendNode(graph, 2, "bus_game");
        appendNode(graph, 3, "spotify");
        appendNode(graph, 4, "bus_aux");
        appendNode(graph, 5, "xaudioiv");
        appendNode(graph, 6, "PengVIn");
        appendPorts(graph, events, 1, "pengvin-audio", "output_", {"FL", "FR", "FC", "LFE", "SL", "SR"});
        appendPorts(graph, events, 2, "bus_game", "playback_", surround);
        appendPorts(graph, events, 3, "spotify", "output_", surround);
        appendPorts(graph, events, 4, "bus_aux", "playback_", surround);
        appendPorts(graph, events, 5, "xaudioiv", "playback_", surround);
        appendPorts(graph, events, 5, "xaudioiv", "monitor_", surround, 10);
        appendPorts(graph, events, 6, "PengVIn", "input_", surround);
        graph.append(QJsonObject{{"id", 10}, {"type", "PipeWire:Interface:Link"},
                                 {"info", QJsonObject{{"output-port-id", 100}, {"input-port-id", 200}}}});
        QVERIFY(fixture.put("graph", QJsonDocument(graph).toJson()));
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        QVERIFY(watcher.send(events));
        QStringList args{"defaults"};
        if (savedOnly)
            args.append("--saved-only");
        fixture.start(watcher.process, args);
        QVERIFY(watcher.process.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(fixture.path("graph-read")), 4000);
        if (savedOnly) {
            QTest::qWait(200);
            QVERIFY(fixture.lines("links").isEmpty());
        } else {
            QList<QByteArray> expected{"101 201", "102 202", "103 203", "104 206", "105 207",
                                      "300 500", "301 501", "510 600", "511 601"};
            for (int speaker = 0; speaker < surround.size(); ++speaker)
                expected.append(QByteArray::number(300 + speaker) + ' ' + QByteArray::number(400 + speaker));
            QTRY_COMPARE_WITH_TIMEOUT(fixture.lines("links").size(), expected.size(), 4000);
            auto actual = fixture.lines("links");
            std::sort(expected.begin(), expected.end());
            std::sort(actual.begin(), actual.end());
            QCOMPARE(actual, expected);
        }
    }

    void defaultsWaitForMicrophoneSwitchLock_data() {
        QTest::addColumn<bool>("disconnect");
        QTest::newRow("retry") << false;
        QTest::newRow("disconnect-while-waiting") << true;
    }

    void defaultsWaitForMicrophoneSwitchLock() {
        QFETCH(bool, disconnect);
        Fixture fixture;
        QVERIFY(fixture.initialize());
        QVERIFY(defaultsTools(fixture));
        QVERIFY(fixture.put("graph", microphoneGraph(disconnect ? 0 : 1)));
        QVERIFY(fixture.script("pactl", R"sh(
printf '%s\n' "$*" >> "$FIXTURE/commands"
case "$*" in
    '-f json list sources') printf '%s\n' '[{"name":"alsa_input.old","index":1}]' ;;
    '-f json list source-outputs') printf '%s\n' '[{"index":6,"source":1,"properties":{"node.name":"voice_in"}}]' ;;
    *) exit 1 ;;
esac
)sh"));
        QFile lock(fixture.path("runtime/audio-matrix-mic.lock"));
        QVERIFY(lock.open(QIODevice::ReadWrite));
        QCOMPARE(::flock(lock.handle(), LOCK_EX | LOCK_NB), 0);
        Watcher watcher;
        QVERIFY(fixture.fifo("ports", watcher.events));
        QVERIFY(watcher.send("+ 10 voice_in:input_MONO\n"));
        fixture.start(watcher.process, {"defaults", "--saved-only"});
        QVERIFY(watcher.process.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(fixture.path("graph-read")), 4000);
        QTest::qWait(200);
        QVERIFY(fixture.lines("commands").isEmpty());
        const auto disconnected = QByteArray(originalMicrophone).replace("alsa_input.old", "matrix_voice_disconnected");
        if (disconnect)
            QVERIFY(fixture.put("matrix.conf", disconnected));
        QCOMPARE(::flock(lock.handle(), LOCK_UN), 0);
        if (disconnect) {
            // Closing the port monitor joins the pending retry.
            watcher.events.close();
            QVERIFY(watcher.process.waitForFinished(5000));
            QVERIFY(fixture.lines("commands").isEmpty());
            QVERIFY(fixture.lines("links").isEmpty());
            QCOMPARE(fixture.read("matrix.conf"), disconnected);
            return;
        }
        QTRY_COMPARE_WITH_TIMEOUT(fixture.lines("commands").size(), 2, 4000);
        QCOMPARE(fixture.lines("commands"),
                 (QList<QByteArray>{"-f json list sources", "-f json list source-outputs"}));
    }
};

QTEST_GUILESS_MAIN(RoutingControls)
#include "routing_controls.moc"
