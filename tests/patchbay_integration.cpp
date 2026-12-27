#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
const auto serverConfig = QStringLiteral(R"(
context.properties = { core.daemon = true core.name = matrix-test support.dbus = false }
context.spa-libs = {
    audio.convert.* = audioconvert/libspa-audioconvert
    support.* = support/libspa-support
}
context.modules = [
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-access }
    { name = libpipewire-module-adapter }
    { name = libpipewire-module-link-factory }
]
context.objects = [
    { factory = spa-node-factory args = {
        factory.name = support.node.driver node.name = Dummy-Driver
        node.group = pipewire.dummy priority.driver = 200000
    } }
)");
const auto sinkConfig = QStringLiteral(R"(
    { factory = adapter args = {
        factory.name = support.null-audio-sink node.name = %1 media.class = Audio/Sink
        audio.channels = 2 audio.position = [ FL FR ]
        adapter.auto-port-config = { mode = dsp position = preserve }
    } }
)");
const auto portProperties = QStringLiteral("{ node.name = %1 adapter.auto-port-config = { mode = dsp position = preserve } }");

void require(bool condition, const QString &message) {
    if (!condition)
        throw std::runtime_error(message.toUtf8().constData());
}

template<class Predicate>
void waitUntil(Predicate ready, const QString &description) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!ready()) {
        require(elapsed.elapsed() < 4000, QStringLiteral("Timed out waiting for %1").arg(description));
        QThread::msleep(30);
    }
}

void writeFile(const QString &path, const QByteArray &contents) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size(),
            QStringLiteral("Could not write %1: %2").arg(path, file.errorString()));
}

class Fixture {
    QTemporaryDir temp;
    QProcessEnvironment environment;
    std::vector<std::unique_ptr<QProcess>> processes;
    QProcess *backend = nullptr;
    QString helper;
    QHash<QString, QJsonValue> ids;

    void configure(QProcess &process, bool writable) const {
        process.setWorkingDirectory(temp.path());
        process.setProcessEnvironment(environment);
        if (!writable)
            process.setStandardInputFile(QProcess::nullDevice());
    }

    static void startProcess(QProcess &process, const QString &program, const QStringList &args) {
        process.start(program, args);
        require(process.waitForStarted(4000), QStringLiteral("Could not start %1: %2").arg(program, process.errorString()));
    }

public:
    QString sender = QStringLiteral("sender");

    explicit Fixture(const QString &helperPath) : helper(helperPath) {
        require(temp.isValid(), temp.errorString());
        environment.insert("PATH", qEnvironmentVariable("PATH"));
        for (const auto *key : {"HOME", "XDG_CONFIG_HOME", "XDG_RUNTIME_DIR", "PIPEWIRE_RUNTIME_DIR"})
            environment.insert(QString::fromLatin1(key), temp.path());
        environment.insert("PIPEWIRE_REMOTE", "matrix-test");
        environment.insert("AUDIO_MATRIX_CONFIG", path("matrix.conf"));
        writeFile(path("matrix.conf"), R"({"target.object":"alsa_output.test","second":{"target.object":"alsa_output.unused"}})");
        environment.insert("PULSE_SERVER", "unix:" + path("no-pulse"));

        auto config = serverConfig;
        for (const auto *name : {"bus_aux", "bus_media", "radio"})
            config += sinkConfig.arg(QString::fromLatin1(name));
        config += sinkConfig.arg("alsa_output.test").replace("mode = dsp", "mode = dsp monitor = true");
        config += u']';
        writeFile(path("matrix-test.conf"), config.toUtf8());
        auto &server = spawn("pipewire", {"-c", path("matrix-test.conf")});
        try {
            waitUntil([&] {
                return server.waitForFinished(0) || QFileInfo::exists(path("matrix-test"));
            }, "private PipeWire socket");
            require(server.state() != QProcess::NotRunning,
                    QStringLiteral("Private PipeWire server exited: %1").arg(QString::fromUtf8(server.readAllStandardError())));
        } catch (...) {
            stop(server);
            throw;
        }
    }

