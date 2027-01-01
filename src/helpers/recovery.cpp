#include "formats.h"
#include "common.h"
#include "devices.h"
#include "nodes.h"
#include "../layout.h"
#include "a1_recovery.h"
#include "discord_a2.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusReply>
#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSocketNotifier>
#include <QTextStream>
#include <QThread>
#include <QTimer>

#include <csignal>
#include <optional>
#include <sys/signalfd.h>
#include <time.h>
#include <unistd.h>

namespace Matrix {
namespace {
const QStringList Portals{"plasma-xdg-desktop-portal-kde.service", "xdg-desktop-portal.service"};
const QStringList MatrixUnits{"audio-matrix.service", "audio-matrix-defaults.service"};
const QStringList AudioStack{"pipewire.service", "pipewire-pulse.service", "wireplumber.service"};
constexpr double Cooldown = 120;
constexpr int HealthIntervalMs = 20000;
const QString Systemd = "org.freedesktop.systemd1";
const QString SessionTarget = "/org/freedesktop/systemd1/unit/graphical_2dsession_2etarget";
const QString Properties = "org.freedesktop.DBus.Properties";

enum class Event { None, Portal, Crash, Manual };

void log(const QString &message) {
    QTextStream(stdout) << message << Qt::endl;
}

QString report(const QSet<QString> &issues) {
    auto sorted = issues.values();
    sorted.sort();
    return sorted.isEmpty() ? QStringLiteral("Healthy") : sorted.join(", ");
}

QJsonArray arrayOutput(const QString &program, const QStringList &args = {}) {
    const auto result = parseJson(run(program, args, 5000));
    if (!result.isArray())
        throw Error(program + " did not return a JSON array");
    return result.array();
}

QJsonArray pulseList(const QString &kind) {
    return arrayOutput("pactl", {"-f", "json", "list", kind});
}

QSet<QString> inspectGraph(QJsonArray &graph) {
    QStringList targets;
    try {
        targets = outputTargets(readText(configPath()));
    } catch (const Error &) {
        return {"Invalid output configuration"};
    }
    if (targets.size() < 2)
        return {"Invalid output configuration"};

    try {
        graph = dumpGraph();
        QHash<QString, QJsonValue> devices;
        for (const auto &value : pulseList("sinks")) {
            const auto sink = value.toObject();
            devices.insert(sink.value("name").toString(), sink.value("index"));
        }
        QHash<QString, QJsonValue> routes;
        for (const auto &value : pulseList("sink-inputs")) {
            const auto stream = value.toObject();
            routes.insert(stream.value("properties").toObject().value("node.name").toString(), stream.value("sink"));
        }

        QSet<QString> issues;
        const auto layout = MatrixLayout::load();
        const auto routeTags = OutputSlotTags + QStringList{"stream"};
        for (qsizetype index = 0; index < routeTags.size(); ++index) {
            if (!layout.enabled(index)) continue;
            const auto endpoint = index == 2 ? QStringLiteral("bus_stream") : targets[index];
            const auto output = QStringLiteral("A%1").arg(index);
            if (Playback::reserved(endpoint)) continue;
            if (!devices.contains(endpoint)) {
                issues.insert(index == 2 ? output : output + " offline");
                continue;
            }
            for (const auto &channel : layout.buses) {
                const auto node = QStringLiteral("bus_%1_%2_out").arg(channel.id, routeTags[index]);
                if (routes.value(node) != devices.value(endpoint)) {
                    issues.insert(output + " routes");
                    break;
                }
            }
        }

        bool voiceMic = false;
        for (const auto &source : pulseList("sources"))
            voiceMic |= source.toObject().value("name").toString() == QStringLiteral("voice_out");
        if (!voiceMic)
            issues.insert("Voice Mic");

        for (const auto &value : graph) {
            const auto object = value.toObject();
            if (object.value("type").toString() != QStringLiteral("PipeWire:Interface:Node"))
                continue;
            const auto info = object.value("info").toObject();
            if (info.value("state").toString() == QStringLiteral("error") &&
                QJsonDocument(info.value("props").toObject()).toJson(QJsonDocument::Compact).toLower()
                    .contains("discord_capture"))
                issues.insert("Discord capture");
        }
        return issues;
    } catch (const Error &error) {
        log(QString::fromUtf8(error.what()));
        return {"audio server"};
    }
}

QSet<QString> checkAudio(QJsonArray &graph) {
    auto issues = inspectGraph(graph);
    const auto units = Portals + MatrixUnits + AudioStack;
    QStringList states;
    try {
        const auto output = run("systemctl", QStringList{"--user", "show", "-p", "ActiveState", "--value"} + units,
                                5000);
        states = QString::fromUtf8(output).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    } catch (const Error &error) {
        log(QString::fromUtf8(error.what()));
    }
    for (qsizetype index = 0; index < units.size(); ++index) {
        if (states.value(index) != QStringLiteral("active"))
            issues.insert(units[index]);
    }
    return issues;
}

void restart(const QStringList &units) {
    if (units.isEmpty())
        return;
    log(QStringLiteral("Restarting %1").arg(units.join(' ')));
    try {
        run("systemctl", QStringList{"--user", "restart"} + units, 30000);
    } catch (const Error &error) {
        log(QString::fromUtf8(error.what()));
    }
}

Event journalEvent(const QJsonObject &entry) {
    const auto uid = QString::number(getuid());
    if (entry.value("COREDUMP_COMM").toString() == QStringLiteral("Discord") &&
        entry.value("COREDUMP_UID").toString() == uid)
        return Event::Crash;
    if (entry.value("_UID").toString() != uid)
        return Event::None;

    const auto message = entry.value("MESSAGE").toString();
    static const QRegularExpression rendererCrash(
        QStringLiteral("render-process-gone\\s*\\{\\s*reason:\\s*['\"](crashed|oom|abnormal-exit)['\"]"));
    static const QRegularExpression portalError(
        QStringLiteral("PipeWire remote error|can't import mem id|error changing node state"),
        QRegularExpression::CaseInsensitiveOption);
    if ((entry.value("SYSLOG_IDENTIFIER").toString().compare("discord", Qt::CaseInsensitive) == 0 ||
         entry.value("_COMM").toString().compare("discord", Qt::CaseInsensitive) == 0) &&
        rendererCrash.match(message).hasMatch())
        return Event::Crash;
    if (Portals.contains(entry.value("_SYSTEMD_USER_UNIT").toString()) && portalError.match(message).hasMatch())
        return Event::Portal;
    return Event::None;
}

QStringList journalArguments() {
    QStringList args{"-b", "-f", "-n0", "-o", "json",
                     "--output-fields=MESSAGE,_UID,_COMM,SYSLOG_IDENTIFIER,COREDUMP_COMM,COREDUMP_UID,_SYSTEMD_USER_UNIT",
                     "COREDUMP_COMM=Discord", "+", "SYSLOG_IDENTIFIER=discord", "+", "_COMM=Discord", "+",
                     "_COMM=discord"};
    for (const auto &unit : Portals)
        args << "+" << ("_SYSTEMD_USER_UNIT=" + unit);
    return args;
}

double monotonicSeconds() {
    timespec time{};
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        throw Error("Could not read the recovery clock");
    return static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_nsec) / 1e9;
}

class Watchdog : public QObject {
    Q_OBJECT
public:
    Watchdog(const QString &directory, bool manageA2) : status_(directory + "/status"), stamp_(directory + "/last") {
        if (manageA2) discord_.emplace();
        journal_.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        QObject::connect(&journal_, &QProcess::readyReadStandardOutput, &journal_, [this] {
            while (journal_.canReadLine()) {
                const auto entry = QJsonDocument::fromJson(journal_.readLine());
                if (entry.isObject())
                    deliver(journalEvent(entry.object()));
            }
        });
        QObject::connect(&journal_, &QProcess::finished, &journal_, [](int, QProcess::ExitStatus) {
            log("Journal monitor stopped");
            QCoreApplication::exit(1);
        });
        QObject::connect(&health_, &QTimer::timeout, &health_, [this] {
            guard([this] { publish(report(check())); });
        });
        a1Timer_.setSingleShot(true);
        a1Timer_.setTimerType(Qt::PreciseTimer);
        connect(&a1Timer_, &QTimer::timeout, this, &Watchdog::checkA1);
    }

