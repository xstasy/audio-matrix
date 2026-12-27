#include "headset.h"
#include "arctis.h"
#include "common.h"
#include "discord_a2.h"
#include "maxwell.h"
#include "maxwell_activity.h"
#include "maxwell_recovery.h"

#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSocketNotifier>
#include <QTimer>
#include <QtEndian>
#include <cerrno>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <linux/usbdevice_fs.h>
#include <memory>
#include <poll.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace Matrix {
namespace {
QByteArray attribute(const QString &file) {
    QFile input(file);
    return input.open(QIODevice::ReadOnly) ? input.readAll().trimmed() : QByteArray{};
}

struct Device {
    int vendor, product;
    QString audio, control, commandPath, eventPath;
    QByteArray usbDev;
    const Arctis::Model *model = nullptr;
    bool dongle = false;
};

int hex(const QString &path) { return attribute(path).toInt(nullptr, 16); }

Device discover(int card) {
    Device d{};
    // Audio and control interfaces have different numbers. Resolve their
    // common USB ancestor since the serial can be all zeroes.
    auto path = QFileInfo(QString("/sys/class/sound/card%1/device").arg(card)).canonicalFilePath();
    if (path.isEmpty()) throw Error("Audio device disconnected");
    d.audio = QFileInfo(path).absolutePath();
    d.vendor = hex(d.audio + "/idVendor");
    d.product = hex(d.audio + "/idProduct");
    d.control = d.audio;
    if (d.vendor == 0x1038 && d.product == 0x1294) {
        // Arctis Pro Wireless uses two siblings under the base station's hub.
        QStringList siblings;
        const QDir hub(QFileInfo(d.audio).absolutePath());
        for (const auto &path : hub.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (hex(path.filePath() + "/idVendor") == d.vendor && hex(path.filePath() + "/idProduct") == 0x1290)
                siblings << path.canonicalFilePath();
        if (siblings.size() != 1) throw Error("Cannot identify Arctis Pro Wireless control device");
        d.control = siblings.first();
        d.product = 0x1290;
    }
    d.model = Arctis::model(d.vendor, d.product);
    const auto wireless = Maxwell::wireless(d.vendor, d.product);
    if (!d.model && !wireless) return d;
    d.dongle = wireless.value_or(false);
    if (d.dongle) d.usbDev = attribute(d.control + "/dev");
    for (const auto &node : QDir("/sys/class/hidraw").entryList({"hidraw*"}, QDir::Dirs)) {
        const auto hid = QFileInfo("/sys/class/hidraw/" + node + "/device").canonicalFilePath();
        if (!hid.startsWith(d.control + "/")) continue;
        const auto path = "/dev/" + node;
        if (d.model) {
            bool ok;
            const int number = attribute(hid + "/../bInterfaceNumber").toInt(&ok, 16);
            if (!ok) continue;
            if (number == d.model->eventInterface) d.eventPath = path;
            if (number != d.model->commandInterface) continue;
        } else if (!attribute(hid + "/report_descriptor").contains(QByteArray::fromHex("0613ff"))) {
            continue;
        }
        if (!d.commandPath.isEmpty()) throw Error("Ambiguous headset control interface");
        d.commandPath = path;
    }
    if (d.commandPath.isEmpty()) throw Error("Headset control interface missing");
    return d;
}

class Handle {
  public:
    Handle() = default;
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    int fd = -1;
    ~Handle() { if (fd >= 0) ::close(fd); }
    void open(const Device &device, const QString &path, int mode) {
        fd = ::open(QFile::encodeName(path).constData(), mode | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) throw Error("Cannot open " + path + " for headset status");
        hidraw_devinfo info{};
        // A hotplug may reassign the same hidraw number between enumeration and open.
        if (ioctl(fd, HIDIOCGRAWINFO, &info) < 0 || quint16(info.vendor) != device.vendor ||
            quint16(info.product) != device.product ||
            !QFileInfo("/sys/class/hidraw/" + QFileInfo(path).fileName() + "/device").canonicalFilePath()
                 .startsWith(device.control + "/"))
            throw Error("Headset reconnected during discovery");
    }
};

QByteArray readPacket(int fd) {
    char packet[512];
    const auto size = ::read(fd, packet, sizeof(packet));
    return size > 0 ? QByteArray(packet, size) : QByteArray{};
}

QByteArray maxwellReport(int fd, Maxwell::Poll &round) {
    char input[62] = {7};
    const auto count = ioctl(fd, HIDIOCGINPUT(sizeof(input)), input);
    if (count != sizeof(input) || input[0] != 7) round.silent = false;
    if (count >= 3 && input[1]) {
        round.silent = false;
        return QByteArray(input, count);
    }
    char packet[64];
    const auto n = ::read(fd, packet, sizeof(packet));
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return {};
    if (n == sizeof(input) && packet[0] == 7 && !packet[1]) return {};
    round.silent = false;
    return n > 0 ? QByteArray(packet, n) : QByteArray{};
}

std::optional<int> maxwellQuery(int fd, Maxwell::Query query, bool dongle, Maxwell::Poll &round) {
    const bool probe = query == Maxwell::Query::ReceiverVersion;
    // The control endpoint can retain replies across opens. Never accept an
    // old switch value or a queued battery notification as the new answer.
    int empty = 0;
    for (int i = 0; empty < 2; ++i) {
        if (i >= 32) return {};
        empty = maxwellReport(fd, round).isEmpty() ? empty + 1 : 0;
        if (probe && !round.silent) return {};
        if (empty < 2) ::usleep(5000);
    }
    const auto request = Maxwell::request(query, dongle);
    if (::write(fd, request.constData(), request.size()) != request.size()) {
        round.silent = false;
        return {};
    }
    Maxwell::Response response(query);
    QElapsedTimer deadline;
    deadline.start();
    do {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 15) < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            round.silent = false;
            return {};
        }
        const auto report = maxwellReport(fd, round);
        if (probe && !round.silent) return {};
        if (auto result = response.feed(report)) {
            round.answered = true;
            return result;
        }
    } while (deadline.elapsed() < (probe ? 1500 : query == Maxwell::Query::Battery ? 900 : 500));
    return {};
}