    ~Fixture() {
        if (backend && backend->state() != QProcess::NotRunning) {
            backend->closeWriteChannel();
            backend->waitForFinished(1000);
        }
        for (auto process = processes.rbegin(); process != processes.rend(); ++process)
            stop(**process);
    }

    QString path(const QString &name) const { return temp.filePath(name); }

    void command(const QString &name, const QByteArray &body) {
        writeFile(path(name), "#!/bin/sh\n" + body);
        require(QFile::setPermissions(path(name), QFileDevice::ReadOwner | QFileDevice::ExeOwner), name);
        environment.insert("PATH", temp.path() + ':' + qEnvironmentVariable("PATH"));
    }

    QProcess &spawn(const QString &program, const QStringList &args, bool writable = false) {
        auto process = std::make_unique<QProcess>();
        configure(*process, writable);
        startProcess(*process, program, args);
        processes.push_back(std::move(process));
        return *processes.back();
    }

    static void stop(QProcess &process) {
        if (process.state() == QProcess::NotRunning)
            return;
        process.terminate();
        if (!process.waitForFinished(1000)) {
            process.kill();
            process.waitForFinished(1000);
        }
    }

    QByteArray cli(const QString &program, const QStringList &args = {}) const {
        QProcess process;
        configure(process, false);
        startProcess(process, program, args);
        if (!process.waitForFinished(4000)) {
            stop(process);
            require(false, QStringLiteral("%1 timed out").arg(program));
        }
        require(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0,
                QStringLiteral("%1 %2 failed: %3").arg(program, args.join(u' '), QString::fromUtf8(process.readAllStandardError())));
        return process.readAllStandardOutput();
    }

    QProcess &play() {
        auto &app = spawn("pw-cat", {"-p", "--raw", "--target", "0", "--channels", "2", "--channel-map", "FL,FR",
                                     "-P", portProperties.arg(sender), "/dev/zero"});
        waitUntil([&] { return cli("pw-link", {"-o"}).contains((sender + ":output_FR").toUtf8()); }, "stereo output ports");
        return app;
    }

    QProcess &startDefaults() { return spawn(helper, {"defaults"}); }

    void watch() { backend = &spawn(helper, {"nodes", "watch"}, true); }

    void closeWatch() {
        backend->closeWriteChannel();
        require(backend->waitForFinished(3000) && backend->exitStatus() == QProcess::NormalExit && backend->exitCode() == 0,
                QStringLiteral("The Nodes watcher did not close cleanly"));
        backend = nullptr;
    }

    QJsonObject receive() {
        QElapsedTimer elapsed;
        elapsed.start();
        while (!backend->canReadLine()) {
            const auto timeout = 5000 - elapsed.elapsed();
            require(timeout > 0 && backend->waitForReadyRead(int(timeout)),
                    QStringLiteral("No Nodes response: %1").arg(QString::fromUtf8(backend->readAllStandardError())));
        }
        const auto line = backend->readLine();
        const auto event = QJsonDocument::fromJson(line);
        require(event.isObject(), QStringLiteral("Invalid Nodes response: %1").arg(QString::fromUtf8(line)));
        const auto response = event.object();
        require(response["error"].toString().isEmpty() && response["warning"].toString().isEmpty(),
                QStringLiteral("Nodes reported: %1").arg(QString::fromUtf8(line)));
        return response;
    }

    void checkReportedLinks(const QJsonObject &graph, const QStringList &targets) {
        QCOMPARE(graph["op"].toString(), QStringLiteral("graph"));
        ids.clear();
        for (const auto value : graph["nodes"].toArray()) {
            const auto node = value.toObject();
            ids.insert(node["node"].toString(), node["id"]);
        }
        QVERIFY(ids.contains(sender));
        auto links = graph["links"].toArray();
        QCOMPARE(links.size(), targets.size());
        for (const auto &target : targets) {
            QVERIFY(ids.contains(target));
            const auto expected = QJsonObject{{"source", ids.value(sender)}, {"target", ids.value(target)}};
            const auto found = std::find(links.begin(), links.end(), QJsonValue(expected));
            QVERIFY(found != links.end());
            links.erase(found);
        }
    }