    void start() {
        log("Watching for Discord crashes");
        journal_.start("journalctl", journalArguments());
        if (!journal_.waitForStarted(5000))
            throw Error("Could not start journal monitor: " + journal_.errorString());
        publish(report(check()));
        health_.start(HealthIntervalMs);

        // A lingering user manager can start us well before desktop login
        // and keep us alive after logout. Watch the desktop, not tray startup.
        auto bus = QDBusConnection::sessionBus();
        const auto subscribe = QDBusMessage::createMethodCall(Systemd, "/org/freedesktop/systemd1",
                                                              Systemd + ".Manager", "Subscribe");
        watchingSession_ = bus.connect(Systemd, SessionTarget, Properties, "PropertiesChanged",
                                       this, SLOT(checkA1())) &&
                           bus.call(subscribe, QDBus::Block, 1000).type() == QDBusMessage::ReplyMessage;
        checkA1();
    }

    void deliver(Event event) {
        if (event == Event::None)
            return;
        guard([&] {
            handle(event);
            health_.start(HealthIntervalMs);
        });
    }

private slots:
    void checkA1() {
        auto request = QDBusMessage::createMethodCall(Systemd, SessionTarget, Properties, "GetAll");
        request << Systemd + ".Unit";
        const QDBusReply<QVariantMap> reply = QDBusConnection::sessionBus().call(request, QDBus::Block, 1000);
        const auto unit = reply.value();
        const auto login = unit.value("ActiveEnterTimestampMonotonic").toLongLong() / 1000;
        const auto now = qint64(monotonicSeconds() * 1000);
        int delay = 0;
        if (unit.value("ActiveState") == "active" && login > 0 && login <= now)
            delay = a1_.poll(login, now);
        if (delay > 0) {
            const auto elapsed = qint64(monotonicSeconds() * 1000) - now;
            a1Timer_.start(int(qMax<qint64>(1, delay - elapsed)));
        } else if (!watchingSession_ || !reply.isValid()) {
            a1Timer_.start(5000);
        } else {
            a1Timer_.stop();
        }
    }

private:
    template<class Action>
    void guard(Action action) {
        try {
            action();
        } catch (const Error &error) {
            log(QString::fromUtf8(error.what()));
            QCoreApplication::exit(1);
        }
    }

