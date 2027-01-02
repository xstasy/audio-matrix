#include "../src/helpers/common.h"
#include "../src/helpers/mic_path.h"
#include "../src/helpers/nodes_engine.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtTest>
#include <algorithm>
#include <memory>

using namespace Matrix;

namespace {
const QStringList stereo{"FL", "FR"};
const QStringList surround{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};

QJsonObject object(const QString &type, qint64 id, const QJsonObject &props) {
    return {{"type", "PipeWire:Interface:" + type}, {"id", id}, {"info", QJsonObject{{"props", props}}}};
}

QJsonArray endpoint(qint64 id, const QString &name, const QString &mediaClass, const QString &direction,
                    const QStringList &roles, QJsonObject props = {}) {
    props.insert("node.name", name);
    props.insert("media.class", mediaClass);
    if (!props.contains("object.serial"))
        props.insert("object.serial", 1000 + id);
    QJsonArray result{object("Node", id, props)};
    for (qsizetype i = 0; i < roles.size(); ++i) {
        QJsonObject port{{"node.id", id}, {"port.direction", direction},
                         {"port.name", (direction == "out" ? "output_" : "input_") + roles[i]},
                         {"object.serial", id * 1000 + i}};
        if (roles[i] == "video" || roles[i] == "midi")
            port.insert("format.dsp", roles[i]);
        else
            port.insert("audio.channel", roles[i]);
        result.append(object("Port", id * 10 + i, port));
    }
    return result;
}

void append(QJsonArray &graph, const QJsonArray &objects) {
    for (const auto &value : objects)
        graph.append(value);
}

QJsonObject withState(QJsonObject entry, const QString &state, const QString &error = {}) {
    auto info = entry["info"].toObject();
    info["state"] = state;
    if (!error.isEmpty()) info["error"] = error;
    entry["info"] = info;
    return entry;
}

QJsonObject cable(qint64 from, qint64 to, const QString &state = "active") {
    return {{"type", "PipeWire:Interface:Link"},
            {"info", QJsonObject{{"output-port-id", from}, {"input-port-id", to}, {"state", state}}}};
}

NodePair linkPair(const QJsonObject &entry) {
    const auto info = entry["info"].toObject();
    return {info["output-port-id"].toInteger(), info["input-port-id"].toInteger()};
}

QString fixtureFile(const QString &name) {
    return QDir(qEnvironmentVariable("MATRIX_TEST_GRAPH_DIR")).filePath(name);
}

QJsonArray graphSnapshot() {
    return parseJson(readText(fixtureFile("graph.json")).toUtf8()).array();
}

void setGraph(const QJsonArray &graph) {
    writeText(fixtureFile("graph.json"), QString::fromUtf8(QJsonDocument(graph).toJson()));
}

NodePairs physicalLinks() {
    NodePairs result;
    for (const auto &entry : graphSnapshot()) {
        const auto obj = entry.toObject();
        if (obj["type"] == QJsonValue("PipeWire:Interface:Link"))
            result.insert(linkPair(obj));
    }
    return result;
}

// The fixture executable also stands in for the audio commands. Each
// operation updates the same temporary graph so verification sees real changes.
int fixtureCommand(const QString &program, const QStringList &args) {
    if (program == "pw-dump") {
        QTextStream(stdout) << readText(fixtureFile("graph.json"));
        return 0;
    }
    if (program == "pw-link" && args == QStringList{"-mioIl"}) {
        writeText(fixtureFile("monitor.pid"), QString::number(QCoreApplication::applicationPid()));
        return QCoreApplication::exec();
    }
    if (program == "pactl" && args == QStringList{"get-default-sink"}) {
        QTextStream(stdout) << "bus_game\n";
        return 0;
    }

    QFile log(fixtureFile("operations"));
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append))
        return 1;
    QTextStream(&log) << program << ' ' << args.join(' ') << '\n';

    auto graph = graphSnapshot();
    if (program == "pw-cli" && args.size() == 2 && args.front() == "destroy") {
        const auto id = args.back().toLongLong();
        for (qsizetype i = graph.size(); i-- > 0;) {
            if (graph[i].toObject()["id"].toInteger() == id)
                graph.removeAt(i);
        }
    } else if (program == "pw-link" && (args.size() == 2 || args.size() == 3)) {
        const auto from = args[args.size() - 2].toLongLong();
        const auto to = args.back().toLongLong();
        if (args.size() == 2) {
            graph.append(cable(from, to, qEnvironmentVariable("MATRIX_TEST_LINK_STATE")));
        } else {
            for (qsizetype i = graph.size(); i-- > 0;) {
                if (linkPair(graph[i].toObject()) == NodePair{from, to})
                    graph.removeAt(i);
            }
        }
        const auto failedSave = qEnvironmentVariable("MATRIX_TEST_FAIL_SAVE");
        if (!failedSave.isEmpty() && !QDir().mkpath(failedSave))
            return 1;
    } else {
        return 1;
    }
    setGraph(graph);
    if (args.join(' ') == qEnvironmentVariable("MATRIX_TEST_FAIL_LINK")) {
        QTextStream(stderr) << "Driver error after applying link change\n";
        return 1;
    }
    return 0;
}

class Watch {
    QProcess process;
public:
    Watch() {
        process.start(qEnvironmentVariable("AUDIO_MATRIX_NATIVE_HELPER"), {"nodes", "watch"});
        if (!process.waitForStarted())
            throw Error(process.errorString());
    }
    ~Watch() {
        process.closeWriteChannel();
        if (!process.waitForFinished(3000)) {
            process.kill();
            process.waitForFinished(3000);
        }
    }
    QJsonObject next(const QString &operation = "graph") {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 5000) {
            if (!process.canReadLine() && !process.waitForReadyRead(5000 - timer.elapsed()))
                break;
            if (!process.canReadLine())
                continue;
            const auto result = parseJson(process.readLine()).object();
            if (result["op"] == QJsonValue(operation))
                return result;
        }
        throw Error(QStringLiteral("Timed out waiting for Nodes %1: %2").arg(operation,
                    QString::fromUtf8(process.readAllStandardError())));
    }
    void send(const QByteArray &commands) {
        process.write(commands);
        if (!process.waitForBytesWritten(3000))
            throw Error(process.errorString());
    }
    QJsonObject edit(const QString &from, const QString &to, const QString &old = {}) {
        const QJsonObject command{{"op", "edit"}, {"source", from}, {"target", to}, {"old", old}};
        send(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n');
        return next("result");
    }
};

QJsonObject byName(const QJsonObject &event, const QString &name) {
    for (const auto &entry : event["nodes"].toArray()) {
        const auto node = entry.toObject();
        if (node["node"] == QJsonValue(name))
            return node;
    }
    return {};
}

QJsonObject nodesSnapshot(const QJsonArray &objects) {
    QProcess helper;
    helper.start(qEnvironmentVariable("AUDIO_MATRIX_NATIVE_HELPER"), {"nodes", "snapshot", "-"});
    if (!helper.waitForStarted())
        throw Error(helper.errorString());
    helper.write(QJsonDocument(objects).toJson(QJsonDocument::Compact));
    helper.closeWriteChannel();
    if (!helper.waitForFinished(5000) || helper.exitStatus() != QProcess::NormalExit || helper.exitCode())
        throw Error(QStringLiteral("Nodes snapshot failed: ") + QString::fromUtf8(helper.readAllStandardError()));
    return parseJson(helper.readAllStandardOutput()).object();
}

QJsonArray fluxerPlayers(const QString &name = "Fluxer (Audio Matrix)", QJsonObject changes = {}) {
    QJsonArray graph{QJsonObject{{"type", "PipeWire:Interface:Core"}, {"id", 0},
                                 {"info", QJsonObject{{"cookie", "fixture"}}}}};
    QJsonObject props{{"application.name", name}, {"application.process.binary", "fluxer"},
                      {"application.process.id", "1234"}, {"media.name", "Playback"}, {"client.id", 11}};
    append(graph, endpoint(1, name, "Stream/Output/Audio", "out", stereo, props));
    // Electron may create a second Pulse client and set a target on just one
    // stream. The actual links, not the target hint, determine its destinations.
    props.insert("client.id", 12);
    props.insert("target.object", "bus_chat");
    for (auto it = changes.constBegin(); it != changes.constEnd(); ++it)
        props.insert(it.key(), it.value());
    append(graph, endpoint(2, name, "Stream/Output/Audio", "out", stereo, props));
    append(graph, endpoint(3, "bus_chat", "Audio/Sink", "in", stereo));
    append(graph, endpoint(4, "bus_game", "Audio/Sink", "in", stereo));
    for (const auto &[from, to] : NodePairs{{10, 30}, {11, 31}, {20, 30}, {21, 31}})
        graph.append(cable(from, to));
    return graph;
}

QJsonArray spotifyRoutes(qint64 spotify = 1) {
    auto graph = endpoint(spotify, "spotify", "Stream/Output/Audio", "out", {"FL"});
    append(graph, endpoint(2, "bus_aux", "Audio/Sink", "in", {"FL"}));
    append(graph, endpoint(3, "bus_media", "Audio/Sink", "in", {"FL"}));
    append(graph, endpoint(4, "xaudioiv", "Audio/Sink", "in", {"FL"}));
    graph.append(cable(spotify * 10, 20));
    graph.append(cable(spotify * 10, 40));
    return graph;
}