    void checkPorts(const QStringList &targets) {
        // Inspect PipeWire's actual connections independently of the Nodes snapshot.
        QString source;
        QStringList actual;
        const auto lines = QString::fromUtf8(cli("pw-link", {"-ol"})).split(u'\n', Qt::SkipEmptyParts);
        for (const auto &line : lines) {
            if (!line.startsWith(u' '))
                source = line;
            else if (const auto arrow = line.indexOf("|->"); arrow >= 0)
                actual.append(source + " -> " + line.mid(arrow + 3).trimmed());
        }
        QStringList expected;
        for (const auto &target : targets)
            for (const auto *channel : {"FL", "FR"})
                expected.append(sender + ":output_" + channel + " -> " + target + ":playback_" + channel);
        actual.sort();
        expected.sort();
        QCOMPARE(actual, expected);
    }

    void checkRoutes(const QStringList &targets = {}) {
        checkReportedLinks(receive(), targets);
        checkPorts(targets);
    }

    void edit(const QString &target = {}, const QString &old = {}) {
        const auto token = [&](const QString &name) { return name.isEmpty() ? QJsonValue(QString{}) : ids.value(name); };
        const QJsonObject command{{"op", "edit"}, {"source", token(sender)}, {"target", token(target)}, {"old", token(old)}};
        const auto bytes = QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n';
        require(backend->write(bytes) == bytes.size() && backend->waitForBytesWritten(4000),
                QStringLiteral("Could not send Nodes edit"));
        // A monitor notification can queue a graph snapshot before the edit result.
        while (receive()["op"].toString() != QStringLiteral("result")) {}
    }
};
}

class PatchbayIntegration : public QObject {
    Q_OBJECT
    QString helper;

    template<class Test>
    void runTest(Test test) {
        try {
            Fixture fixture(helper);
            test(fixture);
        } catch (const std::exception &error) {
            QFAIL(error.what());
        }
    }

private slots:
    void initTestCase() {
        helper = QFileInfo(qEnvironmentVariable("AUDIO_MATRIX_NATIVE_HELPER")).canonicalFilePath();
        QVERIFY2(!helper.isEmpty() && QFileInfo(helper).isExecutable(), "Set AUDIO_MATRIX_NATIVE_HELPER to the built helper");
        for (const auto *tool : {"pipewire", "pw-cat", "pw-dump", "pw-link", "pw-loopback", "stdbuf"}) {
            if (QStandardPaths::findExecutable(QString::fromLatin1(tool)).isEmpty())
                QSKIP(qPrintable(QStringLiteral("Private PipeWire test requires %1").arg(QString::fromLatin1(tool))));
        }
    }

    void editAndRestore() {
        runTest([](Fixture &fixture) {
            auto &app = fixture.play();
            fixture.watch();
            fixture.checkRoutes();
            fixture.edit("radio");
            fixture.checkRoutes({"radio"});
            fixture.edit("bus_aux");
            fixture.checkRoutes({"radio", "bus_aux"});
            fixture.edit("bus_media", "bus_aux");
            fixture.checkRoutes({"radio", "bus_media"});
            fixture.edit({}, "bus_media");
            fixture.checkRoutes({"radio"});

            // A competing default reconnects a removed cable while Nodes is closed.
            fixture.closeWatch();
            fixture.stop(app);
            waitUntil([&] { return !fixture.cli("pw-link", {"-o"}).contains("sender:"); }, "application exit");
            fixture.play();
            fixture.cli("pw-link", {"sender:output_FL", "bus_media:playback_FL"});
            fixture.cli("pw-link", {"sender:output_FR", "bus_media:playback_FR"});
            fixture.watch();
            fixture.checkRoutes({"radio"});
        });
    }

