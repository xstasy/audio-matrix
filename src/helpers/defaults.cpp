#include <QFileInfo>
#include <QCoreApplication>
#include <sys/prctl.h>
#include <csignal>
#include "formats.h"
#include "common.h"
#include "devices.h"
#include "nodes.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <chrono>
#include <future>
#include <optional>

namespace Matrix {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

const QHash<QString, QStringList> DefaultRoutes{
    {"spotify", {"bus_aux", "xaudioiv"}},
    {"Google Chrome", {"bus_media", "xaudioiv"}},
    {"pengvin-audio", {"bus_game"}},
    {"xaudioiv", {"PengVIn"}},
};
bool virtualBus(const QString &node) {
    static const QRegularExpression name("^bus_(game|chat|media|aux|x[0-9a-f]{12})$");
    return name.match(node).hasMatch();
}
const QSet<QString> Channels{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};
const QRegularExpression PortAdded{
    QStringLiteral(R"(^\+\s*(\d+)\s+(.+):(?:output|playback|input|monitor)_(FL|FR|FC|LFE|RL|RR|SL|SR)$)")};
// pw-link reports a removed cable as "- LINK |-> PORT voice_in:input_…"
// even when both endpoints survive and no new port event will follow.
const QRegularExpression MicrophonePort{
    QStringLiteral(R"(^(?:\+\s*\d+\s+(?:voice_in:input_|(?:alsa_input|bluez_input)\..+:(?:capture|output)_)|-\s*\d+\s+\|->\s*\d+\s+voice_in:input_))")};

bool stereo(const QString &channel) {
    return channel == QLatin1String("FL") || channel == QLatin1String("FR");
}

bool watchedPort(const QString &node, const QString &channel) {
    if (virtualBus(node))
        return true;
    const auto targets = DefaultRoutes.value(node);
    if (std::any_of(targets.begin(), targets.end(), [](const QString &target) { return virtualBus(target); }))
        return true;
    if (!stereo(channel))
        return false;
    if (DefaultRoutes.contains(node))
        return true;
    for (const auto &destinations : DefaultRoutes) {
        if (destinations.contains(node))
            return true;
    }
    return false;
}

qint64 id(const QJsonValue &value) {
    return value.isString() ? value.toString().toLongLong() : value.toInteger();
}

using Links = QSet<QPair<qint64, qint64>>;

void restoreDefaults(const QJsonArray &objects, const Links &managed, const QSet<qint64> &changed) {
    struct Port {
        qint64 id;
        qint64 node;
        QString name;
    };
    QHash<qint64, QString> nodes;
    QList<Port> ports;
    Links linked;
    for (const auto &value : objects) {
        const auto object = value.toObject();
        const auto type = object.value("type").toString();
        const auto info = object.value("info").toObject();
        const auto props = info.value("props").toObject();
        if (type.endsWith(QLatin1String(":Node")))
            nodes.insert(id(object.value("id")), props.value("node.name").toString());
        else if (type.endsWith(QLatin1String(":Port")))
            ports.append({id(object.value("id")), id(props.value("node.id")), props.value("port.name").toString()});
        else if (type.endsWith(QLatin1String(":Link")))
            linked.insert({id(info.value("output-port-id")), id(info.value("input-port-id"))});
    }

    for (const auto &source : ports) {
        const auto sourceName = nodes.value(source.node);
        if (Playback::reserved(sourceName)) continue;
        const auto destinations = DefaultRoutes.value(sourceName);
        if (destinations.isEmpty())
            continue;
        const bool radio = sourceName == QLatin1String("xaudioiv");
        const auto prefix = radio ? QStringLiteral("monitor_") : QStringLiteral("output_");
        if (!source.name.startsWith(prefix))
            continue;
        const auto channel = source.name.mid(prefix.size());
        if (!Channels.contains(channel))
            continue;
        const auto targetPort = (radio ? QStringLiteral("input_") : QStringLiteral("playback_")) + channel;
        // A stereo radio feed only uses FL/FR. Virtual buses preserve all matching speakers.
        for (const auto &target : ports) {
            const auto targetName = nodes.value(target.node);
            if (target.name != targetPort || !destinations.contains(targetName) ||
                managed.contains({source.node, target.node}) ||
                (!stereo(channel) && !virtualBus(targetName)) ||
                (!changed.contains(source.id) && !changed.contains(target.id)) ||
                linked.contains({source.id, target.id}))
                continue;
            query("pw-link", {QString::number(source.id), QString::number(target.id)});
        }
    }
}

struct MicrophoneWatcher {
    bool pending = false;
    std::future<MicRecovery> check;
    Clock::time_point retryAt;