template<typename Operation>
QString errorFrom(Operation operation) {
    try {
        operation();
    } catch (const Error &error) {
        return QString::fromUtf8(error.what());
    }
    return {};
}
}

class RoutingRules : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> temp;
    QMap<QByteArray, QByteArray> environment;

    QString rulesFile() const { return temp->filePath("LocalAudio/Nodes.json"); }
    void setRules(const QJsonArray &rules) {
        QVERIFY(QDir().mkpath(QFileInfo(rulesFile()).absolutePath()));
        writeText(rulesFile(), QString::fromUtf8(QJsonDocument(rules).toJson()));
    }

    void set(const QByteArray &name, const QByteArray &value) {
        environment.insert(name, qgetenv(name));
        qputenv(name, value);
    }

private slots:
    void init() {
        temp = std::make_unique<QTemporaryDir>();
        QVERIFY(temp->isValid());
        QVERIFY(QFileInfo(qEnvironmentVariable("AUDIO_MATRIX_NATIVE_HELPER")).isExecutable());
        for (const auto *name : {"pw-dump", "pw-link", "pw-cli", "pactl"})
            QVERIFY(QFile::link(QCoreApplication::applicationFilePath(), temp->filePath(name)));
        const auto path = QFile::encodeName(temp->path());
        set("PATH", path + ':' + qgetenv("PATH"));
        set("XDG_CONFIG_HOME", path);
        set("XDG_RUNTIME_DIR", path);
        set("AUDIO_MATRIX_CONFIG", QFile::encodeName(temp->filePath("matrix.conf")));
        set("MATRIX_TEST_GRAPH_DIR", path);
        set("MATRIX_TEST_LINK_STATE", "active");
        set("MATRIX_TEST_FAIL_LINK", QByteArray{});
        set("MATRIX_TEST_FAIL_SAVE", QByteArray{});
    }

    void cleanup() {
        for (auto it = environment.cbegin(); it != environment.cend(); ++it) {
            if (it.value().isNull())
                qunsetenv(it.key());
            else
                qputenv(it.key(), it.value());
        }
        environment.clear();
        temp.reset();
    }

    void hiddenNodesReleasesMonitorAndResumesSafely() {
        auto graph = spotifyRoutes();
        append(graph, endpoint(5, "spotify", "Stream/Output/Audio", "out", {"FL"}));
        append(graph, endpoint(6, "player", "Stream/Output/Audio", "out", {"FL"}));
        setGraph(graph);
        const auto snapshot = nodesSnapshot(graph);
        setRules({QJsonObject{{"source", byName(snapshot, "spotify")["key"]},
                              {"target", byName(snapshot, "bus_media")["key"]}, {"connected", true}}});
        Watch watch;
        const auto visible = watch.next();
        QVERIFY(visible["warning"].toString().contains("identified safely"));
        const auto pidFile = fixtureFile("monitor.pid");
        QTRY_VERIFY(QFileInfo::exists(pidFile));
        const auto pid = readText(pidFile);

        // Switching tabs immediately after a drop must finish that edit first.
        const QJsonObject edit{{"op", "edit"}, {"source", byName(visible, "player")["id"]},
                               {"target", byName(visible, "bus_aux")["id"]}, {"old", ""}};
        watch.send(QJsonDocument(edit).toJson(QJsonDocument::Compact) + "\n{\"op\":\"pause\"}\n");
        QVERIFY(watch.next("result")["error"].toString().isEmpty());
        watch.next("paused");
        QVERIFY(!QFileInfo::exists("/proc/" + pid));
        QVERIFY(physicalLinks().contains({60, 20}));

        // One duplicate disappeared. The surviving stream is still ambiguous.
        setGraph(spotifyRoutes());
        watch.send("{\"op\":\"resume\"}\n");
        const auto resumed = watch.next();
        QTRY_VERIFY(readText(pidFile) != pid);
        QVERIFY(byName(resumed, "player").isEmpty());
        QVERIFY(resumed["warning"].toString().contains("identified safely"));
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}, {10, 40}}));
    }

    void mapsSpeakerRolesAndMono() {
        const auto check = [&](const QStringList &from, const QStringList &to, const NodePairs &links,
                               const QJsonObject &props = {}) {
            auto graph = endpoint(1, "playback", "Stream/Output/Audio", "out", from, props);
            append(graph, endpoint(2, "sink", "Audio/Sink", "in", to));
            setGraph(graph);
            const auto edited = editLinks(graph, 1, 2);
            QCOMPARE(patchState(edited, 1, 2, "audio"), PatchState::Complete);
            QCOMPARE(physicalLinks(), links);
        };
        auto reversed = surround;
        std::reverse(reversed.begin(), reversed.end());
        check(surround, reversed, {{10, 27}, {11, 26}, {12, 25}, {13, 24}, {14, 23}, {15, 22}, {16, 21}, {17, 20}});
        check(surround.mid(0, 6), surround.mid(0, 4) + QStringList{"SL", "SR"},
              {{10, 20}, {11, 21}, {12, 22}, {13, 23}, {14, 24}, {15, 25}});
        check({"MONO"}, stereo, {{10, 20}, {10, 21}});
        check({"MONO"}, surround, {{10, 22}});
        check({"AUX0", "AUX1", "AUX2", "AUX3", "AUX4", "AUX5"}, surround,
              {{10, 20}, {11, 21}, {12, 26}, {13, 27}, {14, 22}, {15, 23}},
              {{"audio.position", "[ FL FR SL SR FC LFE ]"}});
    }

    void rejectsAmbiguousAndIncompatibleLayouts() {
        auto graph = endpoint(1, "playback", "Stream/Output/Audio", "out", {"FL", "FL"});
        append(graph, endpoint(2, "speaker", "Audio/Sink", "in", stereo));
        append(graph, endpoint(3, "screen", "Stream/Input/Video", "in", {"video"}));
        setGraph(graph);
        QCOMPARE(errorFrom([&] { editLinks(graph, 1, 2); }),
                 QStringLiteral("Unrecognized or ambiguous speaker layout"));
        QCOMPARE(errorFrom([&] { editLinks(graph, 1, 3, 0, "video"); }),
                 QStringLiteral("Incompatible media types"));
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void movesOnlyTheSelectedCableAndRepairsMissingChannels() {
        auto graph = endpoint(1, "sender", "Stream/Output/Audio", "out", stereo + QStringList{"midi"});
        append(graph, endpoint(2, "old", "Audio/Sink", "in", stereo + QStringList{"midi"}));
        append(graph, endpoint(3, "new", "Audio/Sink", "in", stereo));
        append(graph, endpoint(4, "other", "Audio/Sink", "in", stereo));
        for (const auto &[from, to] : NodePairs{{10, 20}, {12, 22}, {10, 40}, {11, 41}})
            graph.append(cable(from, to));
        setGraph(graph);
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsLinks);
        const auto repaired = editLinks(graph, 1, 2);
        QCOMPARE(patchState(repaired, 1, 2, "audio"), PatchState::Complete);
        QCOMPARE(readText(fixtureFile("operations")), QStringLiteral("pw-link 11 21\n"));
        editLinks(repaired, 1, 2);
        QCOMPARE(readText(fixtureFile("operations")), QStringLiteral("pw-link 11 21\n"));

        const auto moved = editLinks(repaired, 1, 3, 2);
        QCOMPARE(connections(moved), (NodePairs{{1, 3}, {1, 4}}));
        QCOMPARE(physicalLinks(), (NodePairs{{12, 22}, {10, 30}, {11, 31}, {10, 40}, {11, 41}}));
        editLinks(moved, 1, 0, 3);
        QCOMPARE(physicalLinks(), (NodePairs{{12, 22}, {10, 40}, {11, 41}}));
    }

    void rollsBackFailedAdditionAndRemoval() {
        auto graph = endpoint(1, "sender", "Stream/Output/Audio", "out", stereo);
        append(graph, endpoint(2, "old", "Audio/Sink", "in", stereo));
        append(graph, endpoint(3, "new", "Audio/Sink", "in", stereo));
        graph.append(cable(10, 20));
        graph.append(cable(11, 21));
        for (const auto *failure : {"11 31", "-d 10 20"}) {
            setGraph(graph);
            qputenv("MATRIX_TEST_FAIL_LINK", failure);
            QVERIFY(errorFrom([&] { editLinks(graph, 1, 3, 2); }).contains("Driver error after applying link change"));
            QCOMPARE(physicalLinks(), (NodePairs{{10, 20}, {11, 21}}));
        }
    }

    void pausedPlaybackVerifiesEveryChannel() {
        auto graph = endpoint(1, "spotify", "Stream/Output/Audio", "out", surround);
        graph[0] = withState(graph.first().toObject(), "idle");
        append(graph, endpoint(2, "bus_aux", "Audio/Sink", "in", surround));
        setGraph(graph);
        qputenv("MATRIX_TEST_LINK_STATE", "init");
        // A new cable can stay in init until the application resumes.
        graph = editLinks(graph, 1, 2);
        QCOMPARE(physicalLinks().size(), 8);
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::Complete);
        graph[0] = withState(graph.first().toObject(), "suspended");
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::Complete);
        graph[graph.size() - 1] = withState(graph.last().toObject(), "init", "Driver error");
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsLinks);
        graph[graph.size() - 1] = cable(17, 27, "error");
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsLinks);
        graph.removeLast();
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsLinks);
        setGraph(graph);
        QCOMPARE(patchState(editLinks(graph, 1, 2), 1, 2, "audio"), PatchState::Complete);
        QCOMPARE(physicalLinks().size(), 8);

        graph = graphSnapshot();
        graph[0] = endpoint(1, "spotify", "Stream/Output/Audio", "out", surround).first();
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsLinks); // Unknown state
        graph[0] = withState(endpoint(1, "mic", "Audio/Source", "out", surround).first().toObject(), "idle");
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsLinks);
    }

    void onlyAcceptACompleteProcessedMicChain() {
        MicPath graph;
        using Path = MicPath::Path;
        graph.nodes = {{1, {"matrix_mic_processed", 7}}, {2, {"ee_sie_pitch", 8}},
                       {3, {"ee_sie_output_level", 8}}, {4, {"easyeffects_source", 8}},
                       {5, {"voice_out", 9}}};
        const auto output = graph.find(MicPath::outputLevel);
        QCOMPARE(output, 3u);
        QCOMPARE(graph.path(1, output), Path::Idle);
        graph.edges = {{1, {1, 2, 10, 20, true}}, {2, {1, 2, 10, 21, true}},
                       {3, {2, 3, 22, 30, true}}, {4, {2, 3, 23, 31, false}}};
        QCOMPARE(graph.path(1, output), Path::Starting);
        graph.edges[4].active = true;
        QCOMPARE(graph.path(1, output), Path::Ready);
        graph.nodes.remove(4);
        QCOMPARE(graph.path(1, output), Path::Ready);
        graph.nodes[2].client = 99;
        QCOMPARE(graph.path(1, output), Path::Wrong);
        graph.nodes[2].client = 8;
        for (const quint32 source : {3u, 5u, 100u}) { // Cycle, Voice Mic, unrelated input.
            graph.edges[1].from = graph.edges[2].from = source;
            QCOMPARE(graph.path(1, output), Path::Wrong);
        }
    }

    void savedVoiceMicReturnsToOpenRecorder() {
        auto graph = endpoint(1, "voice_out", "Audio/Source", "out", {"MONO"});
        append(graph, endpoint(2, "Fluxer (Audio Matrix)", "Stream/Input/Audio", "in", {"MONO"},
                               {{"application.process.binary", "fluxer"}, {"target.object", "voice_out"}}));
        append(graph, endpoint(3, "alsa_input.maxwell", "Audio/Source", "out", {"MONO"}));
        append(graph, endpoint(4, "alsa_input.other", "Audio/Source", "out", {"MONO"}));
        const auto snapshot = nodesSnapshot(graph);
        const auto key = [&](const QString &name) { return byName(snapshot, name).value("key"); };
        const auto recorder = key("Fluxer (Audio Matrix)");
        const QJsonObject voice{{"source", key("voice_out")}, {"target", recorder}, {"connected", true}};
        const QJsonObject raw{{"source", key("alsa_input.maxwell")}, {"target", recorder}, {"connected", false}};
        setRules({voice, raw});
        const auto saved = readText(rulesFile());
        SavedRoutePolicy policy;
        graph.append(cable(10, 20));
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(policy.seen.size(), 1);

        // A manual move in another mixer must not turn into two live inputs.
        graph[graph.size() - 1] = cable(40, 20);
        setGraph(graph);
        synchronizeRoutes(policy);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{40, 20}}));

        // The session manager switched to the newly published device. Both
        // ends of the original cable still have exactly the same ports.
        graph[graph.size() - 1] = cable(30, 20);
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}}));
        synchronizeRoutes(policy);
        QCOMPARE(readText(fixtureFile("operations")), QStringLiteral("pw-link -d 30 20\npw-link 10 20\n"));
        QCOMPARE(readText(rulesFile()), saved);

        auto disconnected = voice;
        disconnected["connected"] = false;
        setRules({disconnected, raw});
        synchronizeRoutes(policy);
        synchronizeRoutes(policy);
        QVERIFY(physicalLinks().isEmpty());
    }

    void missedMicEventOnlyRepairsAnOrphanedSavedRecorder() {
        auto graph = endpoint(1, "voice_out", "Audio/Source", "out", {"MONO"});
        append(graph, endpoint(2, "call", "Stream/Input/Audio", "in", {"MONO"},
                               {{"target.object", "voice_out"}}));
        append(graph, endpoint(3, "other", "Stream/Input/Audio", "in", {"MONO"}));
        append(graph, endpoint(4, "alsa_input.other", "Audio/Source", "out", {"MONO"}));
        const auto snapshot = nodesSnapshot(graph);
        const auto rule = [&](const QString &name) {
            return QJsonObject{{"source", byName(snapshot, "voice_out")["key"]},
                               {"target", byName(snapshot, name)["key"]}, {"connected", true}};
        };
        SavedRoutePolicy policy;
        setGraph(graph);
        setRules({rule("other")});
        recoverVoiceRecorders(policy, graph);
        QVERIFY(physicalLinks().isEmpty());
        setRules({rule("call"), rule("other")});
        auto moved = graph;
        moved.append(cable(40, 20));
        setGraph(moved);
        recoverVoiceRecorders(policy, moved);
        QCOMPARE(physicalLinks(), (NodePairs{{40, 20}}));
        setGraph(graph);
        recoverVoiceRecorders(policy, graph);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}}));
        QCOMPARE(readText(fixtureFile("operations")), QStringLiteral("pw-link 10 20\n"));
    }

    void pausedSavedRouteRechecksOnResume() {
        auto graph = endpoint(1, "spotify", "Stream/Output/Audio", "out", surround);
        graph[0] = withState(graph.first().toObject(), "idle");
        append(graph, endpoint(2, "bus_aux", "Audio/Sink", "in", surround));
        for (int i = 0; i < 8; ++i) graph.append(cable(10 + i, 20 + i, "init"));
        setGraph(graph);
        const auto snapshot = Watch().next();
        setRules({QJsonObject{{"source", byName(snapshot, "spotify")["key"]},
                              {"target", byName(snapshot, "bus_aux")["key"]}, {"connected", true}}});
        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        QVERIFY(policy.failures.isEmpty());
        QVERIFY(!policy.retryAt);
        QVERIFY(policy.seen.isEmpty());
        QVERIFY(Watch().next()["warning"].toString().isEmpty());

        // Node and port IDs are unchanged. A stuck link now merits a warning.
        graph[0] = withState(graph.first().toObject(), "running");
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(policy.failures.size(), 1);
        QVERIFY(policy.retryAt);
        for (int i = 0; i < 8; ++i) graph[graph.size() - 8 + i] = cable(10 + i, 20 + i);
        setGraph(graph);
        synchronizeRoutes(policy);
        QVERIFY(policy.failures.isEmpty());
        QVERIFY(!policy.retryAt);
        QCOMPARE(policy.seen.size(), 1);
        // The app can pause and get a fresh set of links on the same ports.
        graph[0] = withState(graph.first().toObject(), "idle");
        graph[graph.size() - 1] = cable(17, 27, "init");
        setGraph(graph);
        synchronizeRoutes(policy);
        QVERIFY(policy.failures.isEmpty());
        QVERIFY(policy.seen.isEmpty());
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void incompleteBusPreservesPlayersAndMonitorRoutes() {
        auto graph = endpoint(1, "spotify", "Stream/Output/Audio", "out", surround);
        append(graph, endpoint(2, "bus_media", "Audio/Sink", "in", surround));
        auto channels = surround;
        channels.removeAll("FR");
        channels.removeAll("LFE");
        append(graph, endpoint(3, "bus_aux", "Audio/Sink", "in", channels,
                               {{"audio.matrix.owner", "audio-matrix"}, {"audio.channels", 8},
                                {"factory.name", "support.null-audio-sink"}}));
        for (int i = 0; i < 8; ++i) graph.append(cable(10 + i, 20 + i));
        append(graph, endpoint(4, "other", "Stream/Output/Audio", "out", stereo));
        append(graph, endpoint(5, "recorder", "Stream/Input/Audio", "in", stereo));
        graph.append(object("Port", 38, {{"node.id", 3}, {"port.direction", "out"},
                                          {"audio.channel", "FL"}, {"port.name", "monitor_FL"}}));
        for (const auto &occupied : {cable(40, 30), cable(38, 50)}) {
            auto busy = graph;
            busy.append(occupied);
            setGraph(busy);
            QVERIFY(errorFrom([&] { editLinks(busy, 1, 3, 2); }).contains("in use"));
            QCOMPARE(graphSnapshot(), busy);
            QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
        }
    }

    void savedRouteWaitsForPlayersAndRecordersWithoutSpendingRetries() {
        auto graph = endpoint(1, "discord", "Stream/Output/Audio", "out", surround);
        append(graph, endpoint(2, "bus_chat", "Audio/Sink", "in", {"FL", "FR", "FC", "LFE", "RR", "SR"},
                               {{"audio.matrix.owner", "audio-matrix"}, {"audio.channels", 8},
                                {"factory.name", "support.null-audio-sink"}}));
        graph.append(object("Port", 28, {{"node.id", 2}, {"port.direction", "out"},
                                        {"audio.channel", "FL"}, {"port.name", "monitor_FL"}}));
        append(graph, endpoint(3, "voice", "Stream/Output/Audio", "out", stereo));
        append(graph, endpoint(4, "recorder", "Stream/Input/Audio", "in", stereo));
        append(graph, endpoint(5, "bus_chat_maxwell_in", "Stream/Input/Audio", "in", stereo));
        graph.append(cable(28, 50)); // A normal mixer send can follow recreated ports.
        QCOMPARE(patchState(graph, 1, 2, "audio"), PatchState::NeedsPorts);
        setGraph(graph);
        const auto snapshot = Watch().next();
        const QJsonArray rules{QJsonObject{{"source", byName(snapshot, "discord")["key"]},
                                          {"target", byName(snapshot, "bus_chat")["key"]}, {"connected", true}}};
        setRules(rules);

        SavedRoutePolicy policy;
        for (const auto &blocker : {cable(30, 20), cable(28, 40)}) {
            auto busy = graph;
            busy.append(blocker);
            setGraph(busy);
            for (int i = 0; i < 4; ++i) synchronizeRoutes(policy);
            QVERIFY(policy.failures.isEmpty());
            QVERIFY(!policy.retryAt);
            QVERIFY(policy.seen.isEmpty());
            QVERIFY(Watch().next()["warning"].toString().contains("Waiting for bus_chat"));
            QCOMPARE(graphSnapshot(), busy);
        }
        // Removing the rule while waiting must cancel the repair.
        writeText(rulesFile(), "[]");
        setGraph(graph);
        synchronizeRoutes(policy);
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
        QVERIFY(Watch().next()["warning"].toString().isEmpty());
    }

    void refusesReusedPortAndUnownedConverter() {
        auto before = endpoint(1, "sender", "Stream/Output/Audio", "out", stereo);
        append(before, endpoint(2, "sink", "Audio/Sink", "in", stereo));
        before.append(cable(10, 20));
        before.append(cable(11, 21));
        auto now = before;
        now.replace(1, object("Port", 10, {{"node.id", 1}, {"port.name", "output_FL"}, {"object.serial", 750}}));
        const auto converter = now.size();
        append(now, endpoint(3, "matrix_patch_1001_1002_in", "Audio/Sink", "in", stereo));
        setGraph(now);
        QCOMPARE(errorFrom([&] { editLinks(before, 1, 0, 2); }), QStringLiteral("Ports changed, please try again"));
        QVERIFY(!cleanPatchConverters(now));
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
        now.replace(converter, object("Node", 3, {{"node.name", "matrix_patch_1001_1002_in"}, {"object.serial", 1003},
                                                  {"matrix.patch.converter", true}, {"node.virtual", true}}));
        setGraph(now);
        QVERIFY(cleanPatchConverters(now));
        QCOMPARE(readText(fixtureFile("operations")), QStringLiteral("pw-cli destroy 3\n"));
    }

    void disconnectedMicRejectsMonitorsAndHardware() {
        auto graph = endpoint(1, "bus_game", "Audio/Sink", "out", stereo);
        append(graph, endpoint(2, "voice_in", "Stream/Input/Audio", "in", stereo));
        append(graph, endpoint(3, "alsa_input.mic", "Audio/Source", "out", {"MONO"}));
        append(graph, endpoint(4, "recorder", "Stream/Input/Audio", "in", stereo));
        graph.append(cable(10, 20));
        graph.append(cable(11, 21));
        graph.append(cable(30, 20));
        graph.append(cable(10, 40));
        setGraph(graph);
        writeText(fixtureFile("matrix.conf"), R"({"node.name":"voice_in","target.object":"matrix_voice_disconnected"})");
        {
            Watch watch;
            watch.next();
            QCOMPARE(physicalLinks(), (NodePairs{{10, 40}}));
        }
        writeText(fixtureFile("matrix.conf"), R"({"node.name":"voice_in","target.object":"alsa_input.mic"})");
        graph = graphSnapshot();
        graph.append(cable(30, 20));
        setGraph(graph);
        Watch watch;
        watch.next();
        QCOMPARE(physicalLinks(), (NodePairs{{10, 40}, {30, 20}}));
    }

    void nodesHideDiscordClockWithoutDisconnectingStream() {
        auto graph = endpoint(1, "matrix_discord_clock", "Stream/Output/Audio", "out", stereo,
                              {{"application.name", "AudioMatrix"}});
        append(graph, endpoint(2, "bus_stream", "Audio/Sink", "in", stereo));
        append(graph, endpoint(3, "music", "Stream/Output/Audio", "out", stereo));
        graph.append(cable(10, 20));
        graph.append(cable(11, 21));
        graph.append(cable(30, 20));
        graph.append(cable(31, 21));
        setGraph(graph);
        Watch watch;
        const auto snapshot = watch.next();
        QVERIFY(byName(snapshot, "matrix_discord_clock").isEmpty());
        QVERIFY(!byName(snapshot, "bus_stream").isEmpty());
        QCOMPARE(snapshot["links"].toArray().size(), 1);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}, {11, 21}, {30, 20}, {31, 21}}));
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void fluxerCaptureRoutesStayManaged_data() {
        QTest::addColumn<bool>("a2");
        QTest::newRow("native") << false;
        QTest::newRow("stream") << true;
    }

    void fluxerCaptureRoutesStayManaged() {
        QFETCH(bool, a2);
        const QString sink = "fluxer-direct-capture-321-2", reader = sink + "-stream";
        auto graph = endpoint(1, "player", "Stream/Output/Audio", "out", {"FL"});
        append(graph, endpoint(2, "bus_stream", "Audio/Sink", "out", {"FL"}));
        append(graph, endpoint(3, sink, "Audio/Sink/Internal", "in", {"FL"}));
        graph.append(object("Port", 31, {{"node.id", 3}, {"port.direction", "out"},
                                         {"port.name", "monitor_FL"}, {"audio.channel", "FL"}}));
        append(graph, endpoint(4, reader, "Stream/Input/Audio", "in", {"FL"},
                               {{"target.object", sink}, {"stream.capture.sink", true}}));
        append(graph, endpoint(5, "voice_out", "Audio/Source", "out", {"FL"}));
        append(graph, endpoint(6, "Fluxer", "Stream/Input/Audio", "in", {"FL"}, {{"target.object", "voice_out"}}));
        graph.append(cable(10, 30));
        graph.append(cable(a2 ? 20 : 31, 40));
        setGraph(graph);

        const auto first = Watch().next();
        const auto sinkKey = QStringLiteral(R"(["audio","sink","fluxer-direct-capture-321-2","","",""])");
        const auto key = [&](const QString &name) {
            return name == sink ? QJsonValue(sinkKey) : byName(first, name).value("key");
        };
        // An old workaround disconnected the app and copied A2 to the
        // internal sink. Neither change should be replayed on a new share.
        setRules({QJsonObject{{"source", key("player")}, {"target", key(sink)}, {"connected", false}},
                  QJsonObject{{"source", key("bus_stream")}, {"target", key(sink)}, {"connected", true}},
                  QJsonObject{{"source", key(sink)}, {"target", key(reader)}, {"connected", a2}},
                  QJsonObject{{"source", key("voice_out")}, {"target", key(reader)}, {"connected", true}},
                  QJsonObject{{"source", key("player")}, {"target", key(reader)},
                              {"targetId", "expired:1"}, {"connected", false}},
                  QJsonObject{{"source", key("voice_out")}, {"target", key("Fluxer")}, {"connected", true}}});
        const auto saved = readText(rulesFile());
        SavedRoutePolicy policy;
        synchronizeRoutes(policy, [](const QJsonArray &, const NodePairs &managed) {
            QCOMPARE(managed, (NodePairs{{5, 6}}));
        });
        Watch watch;
        const auto snapshot = watch.next();
        QVERIFY(snapshot["warning"].toString().isEmpty());
        QVERIFY(byName(snapshot, sink).isEmpty());
        QCOMPARE(byName(snapshot, reader)["name"].toString(), QStringLiteral("Fluxer screen audio"));
        QVERIFY(byName(snapshot, reader)["readOnly"].toBool());
        QVERIFY(!byName(snapshot, "Fluxer")["readOnly"].toBool());
        const auto id = [&](const QString &name) { return byName(snapshot, name)["id"].toString(); };
        const auto links = snapshot["links"].toArray();
        QCOMPARE(links.size(), 2);
        for (const auto &entry : links) {
            const auto link = entry.toObject();
            const bool share = link["target"] == id(reader);
            QCOMPARE(link["readOnly"].toBool(), share);
            QCOMPARE(link["source"].toString(), share ? id(a2 ? "bus_stream" : "player") : id("voice_out"));
        }
        QVERIFY(watch.edit(id("voice_out"), id(reader))["error"].toString().contains("Fluxer"));
        const auto oldSink = id(reader).section(':', 0, 0) + ":1003";
        QVERIFY(watch.edit(id("player"), {}, oldSink)["error"].toString().contains("Fluxer"));
        QVERIFY(watch.edit(oldSink, id("Fluxer"))["error"].toString().contains("Fluxer"));
        QCOMPARE(physicalLinks(), (NodePairs{{10, 30}, {a2 ? 20 : 31, 40}, {50, 60}}));
        QCOMPARE(readText(rulesFile()), saved);
    }

    void fluxerOnlyOneActiveShare() {
        const QString active = "fluxer-direct-capture-321-1", idle = "fluxer-direct-capture-321-2";
        auto graph = endpoint(1, "Chrome", "Stream/Output/Audio", "out", stereo);
        append(graph, endpoint(2, "bus_stream", "Audio/Sink", "out", stereo));
        append(graph, endpoint(3, active, "Audio/Sink/Internal", "in", stereo));
        append(graph, endpoint(4, active + "-stream", "Stream/Input/Audio", "in", stereo,
                               {{"target.object", active}, {"stream.capture.sink", true}, {"object.serial", 2000}}));
        append(graph, endpoint(5, idle, "Audio/Sink/Internal", "in", stereo));
        append(graph, endpoint(6, idle + "-stream", "Stream/Input/Audio", "in", stereo,
                               {{"target.object", idle}, {"stream.capture.sink", true}}));
        append(graph, endpoint(7, "recorder", "Stream/Input/Audio", "in", stereo));
        append(graph, endpoint(8, "matrix_discord_clock", "Stream/Output/Audio", "out", stereo));
        for (int i : {0, 1}) {
            graph.append(cable(10 + i, 30 + i)); // Entire system audio
            graph.append(cable(80 + i, 30 + i)); // Explicit AudioMatrix selection
            for (int target : {30, 40, 50, 60, 70})
                graph.append(cable(20 + i, target + i));
        }
        setGraph(graph);
        const auto snapshot = Watch().next();
        QVERIFY(snapshot["warning"].toString().isEmpty());
        QVERIFY(!byName(snapshot, active + "-stream").isEmpty());
        QVERIFY(byName(snapshot, active).isEmpty());
        QVERIFY(byName(snapshot, idle).isEmpty());
        QVERIFY(byName(snapshot, idle + "-stream").isEmpty());
        const auto links = snapshot["links"].toArray();
        QCOMPARE(links.size(), 2);
        for (const auto &link : links)
            QCOMPARE(link.toObject()["source"], byName(snapshot, "bus_stream")["id"]);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 30}, {11, 31}, {80, 30}, {81, 31},
                                             {20, 40}, {21, 41}, {20, 70}, {21, 71}}));
        QVERIFY(!QFileInfo::exists(rulesFile()));

        // An idle pool alone is never a destination, even after a stale
        // manual patch was left behind when a share stopped.
        graph = endpoint(2, "bus_stream", "Audio/Sink", "out", stereo);
        append(graph, endpoint(5, idle, "Audio/Sink/Internal", "in", stereo));
        graph.append(cable(20, 50));
        setGraph(graph);
        QVERIFY(byName(Watch().next(), idle).isEmpty());
        QVERIFY(physicalLinks().isEmpty());
    }

    void genericFluxerPlaybackSharesOneCardAndCable() {
        for (const QString &name : QStringList{"Fluxer (Audio Matrix)", "Fluxer"}) {
            const auto graph = fluxerPlayers(name);
            const auto snapshot = nodesSnapshot(graph);
            const auto player = byName(snapshot, name);
            QCOMPARE(snapshot["nodes"].toArray().size(), 3);
            QCOMPARE(player["memberCount"].toInt(), 2);
            const auto id = player["id"].toString();
            QVERIFY(!id.isEmpty() && id != "fixture:1001" && id != "fixture:1002");
            QVERIFY(!player["readOnly"].toBool());
            const auto links = snapshot["links"].toArray();
            QCOMPARE(links.size(), 1);
            QCOMPARE(links.first().toObject()["source"].toString(), id);
            QCOMPARE(links.first().toObject()["target"], byName(snapshot, "bus_chat")["id"]);
            QCOMPARE(byName(nodesSnapshot(graph), name)["id"].toString(), id);
        }
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void distinctFluxerStreamsRemainSeparate() {
        const auto separate = [](const QJsonArray &graph) {
            const auto snapshot = nodesSnapshot(graph);
            QCOMPARE(snapshot["nodes"].toArray().size(), 4);
            for (const auto value : snapshot["nodes"].toArray())
                QCOMPARE(value.toObject()["memberCount"].toInt(1), 1);
        };
        const QString name = "Fluxer (Audio Matrix)";
        separate(fluxerPlayers(name, {{"application.process.id", "4321"}}));
        separate(fluxerPlayers(name, {{"application.process.id", ""}}));
        separate(fluxerPlayers(name, {{"application.process.binary", "other"}}));
        separate(fluxerPlayers(name, {{"application.name", "Fluxer"}}));
        separate(fluxerPlayers(name, {{"media.name", "Notification"}}));
        separate(fluxerPlayers(name, {{"media.role", "Music"}}));
        separate(fluxerPlayers("Other app"));
        auto different = fluxerPlayers();
        different.append(cable(20, 40));
        different.append(cable(21, 41));
        separate(different);
        different.append(cable(10, 40));
        different.append(cable(11, 41));
        const auto both = nodesSnapshot(different);
        QCOMPARE(byName(both, name)["memberCount"].toInt(), 2);
        QCOMPARE(both["links"].toArray().size(), 2);
    }

    void genericFluxerGroupingExcludesCaptureCallersAndProcessedPlayback() {
        auto graph = fluxerPlayers("Fluxer");
        const QJsonObject props{{"application.name", "Fluxer"}, {"application.process.binary", "fluxer"},
                                {"application.process.id", "1234"}, {"media.name", "Playback"}};
        for (const int id : {5, 6}) {
            append(graph, endpoint(id, "Fluxer", "Stream/Input/Audio", "in", stereo, props));
            append(graph, endpoint(id + 2, "fluxer-user-123", "Stream/Output/Audio", "out", stereo, props));
            graph.append(cable((id + 2) * 10, 30));
            graph.append(cable((id + 2) * 10 + 1, 31));
        }
        const auto snapshot = nodesSnapshot(graph);
        QCOMPARE(snapshot["nodes"].toArray().size(), 7);
        int groups = 0;
        for (const auto value : snapshot["nodes"].toArray()) {
            const auto entry = value.toObject();
            if (entry["memberCount"].toInt(1) == 1) continue;
            QCOMPARE(entry["kind"].toString(), "app");
            QCOMPARE(entry["node"].toString(), "Fluxer");
            QCOMPARE(entry["memberCount"].toInt(), 2);
            ++groups;
        }
        QCOMPARE(groups, 1);

        const QString gain = "matrix_gain_0123456789";
        append(graph, endpoint(9, gain, "Audio/Sink", "in", stereo,
                               {{"node.link-group", gain}, {"audio.matrix.owner", "1001"}}));
        graph.append(cable(10, 90));
        const auto processed = nodesSnapshot(graph);
        QCOMPARE(processed["nodes"].toArray().size(), 8);
        QVERIFY(byName(processed, gain).isEmpty());
        for (const auto entry : processed["nodes"].toArray())
            QCOMPARE(entry.toObject()["memberCount"].toInt(1), 1);
    }

    void moveFluxerGroupSurvivesNewPlayersAndBusRestart() {
        setGraph(fluxerPlayers());
        const QString name = "Fluxer (Audio Matrix)";
        {
            Watch watch;
            const auto initial = watch.next();
            const auto id = [&](const QString &n) { return byName(initial, n)["id"].toString(); };
            QCOMPARE(byName(initial, name)["memberCount"].toInt(), 2);
            const auto result = watch.edit(id(name), id("bus_game"), id("bus_chat"));
            QVERIFY2(result["error"].toString().isEmpty(), qPrintable(result["error"].toString()));
        }
        QCOMPARE(physicalLinks(), (NodePairs{{10, 40}, {11, 41}, {20, 40}, {21, 41}}));
        const auto saved = readText(rulesFile());
        QVERIFY(!saved.contains("fixture:"));
        SavedRoutePolicy policy;
        auto graph = endpoint(5, "bus_game", "Audio/Sink", "in", stereo);
        append(graph, endpoint(6, "bus_chat", "Audio/Sink", "in", stereo));
        QJsonObject props{{"application.name", name}, {"application.process.binary", "fluxer"},
                          {"application.process.id", "7854"}, {"media.name", "Playback"},
                          {"target.object", "bus_chat"}};
        NodePairs expected;
        for (int id : {7, 8, 9}) {
            if (id == 8) props.remove("target.object");
            if (id == 9) props["media.name"] = "Notification";
            append(graph, endpoint(id, name, "Stream/Output/Audio", "out", stereo, props));
            for (int c : {0, 1}) {
                graph.append(cable(id * 10 + c, 60 + c));
                expected.insert({id * 10 + c, 50 + c});
            }
            setGraph(graph);
            synchronizeRoutes(policy);
            QCOMPARE(physicalLinks(), expected);
            graph = graphSnapshot();
        }
        append(graph, endpoint(11, "fluxer-user-123", "Stream/Output/Audio", "out", stereo, props));
        props["application.name"] = "Fluxer";
        append(graph, endpoint(12, "Fluxer", "Stream/Output/Audio", "out", stereo, props));
        for (int port : {110, 111, 120, 121}) {
            graph.append(cable(port, 60 + port % 10));
            expected.insert({port, 60 + port % 10});
        }
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), expected);
        QCOMPARE(readText(rulesFile()), saved);
        // A single later move replaces the preference for the whole client.
        {
            Watch watch;
            const auto initial = watch.next();
            const auto id = [&](const QString &n) { return byName(initial, n)["id"].toString(); };
            QVERIFY(watch.edit(id(name), id("bus_chat"), id("bus_game"))["error"].toString().isEmpty());
        }
        setGraph(fluxerPlayers());
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 30}, {11, 31}, {20, 30}, {21, 31}}));
    }

    void reconnectingFluxerGroupRemembersCustomBusAcrossRestart() {
        const QString name = "Fluxer (Audio Matrix)", stream = "bus_x12345678abcd";
        auto graph = fluxerPlayers();
        append(graph, endpoint(5, stream, "Audio/Sink", "in", stereo));
        setGraph(graph);
        // Nodes can report the removal and the new cable as separate edits.
        auto edit = [&](const QString &to, const QString &old) {
            Watch watch;
            const auto snapshot = watch.next();
            const auto id = [&](const QString &n) { return byName(snapshot, n)["id"].toString(); };
            return watch.edit(id(name), id(to), id(old))["error"].toString();
        };
        QVERIFY(edit({}, "bus_chat").isEmpty());
        QVERIFY(physicalLinks().isEmpty());
        QVERIFY(edit(stream, {}).isEmpty());
        QCOMPARE(physicalLinks(), (NodePairs{{10, 50}, {11, 51}, {20, 50}, {21, 51}}));

        // Recreate the client and the mixer channel with fresh identities.
        graph = endpoint(6, stream, "Audio/Sink", "in", stereo);
        append(graph, endpoint(7, "bus_chat", "Audio/Sink", "in", stereo));
        NodePairs expected;
        for (int id : {8, 9, 12}) {
            append(graph, endpoint(id, name, "Stream/Output/Audio", "out", stereo,
                                   {{"application.name", name}, {"application.process.binary", "fluxer"},
                                    {"application.process.id", 5678}, {"media.name", "Playback"}}));
            for (int channel : {0, 1}) {
                graph.append(cable(id * 10 + channel, 70 + channel));
                expected.insert({id * 10 + channel, 60 + channel});
            }
        }
        setGraph(graph);
        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), expected);
        // Starting a new cable at the output socket also changes the preference.
        QVERIFY(edit("bus_chat", {}).isEmpty());
        synchronizeRoutes(policy);
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{80, 70}, {81, 71}, {90, 70}, {91, 71}, {120, 70}, {121, 71}}));
    }

    void singleFluxerPlayerReplacesLegacyRoutesOnlyOnSuccessfulMove() {
        const QString name = "Fluxer";
        auto graph = endpoint(1, name, "Stream/Output/Audio", "out", stereo,
                              {{"application.name", name}, {"application.process.binary", "fluxer"},
                               {"media.name", "Playback"}});
        append(graph, endpoint(2, "bus_chat", "Audio/Sink", "in", stereo));
        append(graph, endpoint(3, "bus_media", "Audio/Sink", "in", stereo));
        append(graph, endpoint(4, "bus_aux", "Audio/Sink", "in", stereo));
        graph.append(cable(10, 20));
        graph.append(cable(11, 21));
        setGraph(graph);
        const auto snapshot = nodesSnapshot(graph);
        setRules({QJsonObject{{"source", byName(snapshot, name)["key"]}, {"sourceId", "old:777"},
                              {"target", byName(snapshot, "bus_aux")["key"]}, {"connected", true}}});
        const auto original = readText(rulesFile());
        auto edit = [&](QString destination, QString previous) {
            Watch watch;
            const auto initial = watch.next();
            const auto id = [&](const QString &n) { return byName(initial, n)["id"].toString(); };
            return watch.edit(id(name), id(destination), id(previous))["error"].toString();
        };
        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        QCOMPARE(readText(rulesFile()), original);
        QVERIFY(edit("bus_media", "bus_chat").isEmpty());
        const auto saved = readText(rulesFile());
        QVERIFY(!saved.contains("old:777"));
        qputenv("MATRIX_TEST_FAIL_LINK", "11 41");
        QVERIFY(!edit("bus_aux", "bus_media").isEmpty());
        QCOMPARE(readText(rulesFile()), saved);
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 30}, {11, 31}}));
        QVERIFY(edit({}, "bus_media").isEmpty());
        synchronizeRoutes(policy);
        QVERIFY(physicalLinks().isEmpty());
    }

    void staleFluxerGroupCannotMoveAfterRoutesDiverge() {
        auto graph = fluxerPlayers();
        setGraph(graph);
        Watch watch;
        const auto initial = watch.next();
        const auto id = [&](const QString &name) { return byName(initial, name)["id"].toString(); };
        QCOMPARE(byName(initial, "Fluxer (Audio Matrix)")["memberCount"].toInt(), 2);
        graph.append(cable(20, 40));
        graph.append(cable(21, 41));
        setGraph(graph);
        const auto before = physicalLinks();
        const auto result = watch.edit(id("Fluxer (Audio Matrix)"), id("bus_game"), id("bus_chat"));
        QVERIFY(!result["error"].toString().isEmpty());
        QCOMPARE(physicalLinks(), before);
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
        QVERIFY(!QFileInfo::exists(rulesFile()));
    }

    void failedFluxerGroupMoveRevertsBothStreams() {
        setGraph(fluxerPlayers());
        const auto before = physicalLinks();
        qputenv("MATRIX_TEST_FAIL_LINK", "21 41");
        Watch watch;
        const auto initial = watch.next();
        const auto id = [&](const QString &name) { return byName(initial, name)["id"].toString(); };
        const auto result = watch.edit(id("Fluxer (Audio Matrix)"), id("bus_game"), id("bus_chat"));
        QVERIFY(!result["error"].toString().isEmpty());
        QVERIFY(readText(fixtureFile("operations")).contains("pw-link 21 41"));
        QCOMPARE(physicalLinks(), before);
        QVERIFY(!QFileInfo::exists(rulesFile()));
    }

    void managedCallerShowsActualChatRouteWithoutExposingDryPatchPoints() {
        const QString sink = "matrix_participant_0123456789abcdef0123456789abcdef";
        auto graph = endpoint(1, "fluxer-user-123", "Stream/Output/Audio", "out", stereo,
                              {{"application.name", "Fluxer"}, {"media.name", "fluxer-user-Alice-123"},
                               {"fluxer.managed", true}, {"target.object", sink}});
        append(graph, endpoint(2, sink, "Audio/Sink", "in", stereo, {{"node.link-group", sink}}));
        append(graph, endpoint(3, sink + "_out", "Stream/Output/Audio", "out", stereo,
                               {{"node.link-group", sink}}));
        append(graph, endpoint(4, "bus_chat", "Audio/Sink", "in", stereo));
        append(graph, endpoint(5, "bus_game", "Audio/Sink", "in", stereo));
        append(graph, endpoint(6, "fluxer-user-456", "Stream/Output/Audio", "out", stereo));
        graph.append(cable(10, 20));
        graph.append(cable(30, 40));
        setGraph(graph);
        Watch watch;
        const auto snapshot = watch.next();
        QCOMPARE(snapshot["nodes"].toArray().size(), 4);
        const auto player = byName(snapshot, "fluxer-user-123");
        QCOMPARE(player["name"].toString(), QStringLiteral("Alice"));
        QCOMPARE(player["participantId"].toString(), QStringLiteral("123"));
        QCOMPARE(player["participantStream"].toString(), QStringLiteral("fluxer-user-Alice-123"));
        QVERIFY(player["participantManaged"].toBool());
        QCOMPARE(player["icon"].toString(), QStringLiteral("fluxer"));
        QVERIFY(player["readOnly"].toBool());
        QVERIFY(!byName(snapshot, "fluxer-user-456")["readOnly"].toBool());
        QCOMPARE(snapshot["links"].toArray().size(), 1);
        const auto link = snapshot["links"].toArray().first().toObject();
        QCOMPARE(link["source"], player["id"]);
        QCOMPARE(link["target"], byName(snapshot, "bus_chat")["id"]);
        QVERIFY(link["readOnly"].toBool());
        const auto edit = watch.edit(player["id"].toString(), byName(snapshot, "bus_game")["id"].toString());
        QVERIFY(edit["error"].toString().contains("Fluxer voices"));
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void standaloneCallerNamesUseTheFullNumericSuffix() {
        const QString id = "18446744073709551614";
        const auto name = "fluxer-user-" + id;
        auto graph = endpoint(1, name, "Stream/Output/Audio", "out", stereo,
                              {{"application.name", "Fluxer"}, {"media.name", "fluxer-user-Liu-42-" + id}});
        append(graph, endpoint(2, "fluxer-user-45", "Stream/Output/Audio", "out", stereo,
                               {{"application.name", "Fluxer"}, {"media.name", "fluxer-user-Bob-123"}}));
        setGraph(graph);
        const auto snapshot = Watch().next();
        const auto caller = byName(snapshot, name);
        QCOMPARE(caller["name"].toString(), QStringLiteral("Liu-42"));
        QCOMPARE(caller["participantId"].toString(), id);
        QVERIFY(!caller["participantManaged"].toBool());
        QVERIFY(!caller["readOnly"].toBool());
        QVERIFY(!byName(snapshot, "fluxer-user-45").contains("participantId"));
    }

    void privateGainShowsOneReadOnlyApplicationCable() {
        auto graph = endpoint(1, "player", "Stream/Output/Audio", "out", stereo);
        const QString gain = "matrix_gain_0123456789";
        append(graph, endpoint(2, gain, "Audio/Sink", "in", stereo,
                               {{"node.link-group", gain}, {"audio.matrix.owner", "1001"}}));
        append(graph, endpoint(3, gain + "_out", "Stream/Output/Audio", "out", stereo,
                               {{"node.link-group", gain}}));
        append(graph, endpoint(4, "bus_chat", "Audio/Sink", "in", stereo));
        append(graph, endpoint(5, "bus_game", "Audio/Sink", "in", stereo));
        graph.append(cable(10, 20));
        graph.append(cable(30, 40));
        setGraph(graph);
        Watch watch;
        const auto snapshot = watch.next();
        QCOMPARE(snapshot["nodes"].toArray().size(), 3);
        const auto player = byName(snapshot, "player");
        const auto target = byName(snapshot, "bus_chat");
        QVERIFY(player["readOnly"].toBool());
        QCOMPARE(snapshot["links"].toArray().size(), 1);
        const auto link = snapshot["links"].toArray().first().toObject();
        QCOMPARE(link["source"], player["id"]);
        QCOMPARE(link["target"], target["id"]);
        QVERIFY(link["readOnly"].toBool());
        const auto direct = watch.edit(player["id"].toString(), byName(snapshot, "bus_game")["id"].toString());
        QVERIFY(direct["error"].toString().contains("volume rule"));
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void discoveryHidesInternalNodesAndFlagsCorruptSettings() {
        auto graph = spotifyRoutes();
        append(graph, endpoint(5, "matrix_meter_bus_aux", "Stream/Input/Audio", "in", {"FL"}));
        append(graph, endpoint(6, "bus_media_stream_in", "Stream/Input/Audio", "in", {"FL"}));
        append(graph, endpoint(7, "voice_in", "Stream/Input/Audio", "out", {"MONO"}));
        append(graph, endpoint(8, "kwin_wayland", "Stream/Output/Video", "out", {"video"}));
        append(graph, endpoint(9, "Discord", "Stream/Input/Video", "in", {"video"}));
        setGraph(graph);
        QVERIFY(QDir().mkpath(QFileInfo(rulesFile()).absolutePath()));
        writeText(rulesFile(), "{");
        Watch watch;
        const auto snapshot = watch.next();
        QCOMPARE(snapshot["nodes"].toArray().size(), 7);
        QCOMPARE(snapshot["links"].toArray().size(), 2);
        QVERIFY(!byName(snapshot, "voice_in")["output"].toBool());
        QCOMPARE(byName(snapshot, "kwin_wayland")["media"].toString(), QStringLiteral("video"));
        QVERIFY(!snapshot["warning"].toString().isEmpty());
        QCOMPARE(readText(rulesFile()), QStringLiteral("{"));
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void savedMoveSurvivesNewNodeIdAndRejectsAmbiguity() {
        setGraph(spotifyRoutes());
        {
            Watch watch;
            const auto snapshot = watch.next();
            const auto id = [&](const QString &name) { return byName(snapshot, name)["id"].toString(); };
            QVERIFY(watch.edit(id("spotify"), id("bus_media"), id("bus_aux"))["error"].toString().isEmpty());
        }
        const auto saved = readText(rulesFile());
        const auto rules = parseJson(saved.toUtf8()).array();
        QCOMPARE(rules.size(), 2);
        QCOMPARE(rules.at(0).toObject()["connected"].toBool(), false);
        QCOMPARE(rules.at(1).toObject()["connected"].toBool(), true);

        auto returned = spotifyRoutes(15);
        SavedRoutePolicy policy;
        setGraph(returned);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{150, 30}, {150, 40}}));
        QCOMPARE(readText(rulesFile()), saved);

        append(returned, endpoint(16, "spotify", "Stream/Output/Audio", "out", {"FL"}));
        setGraph(returned);
        Watch watch;
        QVERIFY(watch.next()["warning"].toString().contains("identified safely"));
        QCOMPARE(physicalLinks(), (NodePairs{{150, 20}, {150, 40}}));
    }

    void lastPlaybackRuleWinsAcrossRefreshAndRestart() {
        setGraph(spotifyRoutes());
        const auto snapshot = Watch().next();
        const auto key = [&](const QString &name) { return byName(snapshot, name).value("key"); };
        const auto source = key("spotify"), aux = key("bus_aux"), media = key("bus_media");
        const QJsonArray rules{
            QJsonObject{{"source", source}, {"target", aux}, {"connected", true}, {"targetId", QJsonValue::Null}},
            QJsonObject{{"source", source}, {"target", media}, {"connected", false}},
            QJsonObject{{"source", source}, {"target", aux}, {"connected", false}},
            QJsonObject{{"source", source}, {"target", media}, {"connected", true}, {"sourceId", QJsonValue::Null}}};
        setRules(rules);
        const auto saved = readText(rulesFile());

        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 30}, {10, 40}}));
        synchronizeRoutes(policy);
        Watch watch;
        const auto restored = watch.next();
        QVERIFY(restored["warning"].toString().isEmpty());
        QCOMPARE(readText(fixtureFile("operations")), QStringLiteral("pw-link -d 10 20\npw-link 10 30\n"));
        QCOMPARE(readText(rulesFile()), saved);

        // Only a successful edit writes back the resolved choices.
        const auto id = [&](const QString &name) { return byName(restored, name)["id"].toString(); };
        QVERIFY(watch.edit(id("spotify"), id("bus_aux"), id("bus_media"))["error"].toString().isEmpty());
        const QJsonArray expected{QJsonObject{{"source", source}, {"target", media}, {"connected", false}},
                                  QJsonObject{{"source", source}, {"target", aux}, {"connected", true}}};
        QCOMPARE(parseJson(readText(rulesFile()).toUtf8()).array(), expected);
    }

    void nullPlaybackTokenCannotBypassAmbiguity() {
        auto duplicated = spotifyRoutes();
        append(duplicated, endpoint(5, "spotify", "Stream/Output/Audio", "out", {"FL"}));
        setGraph(duplicated);
        const auto snapshot = Watch().next();
        const QJsonArray rules{QJsonObject{{"source", byName(snapshot, "spotify")["key"]},
                                          {"target", byName(snapshot, "bus_media")["key"]},
                                          {"sourceId", QJsonValue::Null}, {"connected", true}}};
        setRules(rules);
        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        setGraph(spotifyRoutes());
        synchronizeRoutes(policy);
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
    }

    void defaultsWarnsOnceUntilAmbiguityClears() {
        auto graph = spotifyRoutes();
        const auto snapshot = nodesSnapshot(graph);
        setRules({QJsonObject{{"source", byName(snapshot, "spotify")["key"]},
                              {"target", byName(snapshot, "bus_media")["key"]}, {"connected", true}}});
        append(graph, endpoint(5, "spotify", "Stream/Output/Audio", "out", {"FL"}));
        SavedRoutePolicy policy;
        const char *warning = "A saved route needs relinking. Its stream cannot be identified safely.";
        setGraph(graph);
        QTest::ignoreMessage(QtWarningMsg, warning);
        synchronizeRoutes(policy);
        setGraph({});
        synchronizeRoutes(policy);
        setGraph(graph);
        QTest::ignoreMessage(QtWarningMsg, warning);
        synchronizeRoutes(policy);

        QTest::failOnWarning(warning);
        append(graph, endpoint(6, "unrelated", "Stream/Output/Audio", "out", stereo));
        setGraph(graph);
        synchronizeRoutes(policy);
        QVERIFY(!policy.retryAt);
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
        QCOMPARE(Watch().next()["warning"].toString(), QString::fromUtf8(warning));
    }

    void expiredPlaybackOverridesDoNotShadowCurrentRoutes() {
        auto graph = spotifyRoutes();
        graph.append(QJsonObject{{"type", "PipeWire:Interface:Core"}, {"info", QJsonObject{{"cookie", 3100000000LL}}}});
        setGraph(graph);
        const auto snapshot = nodesSnapshot(graph);
        const auto key = [&](const QString &name) { return byName(snapshot, name).value("key"); };
        const auto source = key("spotify"), aux = key("bus_aux"), media = key("bus_media");
        // A new PipeWire server can reuse serial numbers. Old per-stream
        // overrides cannot apply, but the saved general move still must.
        setRules({
            QJsonObject{{"source", source}, {"target", aux}, {"connected", false}},
            QJsonObject{{"source", source}, {"target", media}, {"connected", true}},
            QJsonObject{{"source", source}, {"target", aux}, {"sourceId", "3200000000:1001"}, {"connected", true}},
            QJsonObject{{"source", source}, {"target", media}, {"sourceId", "3200000000:1001"}, {"connected", false}},
            QJsonObject{{"source", source}, {"target", key("xaudioiv")}, {"targetId", "3200000000:1004"},
                        {"connected", false}}});
        const auto saved = readText(rulesFile());
        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        QVERIFY(policy.lastWarning.isEmpty());
        QVERIFY(Watch().next()["warning"].toString().isEmpty());
        QCOMPARE(physicalLinks(), (NodePairs{{10, 30}, {10, 40}}));
        QCOMPARE(readText(rulesFile()), saved);
    }

    void unprovenPlaybackExpiryStillWarns() {
        const auto snapshot = nodesSnapshot(spotifyRoutes());
        const auto check = [&](QJsonValue cookie, const QString &token) {
            auto graph = spotifyRoutes();
            if (!cookie.isUndefined())
                graph.append(QJsonObject{{"type", "PipeWire:Interface:Core"}, {"info", QJsonObject{{"cookie", cookie}}}});
            setGraph(graph);
            setRules({QJsonObject{{"source", byName(snapshot, "spotify")["key"]},
                                  {"target", byName(snapshot, "bus_media")["key"]},
                                  {"sourceId", token}, {"connected", true}}});
            QVERIFY(Watch().next()["warning"].toString().contains("identified safely"));
            QVERIFY(!QFileInfo::exists(fixtureFile("operations")));
        };
        check(27, "27:9999"); // Same server, unknown stream.
        check(QJsonValue::Undefined, "26:1001");
        check("unknown", "26:1001");
        check(27, "unknown:1001");
        check(27, "26:invalid");
    }

    void playbackRuleMatchesSessionOnlyWhileUnique() {
        auto graph = spotifyRoutes();
        graph.append(QJsonObject{{"type", "PipeWire:Interface:Core"}, {"info", QJsonObject{{"cookie", 27}}}});
        setGraph(graph);
        const auto snapshot = Watch().next();
        const auto source = byName(snapshot, "spotify").value("key");
        const auto media = byName(snapshot, "bus_media").value("key");
        const QJsonArray rules{
            QJsonObject{{"source", source}, {"target", media}, {"sourceId", "27:1001"}, {"connected", true}},
            QJsonObject{{"source", source}, {"target", media}, {"sourceId", "27:1005"}, {"connected", false}},
            QJsonObject{{"source", source}, {"target", media}, {"connected", false}}};
        setRules(rules);
        SavedRoutePolicy policy;
        synchronizeRoutes(policy);
        QVERIFY(!QFileInfo::exists(fixtureFile("operations")));

        // The general rule becomes ambiguous. Each explicit ID keeps its own choice.
        append(graph, endpoint(5, "spotify", "Stream/Output/Audio", "out", {"FL"}));
        graph.append(cable(50, 30));
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}, {10, 30}, {10, 40}}));
    }

    void channelTransferReplacesOnlyTheMatchingPlaybackRule() {
        auto graph = spotifyRoutes();
        append(graph, endpoint(5, "discord", "Stream/Output/Audio", "out", {"FL"}));
        setGraph(graph);
        const auto snapshot = Watch().next();
        const auto key = [&](const QString &name) { return byName(snapshot, name).value("key"); };
        const auto source = key("spotify"), aux = key("bus_aux"), media = key("bus_media");
        const QJsonObject otherSource{{"source", source}, {"target", aux}, {"sourceId", "1:42"}, {"connected", false}};
        const QJsonObject otherSink{{"source", source}, {"target", aux}, {"targetId", "1:53"}, {"connected", false}};
        const QJsonArray original{
            QJsonObject{{"source", source}, {"target", aux}, {"connected", false}},
            otherSource, otherSink,
            QJsonObject{{"source", source}, {"target", media}, {"connected", true}},
            QJsonObject{{"source", key("discord")}, {"target", media}, {"connected", true}},
            QJsonObject{{"source", key("discord")}, {"target", media}, {"connected", false}, {"sourceId", QJsonValue::Null}}};
        setRules(original);
        const auto undo = transferBus("bus_media", "bus_aux");
        const QJsonArray expected{otherSource, otherSink,
                                  QJsonObject{{"source", source}, {"target", aux}, {"connected", true}}};
        QCOMPARE(parseJson(readText(rulesFile()).toUtf8()).array(), expected);
        undo();
        QCOMPARE(parseJson(readText(rulesFile()).toUtf8()).array(), original);
    }

    void savedVideoCableStaysWithTheOriginalScreenShare() {
        const auto sharing = [](qint64 serial, int cookie = 27) {
            QJsonArray graph{QJsonObject{{"type", "PipeWire:Interface:Core"}, {"info", QJsonObject{{"cookie", cookie}}}}};
            append(graph, endpoint(1, "kwin_wayland", "Stream/Output/Video", "out", {"video"},
                                   {{"object.serial", serial}, {"media.role", "Screen"}}));
            append(graph, endpoint(2, "Discord", "Stream/Input/Video", "in", {"video"}));
            return graph;
        };
        setGraph(sharing(1001));
        {
            Watch watch;
            const auto snapshot = watch.next();
            const auto source = byName(snapshot, "kwin_wayland")["id"].toString();
            const auto target = byName(snapshot, "Discord")["id"].toString();
            QVERIFY(watch.edit(source, target)["error"].toString().isEmpty());
            QCOMPARE(physicalLinks(), (NodePairs{{10, 20}}));
            const auto rule = parseJson(readText(rulesFile()).toUtf8()).array().at(0).toObject();
            QCOMPARE(rule["sourceId"].toString(), source);
        }
        setGraph(sharing(1050));
        Watch watch;
        QVERIFY(watch.next()["warning"].toString().contains("identified safely"));
        QVERIFY(physicalLinks().isEmpty());
        setGraph(sharing(1001, 28));
        QVERIFY(Watch().next()["warning"].toString().contains("identified safely"));
        QVERIFY(physicalLinks().isEmpty());
    }

    void failedSavedRouteRetriesWithoutSpinning() {
        const auto graph = spotifyRoutes();
        setGraph(graph);
        QJsonObject snapshot;
        {
            Watch watch;
            snapshot = watch.next();
        }
        const QJsonArray rules{QJsonObject{{"source", byName(snapshot, "spotify")["key"]},
                                          {"target", byName(snapshot, "bus_media")["key"]}, {"connected", true}}};
        setRules(rules);
        qputenv("MATRIX_TEST_FAIL_LINK", "10 30");
        SavedRoutePolicy policy;
        for (int attempt = 1; attempt <= 3; ++attempt) {
            synchronizeRoutes(policy);
            QCOMPARE(policy.failures.size(), 1);
            QCOMPARE(policy.failures.cbegin()->attempt, attempt);
            QCOMPARE(policy.retryAt.has_value(), attempt < 3);

            const auto prior = readText(fixtureFile("operations"));
            if (attempt < 3)
                policy.failures.begin()->due = SavedRoutePolicy::Clock::now() + std::chrono::hours(1);
            synchronizeRoutes(policy);
            QCOMPARE(readText(fixtureFile("operations")), prior);
            if (attempt < 3)
                policy.failures.begin()->due = SavedRoutePolicy::Clock::now();
        }
        qputenv("MATRIX_TEST_FAIL_LINK", QByteArray{});
        setGraph({});
        synchronizeRoutes(policy);
        QVERIFY(policy.failures.isEmpty());
        setGraph(graph);
        synchronizeRoutes(policy);
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}, {10, 30}, {10, 40}}));
    }

    void failedSaveRevertsEdit() {
        setGraph(spotifyRoutes());
        qputenv("MATRIX_TEST_FAIL_SAVE", QFile::encodeName(rulesFile()));
        Watch watch;
        const auto snapshot = watch.next();
        const auto source = byName(snapshot, "spotify")["id"].toString();
        const auto target = byName(snapshot, "bus_media")["id"].toString();
        QVERIFY(!watch.edit(source, target)["error"].toString().isEmpty());
        QCOMPARE(physicalLinks(), (NodePairs{{10, 20}, {10, 40}}));
    }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = QCoreApplication::arguments();
    const auto program = QFileInfo(args.front()).fileName();
    if (program == "pw-dump" || program == "pw-link" || program == "pw-cli" || program == "pactl")
        return fixtureCommand(program, args.mid(1));
    RoutingRules test;
    return QTest::qExec(&test, argc, argv);
}

#include "routing_rules.moc"