    void savedMoveOverridesDefaultsWithPanelClosed() {
        runTest([](Fixture &fixture) {
            fixture.sender = "spotify";
            auto &defaults = fixture.startDefaults();
            auto &app = fixture.play();
            waitUntil([&] { return fixture.cli("pw-link", {"-ol"}).contains("bus_aux:playback_FR"); }, "default route");
            fixture.watch();
            fixture.checkRoutes({"bus_aux"});
            fixture.edit("bus_media", "bus_aux");
            fixture.checkRoutes({"bus_media"});
            fixture.closeWatch();
            fixture.stop(app);
            waitUntil([&] { return !fixture.cli("pw-link", {"-o"}).contains("spotify:"); }, "application exit");
            auto &restarted = fixture.play();
            waitUntil([&] { return fixture.cli("pw-link", {"-ol"}).contains("bus_media:playback_FR"); }, "saved route");
            fixture.checkPorts({"bus_media"});

            // Move the restored cable back to Aux. Stop the legacy default
            // so it cannot supply the Aux link during the persistence check.
            fixture.stop(defaults);
            fixture.watch();
            fixture.checkRoutes({"bus_media"});
            fixture.edit("bus_aux", "bus_media");
            fixture.checkRoutes({"bus_aux"});
            fixture.closeWatch();

            QFile saved(fixture.path("LocalAudio/Nodes.json"));
            QVERIFY(saved.open(QIODevice::ReadOnly));
            const auto rules = QJsonDocument::fromJson(saved.readAll()).array();
            QCOMPARE(rules.size(), 2);
            QJsonObject destinations;
            for (const auto &entry : rules) {
                const auto rule = entry.toObject();
                const auto name = [&](const QString &key) {
                    return QJsonDocument::fromJson(rule[key].toString().toUtf8()).array().at(2).toString();
                };
                QCOMPARE(name("source"), QStringLiteral("spotify"));
                destinations.insert(name("target"), rule["connected"]);
            }
            const QJsonObject expected{{"bus_media", false}, {"bus_aux", true}};
            QCOMPARE(destinations, expected);

            // Older channel moves could leave opposite rules with an
            // omitted stream ID followed by an explicit null ID.
            saved.close();
            QJsonArray conflicting;
            for (const auto &entry : rules) {
                auto older = entry.toObject();
                older["connected"] = !older.value("connected").toBool();
                conflicting.append(older);
                auto rule = entry.toObject();
                rule["sourceId"] = QJsonValue::Null;
                conflicting.append(rule);
            }
            writeFile(saved.fileName(), QJsonDocument(conflicting).toJson());

            // Restart the defaults helper with Spotify on Media and Nodes
            // closed. It must remove both Media links and restore only Aux.
            fixture.stop(restarted);
            waitUntil([&] { return !fixture.cli("pw-link", {"-o"}).contains("spotify:"); }, "application exit");
            fixture.play();
            for (const QString channel : {"FL", "FR"})
                fixture.cli("pw-link", {"spotify:output_" + channel, "bus_media:playback_" + channel});
            fixture.startDefaults();
            waitUntil([&] { return fixture.cli("pw-link", {"-ol"}).contains("bus_aux:playback_FR"); }, "restored Aux");
            fixture.checkPorts({"bus_aux"});
            fixture.watch();
            fixture.checkRoutes({"bus_aux"});
        });
    }

