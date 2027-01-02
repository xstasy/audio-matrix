#include "common.h"
#include "devices.h"
#include "discord_a2.h"
#include "live_graph.h"
#include "../layout.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <filesystem>

namespace Matrix {
namespace {
const QString managedHeader = QStringLiteral("# Managed by the Audio Matrix AppImage\n");
const QStringList units = {QStringLiteral("audio-matrix.service"), QStringLiteral("audio-matrix-defaults.service"),
                           QStringLiteral("audio-matrix-recovery.service"), QStringLiteral("audio-matrix-participants.service")};
const QStringList unassigned = {QStringLiteral("alsa_output.audio_matrix_unassigned_a0"),
                                QStringLiteral("alsa_output.audio_matrix_unassigned_a1")};

void mkdir(const QString &path) {
    if (!QDir().mkpath(path))
        throw Error(QStringLiteral("Cannot create %1").arg(path));
}

CommandResult systemctlQuery(const QStringList &args) {
    return query(QStringLiteral("systemctl"), QStringList{QStringLiteral("--user")} + args, 90000);
}

void systemctl(const QStringList &args) {
    const auto result = systemctlQuery(args);
    if (!result.out.isEmpty() || !result.err.isEmpty())
        QTextStream(stderr) << QString::fromLocal8Bit(result.out) << QString::fromLocal8Bit(result.err);
    if (result.exitCode != 0)
        throw Error(QStringLiteral("systemctl --user %1 failed (%2)").arg(args.join(u' ')).arg(result.exitCode));
}

QString unitQuote(QString value) {
    value.replace(u'%', QStringLiteral("%%"));
    const auto array = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

QString renderUnit(const QString &source, const QHash<QString, QString> &values) {
    static const QRegularExpression placeholder(QStringLiteral("@([A-Z_]+)@"));
    auto replacements = placeholder.globalMatch(source);
    QString result;
    qsizetype position = 0;
    while (replacements.hasNext()) {
        const auto match = replacements.next();
        const auto value = values.constFind(match.captured(1));
        if (value == values.cend())
            throw Error(QStringLiteral("Unknown unit setting %1").arg(match.captured(1)));
        result += source.mid(position, match.capturedStart() - position) + value.value();
        position = match.capturedEnd();
    }
    return result + source.mid(position);
}

bool installUnits(const QDir &assets, const QDir &unitDir, const QHash<QString, QString> &values,
                  bool deferAudioRestart) {
    mkdir(unitDir.path());
    bool changed = false;
    QStringList managed;
    QStringList restart;
    for (const auto &name : units) {
        const QFileInfo file(unitDir.filePath(name));
        if (file.isSymLink())
            continue;
        const auto old = file.exists() ? readText(file.filePath()) : QString{};
        if (file.exists() && !old.startsWith(managedHeader))
            continue;
        if (!file.exists()) {
            const auto load = systemctlQuery({QStringLiteral("show"), QStringLiteral("--property=LoadState"),
                                             QStringLiteral("--value"), name});
            if (load.out.trimmed() != "not-found") {
                if (load.exitCode != 0)
                    throw Error(QString::fromLocal8Bit(load.err.trimmed()));
                continue;
            }
        }
        const auto desired = renderUnit(readText(assets.filePath(name)), values);
        managed.append(name);
        if (desired == old)
            continue;
        if ((!deferAudioRestart || name == "audio-matrix-recovery.service") && !old.isEmpty() &&
            systemctlQuery({QStringLiteral("is-active"), QStringLiteral("--quiet"), name}).exitCode == 0)
            restart.append(name);
        writeText(file.filePath(), desired);
        changed = true;
    }
    if (changed)
        systemctl({QStringLiteral("daemon-reload")});
    QStringList start;
    for (const auto &name : managed) {
        if (systemctlQuery({QStringLiteral("is-enabled"), QStringLiteral("--quiet"), name}).exitCode != 0 ||
            systemctlQuery({QStringLiteral("is-active"), QStringLiteral("--quiet"), name}).exitCode != 0)
            start.append(name);
    }
    if (!start.isEmpty())
        systemctl(QStringList{QStringLiteral("enable"), QStringLiteral("--now")} + start);
    if (!restart.isEmpty())
        systemctl(QStringList{QStringLiteral("restart")} + restart);
    return managed.contains(units.first());
}

// A dropped filter-chain connection does not necessarily stop the process.
// Check the configured filter nodes, independent of device presence or mute.
QJsonArray verifyFilters(const QString &config, QJsonArray graph) {
    static const QRegularExpression filter(QStringLiteral(
        R"regex("node\.name"\s*:\s*"((?:voice|bus_(?:game|chat|media|aux)_(?:maxwell|spdif|stream))_(?:in|out))")regex"));
    const auto source = readText(config);
    auto matches = filter.globalMatch(source);
    QSet<QString> required;
    while (matches.hasNext())
        required.insert(matches.next().captured(1));
    const bool live = liveGraphRunning();
    if (live || QFileInfo::exists(MatrixLayout::path())) {
        required = {"voice_in", "voice_out"};
        const auto layout = MatrixLayout::load();
        for (const auto &bus : layout.buses) {
            for (int out = 0; out < 3; ++out) {
                if (!layout.enabled(out)) continue;
                required.insert(bus.send(out));
                required.insert(bus.send(out).chopped(2) + "out");
            }
        }
    }
    // The live host repairs lost sends itself. Allow its 2.6 s verification
    // and one systemd retry (RestartSec=2) without restarting healthy routes.
    const int retries = live ? 12 : 3;
    for (int attempt = 0; ; ++attempt) {
        auto missing = required;
        for (const auto &item : graph) {
            const auto object = item.toObject();
            if (object["type"] == QJsonValue("PipeWire:Interface:Node"))
                missing.remove(object["info"].toObject()["props"].toObject()["node.name"].toString());
        }
        if (missing.isEmpty())
            return graph;
        if (attempt == retries)
            throw Error("Audio Matrix filters did not start: " + missing.values().join(", "));
        if (attempt == 1 && !live) {
            QTextStream(stderr) << "Retrying incomplete Audio Matrix filter startup" << Qt::endl;
            systemctl({"restart", units.first()});
        } else {
            QThread::msleep(500);
        }
        graph = dumpGraph();
    }
}

QDir appImageState() {
    const auto data = qEnvironmentVariable("XDG_DATA_HOME");
    return QDir(QDir(data.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/share") : data)
                    .absoluteFilePath(QStringLiteral("audio-matrix/appimage")));
}

QString releaseId(const QDir &assets) {
    const auto bundleId = readText(assets.filePath(QStringLiteral("bundle-id"))).trimmed();
    static const QRegularExpression validId(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    if (!validId.match(bundleId).hasMatch())
        throw Error(QStringLiteral("Invalid AppImage backend identifier"));
    return bundleId;
}

QString installRelease(const QDir &appdir, const QDir &assets, const QDir &state) {
    const auto bundleId = releaseId(assets);
    const QDir releases(state.filePath(QStringLiteral("releases")));
    mkdir(releases.path());
    const auto release = releases.filePath(bundleId);
    if (!QFileInfo::exists(release)) {
        QTemporaryDir staging(releases.filePath(QStringLiteral(".install-XXXXXX")));
        if (!staging.isValid())
            throw Error(staging.errorString());
        const auto payload = staging.filePath(QStringLiteral("payload"));
        mkdir(payload);
        using namespace std::filesystem;
        copy(QFile::encodeName(appdir.filePath(QStringLiteral("usr"))).constData(),
             QFile::encodeName(payload + QStringLiteral("/usr")).constData(),
             copy_options::recursive | copy_options::copy_symlinks);
        if (!QDir().rename(payload, release))
            throw Error(QStringLiteral("Cannot install the AppImage backend"));
    }
    return release;
}

QString installConfig(const QDir &assets, const QDir &state, const QDir &unitDir) {
    const auto custom = qEnvironmentVariable("AUDIO_MATRIX_CONFIG");
    if (!custom.isEmpty()) {
        const QFileInfo path(custom);
        if (!path.isFile())
            throw Error(QStringLiteral("Missing Audio Matrix configuration %1").arg(custom));
        return path.canonicalFilePath();
    }
    const QFileInfo mainUnit(unitDir.filePath(units.first()));
    const auto legacy = QDir::homePath() + QStringLiteral("/.local/share/audio-matrix/matrix.conf");
    if ((mainUnit.isSymLink() || (mainUnit.exists() && !readText(mainUnit.filePath()).startsWith(managedHeader))) &&
        QFileInfo(legacy).isFile())
        return legacy;

    const auto config = state.filePath(QStringLiteral("matrix.conf"));
    if (!QFileInfo::exists(config)) {
        auto choices = unassigned;
        try {
            const auto output = QString::fromUtf8(run(QStringLiteral("pactl"), {QStringLiteral("get-default-sink")}, 3000)).trimmed();
            if (isHardwareOutput(output))
                choices[0] = output;
        } catch (const Error &) {
            // Device selection is available once the PulseAudio server is ready.
        }
        writeText(config, replaceOutputTargets(readText(assets.filePath(QStringLiteral("matrix.conf"))), choices));
    }
    return config;
}
}

int makeConfigCommand(const QStringList &args) {
    if (args.size() != 2)
        throw Error(QStringLiteral("Usage: make-config INPUT OUTPUT"));
    auto config = replaceOutputTargets(readText(args[0]), unassigned);
    const auto mic = microphoneTarget(config);
    if (!mic.hasMatch())
        throw Error(QStringLiteral("Missing Voice Mic configuration"));
    config.replace(mic.capturedStart(1), mic.capturedLength(1), DisconnectedMic);
    config.replace(QStringLiteral("\\u00b7 MAXWELL"), QStringLiteral("\\u00b7 A0"));
    config.replace(QStringLiteral("\\u00b7 SPDIF"), QStringLiteral("\\u00b7 A1"));
    writeText(args[1], config);
    return 0;
}

int restartUpdatedAudioCommand(const QStringList &args) {
    if (!args.isEmpty())
        throw Error("Usage: restart-updated-audio");
    const QDir assets(QCoreApplication::applicationDirPath() + "/../share/audio-matrix");
    const QDir state = appImageState();
    const FileLock lock(state.filePath("setup.lock"));
    const QDir bin(state.filePath("releases/" + releaseId(assets) + "/usr/bin"));
    const QDir unitDir(settingsDir() + "/systemd/user");
    QStringList restart;
    // Keep custom units and later manual installations out of this update.
    auto include = [&](const QString &name, const QString &program) {
        const QFileInfo file(unitDir.filePath(name));
        if (!file.isFile() || file.isSymLink()) return;
        const auto unit = readText(file.filePath());
        if (unit.startsWith(managedHeader) && unit.contains("\nExecStart=:" + unitQuote(bin.filePath(program))))
            restart.append(name);
    };
    include("audio-matrix.service", "audio-matrix-helper");
    include("audio-matrix-participants.service", "audio-matrix-participant");
    if (!restart.isEmpty())
        systemctl(QStringList{"try-restart"} + restart);
    return 0;
}

int setupServicesCommand(const QStringList &args) {
    const bool deferAudioRestart = args.size() == 2 && args.last() == "--defer-audio-restart";
    if (args.size() != 1 && !deferAudioRestart)
        throw Error(QStringLiteral("Usage: setup-services APPDIR [--defer-audio-restart]"));
    const QDir appdir(args[0]);
    const QDir assets(appdir.filePath(QStringLiteral("usr/share/audio-matrix")));
    const QDir state = appImageState();
    const QDir unitDir(settingsDir() + QStringLiteral("/systemd/user"));
    for (const auto *program : {"systemctl", "pipewire", "pactl", "pw-dump", "pw-cli", "pw-link", "pw-loopback", "pw-metadata", "stdbuf"}) {
        if (QStandardPaths::findExecutable(QString::fromLatin1(program)).isEmpty())
            throw Error(QStringLiteral("Audio Matrix requires %1. Install PipeWire and its PulseAudio tools.")
                            .arg(QString::fromLatin1(program)));
    }

    mkdir(state.path());
    const FileLock lock(state.filePath(QStringLiteral("setup.lock")));
    const QDir usr(installRelease(appdir, assets, state) + QStringLiteral("/usr"));
    const auto config = installConfig(assets, state, unitDir);
    const auto runtimeAssets = usr.filePath(QStringLiteral("share/audio-matrix"));
    const auto pluginDir = usr.filePath(QStringLiteral("lib/audio-matrix"));
    const QFileInfo deep(state.filePath(QStringLiteral("deep.so")));
    const QFileInfo installedDeep(pluginDir + QStringLiteral("/deep.so"));
    if (deep.isFile() && !installedDeep.exists() && !installedDeep.isSymLink() &&
        !QFile::link(deep.filePath(), installedDeep.filePath()))
        throw Error(QStringLiteral("Cannot link the installed DeepFilterNet plugin"));

    const QHash<QString, QString> values = {
        {QStringLiteral("CONFIG"), unitQuote(config)},
        {QStringLiteral("CONFIG_ENV"), unitQuote(QStringLiteral("AUDIO_MATRIX_CONFIG=") + config)},
        {QStringLiteral("SOFA_ENV"), unitQuote(QStringLiteral("AUDIO_MATRIX_SOFA=") + runtimeAssets +
                                               QStringLiteral("/MIT_KEMAR_normal_pinna.sofa"))},
        {QStringLiteral("SETTINGS_ENV"), unitQuote(QStringLiteral("XDG_CONFIG_HOME=") + settingsDir())},
        {QStringLiteral("DATA_ENV"), unitQuote(QStringLiteral("XDG_DATA_HOME=") +
                                              QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))},
        {QStringLiteral("PLUGIN_ENV"), unitQuote(QStringLiteral("LADSPA_PATH=") + pluginDir)},
        {QStringLiteral("DEEP_ENV"), unitQuote(QStringLiteral("AUDIO_MATRIX_DEEP_PATH=") + deep.filePath())},
        {QStringLiteral("PARTICIPANTS"), unitQuote(usr.filePath(QStringLiteral("bin/audio-matrix-participant")))},
        {QStringLiteral("PANEL"), unitQuote(usr.filePath(QStringLiteral("bin/panel")))},
        {QStringLiteral("HELPER"), unitQuote(usr.filePath(QStringLiteral("bin/audio-matrix-helper")))},
        {QStringLiteral("BUSES"), unitQuote(runtimeAssets + QStringLiteral("/10-channels.conf"))},
        {QStringLiteral("DEFAULTS_MODE"), state.exists(QStringLiteral("legacy-defaults")) ? QString{} : QStringLiteral(" --saved-only")},
    };
    const FileLock layoutLock(runtimeDir() + "/audio-matrix-layout.lock");
    const FileLock routingLock(runtimeDir() + "/audio-matrix-discord.lock");
    const bool managed = installUnits(assets, unitDir, values, deferAudioRestart);
    QJsonArray graph;
    try {
        graph = dumpGraph();
    } catch (const Error &error) {
        QTextStream(stderr) << error.what() << '\n';
    }
    if (managed && !deferAudioRestart && !graph.isEmpty())
        graph = verifyFilters(config, graph);
    // A custom/masked Discord setup must not prevent the rest of the mixer starting.
    const auto issue = DiscordA2{}.check(graph, deferAudioRestart ? DiscordA2::Mode::DeferredInstall
                                                                 : DiscordA2::Mode::Install);
    if (!issue.isEmpty()) QTextStream(stderr) << issue << '\n';
    QTextStream(stdout) << config << '\n';
    return 0;
}
}