    QSet<QString> check(DiscordA2::Mode mode = DiscordA2::Mode::Automatic) {
        FileLock lock(runtimeDir() + "/audio-matrix-layout.lock");
        QJsonArray graph;
        auto issues = checkAudio(graph);
        if (!graph.isEmpty()) {
            try {
                recoverVoiceRecorders(recorders_, graph);
                MicRecoveryTrace trace("watchdog");
                ++trace.attempts;
                recoverMicrophone(trace, graph);
            } catch (const Error &error) {
                // A failed mic repair never warrants restarting the filters.
                log(QStringLiteral("Could not check Voice Mic routes: ") + error.what());
            }
        }
        if (discord_) {
            if (mode == DiscordA2::Mode::Automatic && !recoveryEnabled("automatic"))
                mode = DiscordA2::Mode::Inspect;
            const auto issue = discord_->check(graph, mode);
            if (!issue.isEmpty()) issues.insert(issue);
        }
        return issues;
    }

    void publish(const QString &message) { writeText(status_, message); }

    void handle(Event event) {
        const auto now = monotonicSeconds();
        if (event == Event::Portal) {
            portal_ = now;
            return;
        }
        const bool manual = event == Event::Manual;
        if (!manual && !recoveryEnabled("automatic"))
            return;
        const auto kind = manual ? QStringLiteral("manual") : QStringLiteral("crash");

        bool haveStamp = false;
        const auto last = QFile::exists(stamp_) ? readText(stamp_).trimmed().toDouble(&haveStamp) : 0;
        if (haveStamp && now >= last && now - last < Cooldown) {
            log(kind + " skipped during cooldown");
            publish("Recovery cooldown · " + report(check()));
            return;
        }
        writeText(stamp_, QString::number(now, 'f', 6));
        log("Recovery requested: " + kind);
        recover(manual, portal_ && now - *portal_ < Cooldown);
        portal_.reset();
    }