    // An event takes precedence over the timer. Never overlap checks or
    // block other saved routes while Pulse negotiates a new capture.
    std::optional<Clock::time_point> poll() {
        const auto now = Clock::now();
        if (check.valid()) {
            if (!pending && now < retryAt)
                return retryAt;
            if (check.wait_for(0ms) != std::future_status::ready)
                return now + 50ms;
            if (check.get() == MicRecovery::Retry)
                pending = true;
        }
        if (!pending)
            return {};
        pending = false;
        retryAt = now + 1s;
        check = std::async(std::launch::async, [] {
            try {
                return recoverMicrophone();
            } catch (const std::exception &) {
                // The device can change profiles in the middle of a repair.
                return MicRecovery::Retry;
            }
        });
        return retryAt;
    }
};

} // namespace

int defaultsCommand(const QStringList &args) {
    const bool savedOnly = args == QStringList{QStringLiteral("--saved-only")};
    if (!args.isEmpty() && !savedOnly)
        throw Error(QStringLiteral("Usage: defaults [--saved-only]"));

    QProcess formats;
    // Keep rate negotiation running when the panel is closed. The service
    // unit owns both processes and restarts them together.
    const bool manageFormats = QFileInfo::exists(configPath()) && outputTargets(readText(configPath())).size() >= 2;
    if (manageFormats) {
        formats.setProcessChannelMode(QProcess::ForwardedChannels);
        formats.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
        formats.start(QCoreApplication::applicationFilePath(), {"formats", "watch"});
        if (!formats.waitForStarted(4000))
            throw Error(QStringLiteral("Could not start the playback format controller"));
    }
    QProcess monitor;
    monitor.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    monitor.start(QStringLiteral("stdbuf"), {"-oL", "pw-link", "-mioIl"});
    if (!monitor.waitForStarted(4000))
        throw Error(QStringLiteral("Could not watch PipeWire ports: %1").arg(monitor.errorString()));

    SavedRoutePolicy policy;
    QSet<qint64> changed;
    MicrophoneWatcher microphone;
    std::optional<Clock::time_point> batch = Clock::now() + 450ms;
    while (monitor.state() != QProcess::NotRunning) {
        while (monitor.canReadLine()) {
            const auto line = QString::fromUtf8(monitor.readLine()).trimmed();
            if (!batch)
                batch = Clock::now() + 450ms;
            if (MicrophonePort.match(line).hasMatch()) {
                microphone.pending = true;
                continue;
            }
            const auto added = PortAdded.match(line);
            if (added.hasMatch() && watchedPort(added.captured(2), added.captured(3)))
                changed.insert(added.captured(1).toLongLong());
        }

        const auto micWake = microphone.poll();
        const auto now = Clock::now();
        const auto reconcileAt = batch ? batch : policy.retryAt;
        if (reconcileAt && now >= *reconcileAt) {
            batch.reset();
            policy.retryAt.reset();
            try {
                if (savedOnly || changed.isEmpty()) {
                    synchronizeRoutes(policy);
                } else {
                    synchronizeRoutes(policy, [&](const QJsonArray &graph, const Links &managed) {
                        restoreDefaults(graph, managed, changed);
                    });
                }
            } catch (const std::exception &error) {
                QTextStream(stderr) << "Could not restore audio routes: " << error.what() << Qt::endl;
            }
            changed.clear();
        }

        auto next = batch ? batch : policy.retryAt;
        if (micWake && (!next || *micWake < *next))
            next = micWake;
        int timeout = next ? int(std::max(std::chrono::duration_cast<std::chrono::milliseconds>(*next - Clock::now()), 1ms).count()) : -1;
        if (manageFormats) {
            if (formats.waitForFinished(1) || formats.state() == QProcess::NotRunning)
                throw Error(QStringLiteral("The playback format controller stopped"));
            timeout = timeout < 0 ? 2000 : std::min(timeout, 2000);
        }
        monitor.waitForReadyRead(timeout);
    }
    throw Error(QStringLiteral("PipeWire port monitor stopped"));
}

} // namespace Matrix