    void sharedOutputsKeepHardwareDiscovery() {
        runTest([this](Fixture &fixture) {
            // A 44.1 kHz stream feeds S/PDIF while a headset needs the
            // shared clock at 48 kHz. Record any attempt to rewrite ALSA.
            fixture.command("pw-cli", "echo \"$@\" >> hardware-writes\n");
            fixture.command("pw-dump", R"sh(
if [ "$1" = -m ]; then exec /usr/bin/pw-dump "$@"; fi
cat <<'JSON'
[
  {"type":"Node","id":1,"info":{"props":{"node.name":"alsa_output.test","media.class":"Audio/Sink",
    "node.driver-id":1,"alsa.card":99999,"alsa.device":0,"audio.channels":2},
    "params":{"EnumFormat":[{"mediaSubtype":"raw","format":"S24LE","rate":48000,"channels":2}]}}},
  {"type":"Node","id":2,"info":{"props":{"node.name":"alsa_output.unused","media.class":"Audio/Sink",
    "node.driver-id":1,"alsa.card":99999,"alsa.device":1,"audio.channels":2},
    "params":{"EnumFormat":[{"mediaSubtype":"raw","format":"S16LE","rate":{"default":48000,"alt1":44100},"channels":2}]}}},
  {"type":"Node","id":3,"info":{"state":"running","props":{"media.class":"Stream/Output/Audio"},
    "params":{"Format":[{"rate":48000}]}}},
  {"type":"Node","id":4,"info":{"state":"running","props":{"media.class":"Stream/Output/Audio"},
    "params":{"Format":[{"rate":44100}]}}},
  {"type":"Link","info":{"output-node-id":3,"input-node-id":1}},
  {"type":"Link","info":{"output-node-id":4,"input-node-id":2}}
]
JSON
)sh");
            auto &manager = fixture.spawn(helper, {"formats", "watch"});
            const auto state = fixture.path("audio-matrix-formats.json");
            waitUntil([&] { return QFileInfo::exists(state); }, "shared output negotiation");
            QFile file(state);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto outputs = QJsonDocument::fromJson(file.readAll()).object();
            QCOMPARE(outputs["alsa_output.test"].toObject()["rate"].toInt(), 48000);
            QCOMPARE(outputs["alsa_output.unused"].toObject()["rate"].toInt(), 44100);
            QVERIFY(!QFileInfo::exists(fixture.path("hardware-writes")));
            Fixture::stop(manager);
        });
    }

    void outputRate() {
        runTest([this](Fixture &fixture) {
            const auto info = [&] {
                return QJsonDocument::fromJson(fixture.cli(helper, {"formats","info","alsa_output.test"})).object();
            };
            const auto modes = info();
            QVERIFY2(!modes["rates"].toArray().isEmpty(),QJsonDocument(modes).toJson().constData());
            QVERIFY(!modes["busy"].toBool());
            auto &manager = fixture.spawn(helper, {"formats","watch"});
            const auto status = [&] {
                QFile file(fixture.path("audio-matrix-formats.json"));
                if (!file.open(QIODevice::ReadOnly)) return QJsonObject{};
                return QJsonDocument::fromJson(file.readAll()).object()["alsa_output.test"].toObject();
            };
            waitUntil([&]{ return !status().isEmpty(); },"format controller");
            fixture.play();
            fixture.cli("pw-link", {"sender:output_FL","alsa_output.test:playback_FL"});
            fixture.cli("pw-link", {"sender:output_FR","alsa_output.test:playback_FR"});
            fixture.cli(helper, {"formats","set","alsa_output.test","96000"});
            QCOMPARE(info()["selected"].toInt(),96000);
            try {
                waitUntil([&]{ return status()["mix"].toInt() == 96000; },"96 kHz graph rate");
                fixture.cli(helper, {"formats","set","alsa_output.test","0"});
                waitUntil([&]{ return status()["mix"].toInt() == 48000; },"automatic source rate");
                const auto snapshot = info();
                const auto stream = snapshot["streams"].toArray().at(0).toObject();
                QVERIFY(!stream.isEmpty());
                fixture.cli("pw-link", {"sender:output_FL","bus_media:playback_FL"});
                fixture.cli("pw-link", {"sender:output_FR","bus_media:playback_FR"});
                fixture.cli(helper, {"formats","direct","alsa_output.test", stream["token"].toString(),
                                     snapshot["token"].toString()});
                waitUntil([&]{ return status()["strict"].toBool(); },"exclusive session");
                waitUntil([&]{ return !fixture.cli("pw-link", {"-ol"}).contains("bus_media:playback_FL"); },"isolated player");
                waitUntil([&]{ return status()["message"].toString().startsWith("Bit-perfect"); },"verified direct route");
                const auto exclusive = fixture.cli("pw-link", {"-ol"});
                QVERIFY(exclusive.contains("matrix_format_0:in_FL"));
                QVERIFY(exclusive.contains("matrix_format_0:out_FR"));
                fixture.cli(helper, {"formats","exit","alsa_output.test"});
                waitUntil([&]{ return !status()["strict"].toBool(); },"release reserved output");
                waitUntil([&]{ const auto links = fixture.cli("pw-link", {"-ol"});
                    return links.contains("bus_media:playback_FL") && links.contains("alsa_output.test:playback_FR");
                },"restore previous destinations");
                fixture.cli(helper, {"formats","set","alsa_output.test","96000"});
                fixture.cli(helper, {"formats","direct","alsa_output.test", stream["token"].toString(),
                                     snapshot["token"].toString()});
                waitUntil([&]{ return status()["message"].toString().contains("Fixed rate differs"); },"strict rate mismatch");
                QVERIFY(!fixture.cli("pw-link", {"-ol"}).contains("alsa_output.test:playback_FR"));
                fixture.cli(helper, {"formats","exit","alsa_output.test"});
                waitUntil([&]{ return !status()["strict"].toBool(); },"end blocked session");
            } catch (...) {
                qWarning() << status() << info() << fixture.cli("pw-link", {"-iol"}) << manager.readAllStandardError();
                throw;
            }
        });
    }