bool idleForReset() {
    if (!recoveryEnabled("maxwell")) return false;
    try {
        return Maxwell::safeToReset(parseJson(run("pw-dump", {"-N"}, 600)).array());
    } catch (const Error &) {
        return false;
    }
}

// Only ever reset the USB device shared by this ALSA card and its FF13
// control interface. Bus addresses and hidraw numbers can both be reused.
bool resetMaxwell(const Device &device, int hid, Maxwell::Recovery &recovery) {
    if (!Maxwell::wireless(device.vendor, device.product).value_or(false) || device.audio != device.control)
        return false;
    const int bus = attribute(device.control + "/busnum").toInt();
    const int number = attribute(device.control + "/devnum").toInt();
    if (bus <= 0 || number <= 0 || device.usbDev.isEmpty()) return false;
    const auto path = QString("/dev/bus/usb/%1/%2").arg(bus, 3, 10, QLatin1Char('0'))
                                                  .arg(number, 3, 10, QLatin1Char('0'));
    Handle usb;
    usb.fd = ::open(QFile::encodeName(path).constData(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (usb.fd < 0) {
        // A missing udev rule can persist for the whole session.
        static bool warned = false;
        if (!warned && (errno == EACCES || errno == EPERM)) {
            qWarning().noquote() << "Maxwell recovery needs USB read/write permission on" << path;
            warned = true;
        }
        return false;
    }
    struct stat st{};
    if (fstat(usb.fd, &st) || !S_ISCHR(st.st_mode)) return false;
    const auto dev = QByteArray::number(major(st.st_rdev)) + ':' + QByteArray::number(minor(st.st_rdev));
    unsigned char descriptor[18];
    if (dev != device.usbDev || QFileInfo("/sys/dev/char/" + dev).canonicalFilePath() != device.control ||
        ::read(usb.fd, descriptor, sizeof(descriptor)) != sizeof(descriptor) ||
        descriptor[0] != 18 || descriptor[1] != 1 ||
        qFromLittleEndian<quint16>(descriptor + 8) != device.vendor ||
        qFromLittleEndian<quint16>(descriptor + 10) != device.product)
        return false;

    // A late reply while pw-dump was running cancels the reset.
    Maxwell::Poll late;
    maxwellReport(hid, late);
    if (!late.silent || !recovery.claim()) return false;
    qInfo().noquote() << "Resetting unresponsive Maxwell receiver" << path;
    if (ioctl(usb.fd, USBDEVFS_RESET, 0) < 0 && errno != ENODEV)
        qErrnoWarning("Maxwell USB reset failed");
    return true; // Re-discover both interfaces, even on failure.
}

QJsonObject managerCall(const QString &owner, const QString &method) {
    auto call = QDBusMessage::createMethodCall(owner, "/name/giacomofurlan/ArctisManager/Next/Status",
                                               "name.giacomofurlan.ArctisManager.Next.Status", method);
    call.setAutoStartService(false);
    auto reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 300);
    if (reply.type() != QDBusMessage::ReplyMessage) return {};
    return QJsonDocument::fromJson(reply.arguments().value(0).toString().toUtf8()).object();
}

QString managerOwner() {
    auto *bus = QDBusConnection::sessionBus().interface();
    if (!bus) return {};
    return bus->serviceOwner("name.giacomofurlan.ArctisManager.Next").value();
}

bool singleArctis() {
    int count = 0;
    const QDir devices("/sys/bus/usb/devices");
    for (const auto &name : devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (name.contains(':')) continue;
        const auto path = devices.filePath(name);
        if (hex(path + "/idVendor") == 0x1038 && Arctis::model(0x1038, hex(path + "/idProduct")))
            ++count;
    }
    return count == 1;
}

bool maxwellPower(const Device &device) {
    if (!device.dongle) return true;
    QList<int> attached;
    const QDir devices("/sys/bus/usb/devices");
    for (const auto &name : devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (name.contains(':')) continue;
        const auto path = devices.filePath(name);
        if (hex(path + "/idVendor") == 0x3329) attached.append(hex(path + "/idProduct"));
    }
    return Maxwell::usbPowered(device.product, attached);
}

// One child per physical receiver keeps blocking USB ioctls off the UI thread.
// The parent owns routing and discards the child as soon as its binding changes.
class Reader {
  public:
    Reader(const Device &target, bool mic, bool visible, bool watch)
        : device(target), mic(mic), visible(visible), watch(watch) {
        if (device.model) owner = managerOwner();
        if (!owner.isEmpty()) return;
        command.open(device, device.commandPath, O_RDWR);
        if (watch && device.dongle) {
            const auto port = QFileInfo(device.control).fileName();
            recovery.emplace(runtimeDir() + "/audio-matrix-maxwell-" + port + "-" +
                             QString::number(device.product, 16) + ".reset");
            uptime.start();
        }
        if (!device.eventPath.isEmpty()) {
            if (device.commandPath == device.eventPath) eventFd = command.fd;
            else {
                try {
                    events.open(device, device.eventPath, O_RDONLY);
                    eventFd = events.fd;
                } catch (const Error &) {
                    // Status polling still works without a separate listener.
                }
            }
        }
    }

    void publish() const {
        QJsonObject message;
        if (watch) {
            QElapsedTimer now;
            now.start();
            message["observed"] = now.msecsSinceReference();
        }
        if (mic && status.muted && (!device.model || status.connected == true))
            message["muted"] = *status.muted;
        if (visible) {
            if (status.level) message["level"] = *status.level;
            if (status.level && usbPowered) message["usbPowered"] = true;
            if (status.dock) message["dock"] = *status.dock;
            if (status.left) message["left"] = *status.left;
            if (status.right) message["right"] = *status.right;
        }
        printJson(message);
    }

    bool arctisQuery(const QByteArray &request) {
        const int fd = command.fd;
        // Discard replies to expired transactions, keeping push notifications.
        for (int i = 0; ; ++i) {
            auto packet = readPacket(fd);
            if (packet.isEmpty()) break;
            if (i >= 32) return false;
            if (fd == eventFd && Arctis::event(*device.model, packet, status)) publish();
        }
        if (::write(fd, request.constData(), request.size()) != request.size()) return false;
        QElapsedTimer wait;
        wait.start();
        while (wait.elapsed() < 450) {
            pollfd p{fd, POLLIN, 0};
            if (::poll(&p, 1, qMax(0, 450 - int(wait.elapsed()))) <= 0 || !(p.revents & POLLIN)) break;
            const auto packet = readPacket(fd);
            if (Arctis::reply(*device.model, request, packet, status)) return true;
            if (fd == eventFd && Arctis::event(*device.model, packet, status)) publish();
        }
        return false;
    }

    bool refreshMaxwell(bool battery) {
        Maxwell::Poll round;
        if (mic) {
            auto mute = maxwellQuery(command.fd, Maxwell::Query::Mute, device.dongle, round);
            status.muted = mute ? std::optional<bool>(*mute != 0) : std::nullopt;
            if (watch && battery) publish();
        }
        if (battery) {
            status.level = maxwellQuery(command.fd, Maxwell::Query::Battery, device.dongle, round);
            batteryInterval = status.level ? 30000 : 5000;
            if (!mic && recovery && round.silent)
                maxwellQuery(command.fd, Maxwell::Query::Mute, true, round);
        }
        if (mic && recovery && round.silent) {
            // An earlier cached level must not mask a silent radio.
            status.level.reset();
            lastBattery.invalidate();
        }
        if (mic && !status.muted && !status.level) retry.start();
        if (!recovery) return true;
        auto idle = [this] {
            publish(); // Keep the panel watchdog alive across the probe and both snapshots.
            return idleForReset();
        };
        auto silent = [this] {
            Maxwell::Poll probe;
            maxwellQuery(command.fd, Maxwell::Query::ReceiverVersion, true, probe);
            return probe.silent;
        };
        if (recovery->shouldReset(round, uptime.elapsed(), idle, silent))
            return !resetMaxwell(device, command.fd, *recovery);
        return true;
    }

    bool refresh() {
        const auto model = device.model;
        if (!model && visible && (!lastPower.isValid() || lastPower.hasExpired(2000) || !lastBattery.isValid())) {
            const bool powered = maxwellPower(device);
            if (powered != usbPowered) lastBattery.invalidate();
            usbPowered = powered;
            lastPower.start();
        }
        const bool battery = visible && (!lastBattery.isValid() || lastBattery.elapsed() >= batteryInterval);
        if (model && managerOwner() != owner) return false;
        if (!owner.isEmpty()) {
            // LAM merges status categories across devices. Never attribute
            // another unit's mute to this mic, or launch a daemon on demand.
            status = {};
            if ((visible || (mic && model->mute)) && singleArctis() &&
                managerCall(owner, "GetCurrentDevice")["pid"].toInt() == device.product)
                Arctis::lamStatus(*model, managerCall(owner, "GetStatus"), status);
        } else if (command.fd >= 0) {
            // A receiver can re-enumerate between audio snapshots with the
            // same ALSA card and hidraw number. The old handle stays dead.
            pollfd connection{command.fd, 0, 0};
            if (::poll(&connection, 1, 0) > 0 && (connection.revents & (POLLERR | POLLHUP | POLLNVAL)))
                return false;
            if (retry.isValid() && retry.elapsed() < 4000) { publish(); return true; }
            retry.invalidate();
            if (battery) lastBattery.start();
            // An exclusive non-blocking lock only during a transaction leaves
            // firmware tools free to take the device between reads.
            const auto queries = model ? Arctis::queries(*model, battery, mic) : QList<QByteArray>{};
            if (model ? !queries.isEmpty() : (mic || battery)) {
                if (flock(command.fd, LOCK_EX | LOCK_NB) != 0) return false;
                if (model) {
                    for (const auto &query : queries) {
                        if (!arctisQuery(query)) {
                            // On the 7 and Nova 3 the values arrive in separate
                            // reports. A failed battery request must not lose mute.
                            if (model->protocol == Arctis::Protocol::Seven && query[1] == 0x18) {
                                status.level.reset();
                                continue;
                            }
                            if ((model->protocol == Arctis::Protocol::Seven && query[1] == 0x30) ||
                                (model->protocol == Arctis::Protocol::Nova3 && query[1] == 0x52))
                                status.muted.reset();
                            else
                                status = {};
                            retry.start();
                            lastBattery.invalidate();
                            break;
                        }
                        if (status.connected == false) break;
                    }
                } else if (!refreshMaxwell(battery)) return false;
                flock(command.fd, LOCK_UN);
            }
        }
        publish();
        return true;
    }

    int run() {
        QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
        QTimer poll;
        poll.setTimerType(Qt::PreciseTimer);
        auto tick = [this] {
            if (!refresh()) QCoreApplication::quit();
        };
        QObject::connect(&poll, &QTimer::timeout, tick);
        QObject::connect(&input, &QSocketNotifier::activated, [&] {
            char flags[64];
            const auto n = ::read(STDIN_FILENO, flags, sizeof(flags));
            if (n <= 0) return QCoreApplication::quit();
            visible = flags[n-1] == '1';
            lastBattery.invalidate();
            if (visible) {
                tick();
                poll.start(1000);
            }
        });
        std::unique_ptr<QSocketNotifier> notifications;
        if (eventFd >= 0) {
            notifications = std::make_unique<QSocketNotifier>(eventFd, QSocketNotifier::Read);
            QObject::connect(notifications.get(), &QSocketNotifier::activated, [this] {
                const auto packet = readPacket(eventFd);
                if (packet.isEmpty() && (errno == EAGAIN || errno == EINTR)) return;
                if (packet.isEmpty()) return QCoreApplication::quit();
                if (Arctis::event(*device.model, packet, status)) publish();
            });
        }
        poll.start(1000);
        if (!refresh()) return 1;
        return QCoreApplication::exec();
    }

  private:
    Device device;
    bool mic, visible, watch;
    bool usbPowered = false;
    int batteryInterval = 30000;
    QString owner;
    Handle command, events;
    int eventFd = -1;
    Arctis::Status status;
    std::optional<Maxwell::Recovery> recovery;
    QElapsedTimer uptime;
    QElapsedTimer lastBattery, lastPower, retry;
};
} // namespace

int headsetCommand(const QStringList &args) {
    bool ok;
    const int card = args.value(0).toInt(&ok);
    if (!ok || card < 0) throw Error("Usage: headset ALSA_CARD [watch mic|output visible|hidden]");
    const auto device = discover(card);
    const bool watch = args.value(1) == "watch";
    if (device.commandPath.isEmpty()) {
        if (!watch) throw Error("Unsupported headset");
        return 77;
    }
    Reader reader(device, !watch || args.value(2) == "mic", args.value(3) != "hidden", watch);
    if (watch) return reader.run();
    return reader.refresh() ? 0 : 1;
}
} // namespace Matrix
