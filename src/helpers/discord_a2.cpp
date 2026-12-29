#include "discord_a2.h"
#include "common.h"
#include "devices.h"
#include "../layout.h"
#include "../fluxer.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <optional>

namespace Matrix {
bool recoveryEnabled(const QString &key) {
    QSettings settings(settingsDir() + "/LocalAudio/Recovery.ini", QSettings::IniFormat);
    const auto value = settings.value(key, true).toString().trimmed().toLower();
    const QStringList enabledValues{"true", "yes", "on", "1"};
    return settings.status() == QSettings::NoError && enabledValues.contains(value);
}

namespace {
const QString unit = "audio-matrix-discord.service";
const QString policy = "90-discord-a2.conf";
const QString script = "discord-a2.lua";

struct Asset {
    QString path;
    QString desired;
    bool changed;
    bool substantive;
};

Asset prepare(const QString &directory, const QString &name) {
    const QFileInfo file(QDir(directory).filePath(name));
    const auto payload = readText(":/routing/" + name);
    const auto header = (name == script ? QString("--") : QString("#")) + " Managed by the Audio Matrix AppImage\n";
    const auto desired = header + payload;
    if (file.isSymLink() || (file.exists() && !file.isFile()))
        throw Error("unmanaged " + name);
    const auto old = file.exists() ? readText(file.filePath()) : QString{};
    // Adopt the standalone installation without recycling a working player.
    // Recognize both standalone versions shipped before managed headers.
    if (file.exists() && !old.startsWith(header) && old != payload &&
        !(name == script && QList<QByteArray>{"7d5cea72d16aa44d66ba571139e32a0cb696d889d987704c3dccd0e29af17417",
             "d32a6074ca18d84b838965efc6d5c1be07ae11aa560ab8525871d95be5f91cac"}.contains(
                 QCryptographicHash::hash(old.toUtf8(), QCryptographicHash::Sha256).toHex())))
        throw Error("unmanaged " + name);
    return {file.filePath(), desired, old != desired, old != desired && old != payload};
}

void save(const Asset &asset) {
    if (!asset.changed) return;
    if (!QDir().mkpath(QFileInfo(asset.path).absolutePath()))
        throw Error("cannot create directory for " + asset.path);
    writeText(asset.path, asset.desired);
}

void systemctl(const QStringList &args) {
    QTextStream(stderr) << "Discord A2: " << args.join(' ') << Qt::endl;
    run("systemctl", QStringList{"--user"} + args, 15000);
}

QHash<QString, QString> unitState() {
    const auto result = query("systemctl", {"--user", "show", "-p",
        "LoadState,FragmentPath,ActiveState,UnitFileState,NeedDaemonReload,MainPID", unit});
    QHash<QString, QString> fields;
    for (const auto &line : QString::fromUtf8(result.out).split('\n')) {
        const auto equals = line.indexOf('=');
        if (equals > 0)
            fields.insert(line.left(equals), line.mid(equals + 1));
    }
    if (fields.value("LoadState").isEmpty() ||
        (result.exitCode && fields.value("LoadState") != "not-found"))
        throw Error("cannot inspect player service");
    return fields;
}

QString invocation() {
    return QString::fromUtf8(run("systemctl", {"--user", "show", "-p", "InvocationID",
                                               "--value", "wireplumber.service"})).trimmed();
}

struct Playback {
    int sink = -1;
    int player = -1;
    int links = 0;
    bool capturing = false;
    bool matrix = false;
};

Playback inspect(const QJsonArray &graph, const QString &pid) {
    Playback result;
    for (const auto &value : graph) {
        const auto node = value.toObject();
        if (node["type"] != "PipeWire:Interface:Node") continue;
        const auto info = node["info"].toObject();
        const auto props = info["props"].toObject();
        const auto name = props["node.name"].toString();
        const auto binary = props["application.process.binary"].toString();
        if (name == "bus_stream" && props["media.class"] == "Audio/Sink")
            result.sink = node["id"].toInt();
        if (name == "bus_game" && props["media.class"] == "Audio/Sink")
            result.matrix = true;
        if (name == "matrix_discord_clock" && binary == "pacat" && info["state"] == "running" &&
            props["target.object"] == "bus_stream" && props["application.process.id"].toVariant().toString() == pid)
            result.player = node["id"].toInt();
        if (Fluxer::isReader(props) || name == "discord_capture" || props["application.name"] == "discord_capture" ||
            (props["media.class"] == "Stream/Input/Audio" &&
             (binary.contains("discord", Qt::CaseInsensitive) || binary.compare("fluxer", Qt::CaseInsensitive) == 0)))
            result.capturing = true;
    }
    if (result.player >= 0 && result.sink >= 0) {
        for (const auto &value : graph) {
            const auto object = value.toObject();
            if (object["type"] != "PipeWire:Interface:Link") continue;
            const auto info = object["info"].toObject();
            if (info["state"] == "active" && info["input-node-id"].toInt() == result.sink &&
                info["output-node-id"].toInt() == result.player)
                ++result.links;
        }
    }
    return result;
}
} // namespace

void setDiscordPlayerEnabled(bool enabled) {
    const auto service = settingsDir() + "/systemd/user/" + unit;
    // A standalone source install may have no Discord integration. Never
    // start or stop a masked service or a user's own replacement.
    const QFileInfo file(service);
    if (!file.exists() || file.isSymLink() || !file.isFile() ||
        !readText(service).startsWith("# Managed by the Audio Matrix AppImage\n")) return;
    if (QFileInfo::exists(settingsDir() + "/wireplumber/wireplumber.conf.d/" + policy + ".disabled"))
        return;
    const auto state = unitState();
    if (state.value("FragmentPath") != service || state.value("LoadState") != "loaded") return;
    if (enabled) {
        if (state.value("UnitFileState") != "enabled") systemctl({"enable", unit});
        if (state.value("ActiveState") != "active") systemctl({"start", unit});
    } else {
        if (state.value("ActiveState") == "active" || state.value("ActiveState") == "activating")
            systemctl({"stop", unit});
        if (state.value("UnitFileState") == "enabled") systemctl({"disable", unit});
    }
}

QString DiscordA2::check(const QJsonArray &graph, Mode mode) {
    try {
        const auto issue = reconcile(graph, mode);
        if (issue.isEmpty()) retry_.invalidate();
        return issue.isEmpty() ? QString{} : "Discord A2 " + issue;
    } catch (const Error &error) {
        if (mode == Mode::Automatic) retry_.start();
        return "Discord A2 " + QString::fromUtf8(error.what());
    }
}

QString DiscordA2::reconcile(const QJsonArray &graph, Mode mode) {
    const auto confDir = settingsDir() + "/wireplumber/wireplumber.conf.d";
    if (QFileInfo::exists(confDir + "/" + policy + ".disabled")) return {};

    // Avoid races between a new AppImage installation and the previous watchdog.
    std::optional<FileLock> lock;
    if (mode != Mode::Install && mode != Mode::DeferredInstall) {
        lock.emplace(runtimeDir() + "/audio-matrix-discord.lock", true);
        if (!lock->locked()) return "setup in progress";
    }
    const bool enabled = MatrixLayout::load().a2;
    const bool automatic = mode == Mode::Automatic;
    const bool repair = mode != Mode::Inspect && !(automatic && retry_.isValid() && retry_.elapsed() < 120000);

    // Preflight all three paths before changing any of them. A masked unit,
    // unrelated script or symlink belongs to the user.
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const auto lua = prepare(data + "/wireplumber/scripts", script);
    const auto conf = prepare(confDir, policy);
    const auto service = prepare(settingsDir() + "/systemd/user", unit);
    const auto state = unitState();
    const auto fragment = state.value("FragmentPath");
    if ((!fragment.isEmpty() && fragment != service.path) || state.value("LoadState").startsWith("masked"))
        return "unmanaged player service";
    if (enabled && !QFileInfo("/usr/bin/pacat").isExecutable())
        return "requires /usr/bin/pacat";
    const auto playback = inspect(graph, state.value("MainPID"));
    const auto pending = runtimeDir() + "/audio-matrix-discord.pending";
    const bool policyChanged = lua.substantive || conf.substantive;
    // Persist an explicit deferral across watchdog checks and normal desktop
    // launches. A new WirePlumber invocation has already read the new policy.
    const auto held = QStringLiteral("deferred:");
    if (policyChanged || (mode == Mode::DeferredInstall && QFileInfo::exists(pending))) {
        if (!repair) return "files need repair";
        const auto current = invocation();
        const auto previous = QFileInfo::exists(pending) ? readText(pending) : QString{};
        if (policyChanged || previous == current) {
            const bool hold = mode == Mode::DeferredInstall || previous == held + current;
            writeText(pending, hold ? held + current : current);
        }
    }
    if (lua.changed || conf.changed || service.changed) {
        if (!repair) return "files need repair";
        save(lua);
        save(conf);
        save(service);
    }
    if (service.changed || state.value("NeedDaemonReload") == "yes" || state.value("LoadState") == "not-found") {
        if (!repair) return "service needs reload";
        systemctl({"daemon-reload"});
    }
    if (enabled && state.value("UnitFileState") != "enabled") {
        if (!repair) return "player disabled";
        systemctl({"enable", unit});
    }

    bool deferred = false;
    if (QFileInfo::exists(pending)) {
        const auto current = invocation();
        const auto marker = readText(pending);
        if (marker == current || marker == held + current || current.isEmpty()) {
            deferred = !repair || !recoveryEnabled("full") ||
                       (mode != Mode::Manual && marker.startsWith(held)) ||
                       (mode != Mode::Manual && !current.isEmpty() && (graph.isEmpty() || playback.capturing));
            if (!deferred) {
                systemctl({"restart", "wireplumber.service"});
            }
        }
        if (!deferred && !QFile::remove(pending))
            throw Error("cannot clear pending reload");
    }

    if (!enabled) {
        if (repair && (state.value("ActiveState") == "active" || state.value("UnitFileState") == "enabled"))
            setDiscordPlayerEnabled(false);
        return deferred ? QString("WirePlumber reload pending") : QString{};
    }
    if (playback.sink < 0 && playback.matrix) {
        if (!repair) return "bus missing";
        restoreStreamBus();
    }
    const bool active = state.value("ActiveState") == "active";
    const bool lost = active && playback.sink >= 0 && playback.links < 2;
    // A transient link rebuild or a single incomplete snapshot must not
    // disconnect the monitor used by a live share.
    const bool confirmed = playerMissing_ || mode == Mode::Manual;
    playerMissing_ = lost;
    // A deleted unit file can be restored under a healthy active process.
    // Keep the monitor serial stable across file repairs.
    if (!active || lost) {
        if (!repair || (lost && !confirmed))
            return "player offline";
        if (state.value("ActiveState") == "activating" || (automatic && playback.sink < 0 && !playback.matrix))
            return "waiting for player";
        if (automatic) retry_.start();
        if (state.value("ActiveState") == "failed")
            systemctl({"reset-failed", unit});
        systemctl({active ? "restart" : "start", unit});
        playerMissing_ = false;
        if (mode != Mode::Install) return "checking player";
    }
    return deferred ? QString("WirePlumber reload pending") : QString{};
}
}