    void nativePlaybackFilter() {
        runTest([this](Fixture &fixture) {
            const auto directory = QFileInfo(helper).absolutePath();
            const auto plugin = QFileInfo::exists(directory + "/voice.so")
                ? directory + "/voice.so" : directory + "/../lib/audio-matrix/voice.so";
            if (!QFileInfo::exists(plugin)) QSKIP("Requires the playback plugin");
            const auto config = QStringLiteral(R"(
context.properties = { support.dbus = false }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert support.* = support/libspa-support }
context.modules = [
  { name = libpipewire-module-protocol-native }
  { name = libpipewire-module-client-node }
  { name = libpipewire-module-adapter }
  { name = libpipewire-module-filter-chain args = {
      filter.graph = { nodes = [ { type = ladspa name = pre plugin = "%1" label = audio_matrix_eq
          control = { Mult = 1.0 route = 0 } } ] }
      capture.props = { node.name = filter_in node.autoconnect = false node.link-group = test-filter
        audio.channels = 8 audio.position = [ FL FR FC LFE RL RR SL SR ]
        adapter.auto-port-config = { mode = dsp position = preserve } }
      playback.props = { node.name = filter_out node.autoconnect = false node.link-group = test-filter
        audio.channels = 2 audio.position = [ FL FR ]
        adapter.auto-port-config = { mode = dsp position = preserve } }
  } }
])").arg(plugin);
            writeFile(fixture.path("filter.conf"),config.toUtf8());
            auto &chain = fixture.spawn("pipewire", {"-c",fixture.path("filter.conf")});
            const auto sample = fixture.path("marker.raw");
            const auto capture = fixture.path("capture.raw");
            // An exactly representable 24-bit pattern with a 32 kHz component.
            // A 48 kHz stage anywhere in the chain removes the marker.
            const float x = 1048577.f / 8388608.f;
            const float pattern[] = {x, -x, 0.f, 0.f, -x, x};
            writeFile(sample, QByteArray(reinterpret_cast<const char *>(pattern),sizeof pattern).repeated(360000));
            fixture.spawn("pw-cat", {"-p","--raw","--format","f32","--rate","96000","--target","0","--channels","2",
                "--channel-map","FL,FR","-P",portProperties.arg("marker"),sample});
            fixture.spawn("pw-cat", {"-r","--raw","--format","f32","--rate","96000","--target","0","--channels","2",
                "--channel-map","FL,FR","-P",portProperties.arg("capture"),capture});
            // Exercise the same background service as an installed build.
            writeFile(fixture.path("matrix.conf"),
                      QByteArray(R"({"target.object":"alsa_output.test"},{"target.object":"alsa_output.unused"},)").repeated(4));
            fixture.startDefaults();
            try {
                waitUntil([&] { const auto ports = fixture.cli("pw-link", {"-io"});
                    return ports.contains("filter_in:input_FL") && ports.contains("filter_out:output_FR") &&
                        ports.contains("marker:output_FR") && ports.contains("capture:input_FR");
                }, "playback filter ports");
                for (const QString ear : {"FL","FR"}) {
                    fixture.cli("pw-link", {"marker:output_" + ear,"filter_in:input_" + ear});
                    fixture.cli("pw-link", {"filter_out:output_" + ear,"alsa_output.test:playback_" + ear});
                    fixture.cli("pw-link", {"alsa_output.test:monitor_" + ear,"capture:input_" + ear});
                }
                const auto expected = QByteArray(reinterpret_cast<const char *>(pattern),sizeof pattern).repeated(256);
                auto captured = [&](qint64 start) {
                    QFile file(capture);
                    if (!file.open(QIODevice::ReadOnly)) return false;
                    if (!file.seek(std::max(start,file.size()-65536))) return false;
                    return file.readAll().contains(expected);
                };
                waitUntil([&]{ return captured(0); }, "automatic 24-bit / 96 kHz playback through the filter");
                const auto info = QJsonDocument::fromJson(
                    fixture.cli(helper, {"formats","info","alsa_output.test"})).object();
                QCOMPARE(info["selected"].toInt(), 0);
                QString token;
                for (const auto &value : info["streams"].toArray())
                    if (value.toObject()["name"].toString() == "marker")
                        token = value.toObject()["token"].toString();
                QVERIFY(!token.isEmpty());
                fixture.cli(helper, {"formats","direct","alsa_output.test",token,info["token"].toString()});
                waitUntil([&]{
                    QFile file(fixture.path("audio-matrix-formats.json"));
                    if (!file.open(QIODevice::ReadOnly)) return false;
                    const auto state = QJsonDocument::fromJson(file.readAll()).object()["alsa_output.test"].toObject();
                    return state["message"].toString().startsWith("Bit-perfect") && state["mix"].toInt() == 96000;
                }, "verified direct 96 kHz route");
                const auto after = QFileInfo(capture).size() + 65536;
                waitUntil([&]{ return captured(after); }, "unaltered direct 24-bit / 96 kHz samples");
                fixture.cli(helper, {"formats","exit","alsa_output.test"});
                waitUntil([&]{ return fixture.cli("pw-link", {"-ol"}).contains("filter_in:input_FL"); },
                          "restored filter route");
            } catch (...) {
                QFile state(fixture.path("audio-matrix-formats.json"));
                if (state.open(QIODevice::ReadOnly)) qWarning() << state.readAll();
                for (const auto &entry : QJsonDocument::fromJson(fixture.cli("pw-dump", {"-N"})).array()) {
                    const auto object = entry.toObject();
                    const auto info = object["info"].toObject();
                    const auto properties = info["props"].toObject();
                    if (!object["type"].toString().endsWith(":Node")) continue;
                    qWarning() << properties["node.name"] << object["id"] << properties["node.driver-id"]
                               << info["state"] << info["params"].toObject()["Format"];
                }
                qWarning() << chain.readAllStandardError() << fixture.cli("pw-link", {"-iol"});
                throw;
            }
        });
    }

    void downmixCenterSignal() {
        runTest([](Fixture &fixture) {
            const auto stereo = fixture.path("stereo.raw");
            const auto dialogue = fixture.path("dialogue.raw");
            // Send sound on the center speaker alone, then inspect both recorded channels.
            std::array<qint16, 128 * 8> tone{};
            for (int frame = 0; frame < 128; ++frame)
                tone[frame * 8 + 2] = frame < 64 ? 12000 : -12000;
            writeFile(dialogue, QByteArray(reinterpret_cast<const char *>(tone.data()), sizeof tone).repeated(1500));
            fixture.spawn("pw-cat", {"-p", "--raw", "--target", "0", "--channels", "8", "--channel-map",
                                     "FL,FR,FC,LFE,RL,RR,SL,SR", "-P", portProperties.arg("sender"), dialogue});
            fixture.spawn("pw-cat", {"-r", "--raw", "--target", "0", "--channels", "2", "--channel-map",
                                     "FL,FR", "-P", portProperties.arg("receiver"), stereo});
            waitUntil([&] {
                return fixture.cli("pw-link", {"-o"}).contains("sender:output_SR") &&
                       fixture.cli("pw-link", {"-i"}).contains("receiver:input_FR");
            }, "downmix ports");
            fixture.watch();
            fixture.checkRoutes();
            fixture.edit("receiver");
            const auto graph = fixture.receive();
            fixture.checkReportedLinks(graph, {"receiver"});
            for (const auto node : graph["nodes"].toArray())
                QVERIFY(!node.toObject()["node"].toString().startsWith("matrix_patch_"));

            waitUntil([&] { return QFileInfo(stereo).size() >= 65536; }, "recorded samples");
            QFile file(stereo);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto samples = file.read(65536);
            QCOMPARE(samples.size(), 65536);
            qint16 maximum = 0;
            for (qsizetype offset = 0; offset < samples.size(); offset += 2 * sizeof(qint16)) {
                qint16 frame[2];
                std::memcpy(frame, samples.constData() + offset, sizeof frame);
                QCOMPARE(frame[0], frame[1]);
                maximum = std::max(maximum, frame[0]);
            }
            QVERIFY(maximum > 500);
            fixture.edit({}, "receiver");
            fixture.checkReportedLinks(fixture.receive(), {});
            waitUntil([&] { return !fixture.cli("pw-link", {"-io"}).contains("matrix_patch_"); }, "converter cleanup");
        });
    }

    void video() {
        runTest([](Fixture &fixture) {
            try {
                fixture.cli("gst-launch-1.0", {"--version"});
                for (const auto *plugin : {"videotestsrc", "pipewiresink", "pipewiresrc"})
                    fixture.cli("gst-inspect-1.0", {QString::fromLatin1(plugin)});
            } catch (const std::exception &) {
                QSKIP("Optional GStreamer test source or PipeWire plugin unavailable");
            }
            const auto caps = QStringLiteral("video/x-raw,width=480,height=240,format=RGB,framerate=12/1");
            fixture.spawn("gst-launch-1.0", {"-q", "videotestsrc", "is-live=true", "!", caps, "!", "pipewiresink",
                                            "mode=provide", "stream-properties=props,node.name=sender"});
            fixture.spawn("gst-launch-1.0", {"-q", "pipewiresrc", "stream-properties=props,node.name=receiver",
                                            "!", caps, "!", "fakesink"});
            waitUntil([&] {
                return fixture.cli("pw-link", {"-o"}).contains("sender:") && fixture.cli("pw-link", {"-i"}).contains("receiver:");
            }, "video ports");
            fixture.watch();
            fixture.checkRoutes();
            fixture.edit("receiver");
            fixture.checkReportedLinks(fixture.receive(), {"receiver"});
            const auto dump = QJsonDocument::fromJson(fixture.cli("pw-dump"));
            QVERIFY(dump.isArray());
            int links = 0;
            for (const auto object : dump.array()) {
                const auto item = object.toObject();
                if (!item["type"].toString().endsWith(":Link"))
                    continue;
                ++links;
                const auto info = item["info"].toObject();
                QCOMPARE(info["format"].toObject()["mediaType"].toString(), QStringLiteral("video"));
                QCOMPARE(info["state"].toString(), QStringLiteral("active"));
            }
            QCOMPARE(links, 1);
            fixture.edit({}, "receiver");
            fixture.checkReportedLinks(fixture.receive(), {});
        });
    }
};

QTEST_GUILESS_MAIN(PatchbayIntegration)
#include "patchbay_integration.moc"
