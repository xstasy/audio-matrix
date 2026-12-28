#include "visual_dpad.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QSocketNotifier>
#include <QWidget>
#include <QWindow>
#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <unistd.h>

namespace Viz {
namespace {
constexpr int wordBits = sizeof(unsigned long) * 8;

QByteArray capabilities(const QString &name, const QString &type) {
    QFile file("/sys/class/input/" + name + "/device/capabilities/" + type);
    return file.open(QIODevice::ReadOnly) ? file.readAll().trimmed() : QByteArray();
}

// sysfs prints hexadecimal words most significant first.
bool has(const QByteArray &bitmap, int code) {
    const auto words = bitmap.split(' ');
    return words.value(words.size() - 1 - code / wordBits).toULong(nullptr, 16) & (1UL << (code % wordBits));
}

// EVIOCSMASK affects only our own descriptor. Exclude the other keys and
// high-rate analog axes even if the device exposes several input functions.
bool filter(int fd, unsigned type, std::initializer_list<int> codes) {
    unsigned long bits[(KEY_CNT + wordBits - 1) / wordBits]{};
    for (int code : codes)
        bits[code / wordBits] |= 1UL << (code % wordBits);
    input_mask mask{type, sizeof(bits), reinterpret_cast<quintptr>(bits)};
    return ioctl(fd, EVIOCSMASK, &mask) == 0;
}

struct Pad {
    int hat = 0, last = 0;
    bool up = false, down = false;
    int update(const input_event &event) {
        if (event.type == EV_ABS && event.code == ABS_HAT0Y)
            hat = qBound(-1, event.value, 1);
        if (event.type == EV_KEY && event.value != 2) {
            if (event.code == BTN_DPAD_UP)
                up = event.value;
            if (event.code == BTN_DPAD_DOWN)
                down = event.value;
        }
        // A single physical press may send both a hat and a button report.
        if (event.type != EV_SYN || event.code != SYN_REPORT || (up && down))
            return 0;
        const int direction = hat ? hat : int(down) - int(up);
        if (direction == last)
            return 0;
        last = direction;
        return direction;
    }
};
} // namespace

VisualDpad::VisualDpad(QWidget *page, std::function<void(int)> step)
    : QObject(page), page(page), step(std::move(step)) {
    page->installEventFilter(this);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive)
            refresh();
        else
            stop();
    });
    connect(qApp, &QGuiApplication::focusWindowChanged, this, &VisualDpad::refresh);
    connect(&hotplug, &QTimer::timeout, this, &VisualDpad::scan);
    hotplug.setInterval(1500);
    refresh();
}

VisualDpad::~VisualDpad() {
    stop();
}

void VisualDpad::stop() {
    hotplug.stop();
    for (const auto &name : devices.keys())
        detach(name);
}

bool VisualDpad::eventFilter(QObject *, QEvent *event) {
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide)
        refresh();
    return false;
}

bool VisualDpad::foreground() const {
    return page->isVisible() && QApplication::applicationState() == Qt::ApplicationActive &&
           QApplication::focusWindow();
}

void VisualDpad::refresh() {
    if (!foreground())
        stop();
    else if (!hotplug.isActive()) {
        hotplug.start();
        scan();
    }
}

bool VisualDpad::gamepad(const QByteArray &keys, const QByteArray &axes) {
    return (has(keys, BTN_DPAD_UP) && has(keys, BTN_DPAD_DOWN)) ||
           (has(axes, ABS_HAT0Y) && (has(keys, BTN_GAMEPAD) || has(keys, BTN_JOYSTICK)));
}

void VisualDpad::scan() {
    const QDir input(directory);
    for (const auto &name : input.entryList({"event*"}, QDir::System | QDir::Readable | QDir::NoSymLinks)) {
        if (devices.contains(name) || !gamepad(capabilities(name, "key"), capabilities(name, "abs")))
            continue;
        const int fd = open(QFile::encodeName(input.filePath(name)), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            continue;
        if (filter(fd, EV_KEY, {BTN_DPAD_UP, BTN_DPAD_DOWN}) && filter(fd, EV_ABS, {ABS_HAT0Y}))
            watch(name, fd);
        else
            close(fd);
    }
}

void VisualDpad::watch(const QString &name, int fd) {
    auto notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    devices.insert(name, notifier);
    connect(notifier, &QSocketNotifier::activated, this, [this, name, fd, pad = Pad{}]() mutable {
        if (!foreground()) {
            stop();
            return;
        }
        input_event events[32];
        const auto bytes = read(fd, events, sizeof(events));
        if (bytes < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (bytes <= 0) {
            detach(name);
            return;
        }
        for (size_t i = 0; i < size_t(bytes) / sizeof(input_event); ++i) {
            const auto &event = events[i];
            // Reopen after an overrun with a fresh queue and no held state.
            if (event.type == EV_SYN && event.code == SYN_DROPPED) {
                detach(name);
                return;
            }
            if (const int direction = pad.update(event)) {
                step(direction);
                if (!devices.contains(name))
                    return;
            }
        }
    });
}

void VisualDpad::detach(const QString &name) {
    auto notifier = devices.take(name);
    notifier->setEnabled(false);
    close(notifier->socket());
    notifier->deleteLater();
}
} // namespace Viz