    void recover(bool manual, bool portalError) {
        publish("Checking audio…");
        QThread::sleep(2);
        auto issues = check(manual ? DiscordA2::Mode::Manual : DiscordA2::Mode::Automatic);
        log("Before recovery: " + report(issues));
        if (manual || portalError || issues.contains("Discord capture")) {
            restart(Portals);
        } else {
            QStringList failedPortals;
            for (const auto &unit : Portals) {
                if (issues.contains(unit))
                    failedPortals.append(unit);
            }
            restart(failedPortals);
        }

        const QSet<QString> filterIssues{"Voice Mic", MatrixUnits.first(), "A0 routes", "A1 routes", "A2 routes"};
        if (issues.intersects(filterIssues))
            restart(MatrixUnits);
        else if (issues.contains(MatrixUnits.last()))
            restart({MatrixUnits.last()});

        QThread::sleep(2);
        issues = check();
        log("After soft recovery: " + report(issues));
        auto remaining = issues;
        const auto ignored = Portals + MatrixUnits + QStringList{"A0 offline", "A1 offline", "Invalid output configuration"};
        for (const auto &issue : ignored)
            remaining.remove(issue);
        // A missing player or a custom policy cannot be fixed by restarting
        // the entire audio stack. Only the original graph faults escalate.
        for (const auto &issue : issues)
            if (issue.startsWith("Discord A2 ")) remaining.remove(issue);
        if (!remaining.isEmpty() && recoveryEnabled("full") && (manual || recoveryEnabled("automatic"))) {
            publish("Restarting audio…");
            restart(AudioStack + MatrixUnits);
            restart(Portals);
            QThread::sleep(3);
            issues = check();
        }
        publish(report(issues));
        log("Recovery finished: " + report(issues));
    }

    std::optional<DiscordA2> discord_;
    SavedRoutePolicy recorders_;
    QString status_;
    QString stamp_;
    std::optional<double> portal_;
    QProcess journal_;
    QTimer health_;
    A1Recovery a1_;
    QTimer a1Timer_;
    bool watchingSession_ = false;
};

class ReloadSignal {
public:
    ReloadSignal() {
        sigset_t mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGUSR1);
        if (sigprocmask(SIG_BLOCK, &mask, &previous_) != 0)
            throw Error("Could not monitor recovery reload requests");
        fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
        if (fd < 0) {
            sigprocmask(SIG_SETMASK, &previous_, nullptr);
            throw Error("Could not open recovery signal monitor");
        }
    }

    ~ReloadSignal() {
        close(fd);
        sigprocmask(SIG_SETMASK, &previous_, nullptr);
    }

    int fd;

private:
    sigset_t previous_{};
};
} // namespace

int recoveryCommand(const QStringList &args) {
    if (!args.isEmpty() && args != QStringList{"--discord-a2"})
        throw Error("Usage: audio-matrix-helper recovery [--discord-a2]");
    ReloadSignal signal;
    Watchdog watchdog(runtimeDir() + "/audio-matrix-recovery", !args.isEmpty());
    QSocketNotifier reload(signal.fd, QSocketNotifier::Read);
    QObject::connect(&reload, &QSocketNotifier::activated, &reload, [&] {
        signalfd_siginfo info{};
        while (read(signal.fd, &info, sizeof(info)) == sizeof(info))
            watchdog.deliver(Event::Manual);
    });
    watchdog.start();
    return QCoreApplication::exec();
}
} // namespace Matrix

#include "recovery.moc"
