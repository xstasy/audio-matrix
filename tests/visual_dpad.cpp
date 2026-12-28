#include "visual_dpad.h"
#include <QApplication>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QtTest/QTest>
#include <fcntl.h>
#include <linux/input.h>
#include <unistd.h>

namespace Viz {
namespace {
QByteArray bits(std::initializer_list<int> keys) {
    constexpr int width = sizeof(unsigned long) * 8;
    QList<unsigned long> words;
    for (int code : keys) {
        while (words.size() <= code / width)
            words.append(0);
        words[code / width] |= 1UL << (code % width);
    }
    QByteArrayList result;
    for (auto word : words)
        result.prepend(QByteArray::number(qulonglong(word), 16));
    return result.join(' ');
}

// Write a synthetic evdev packet through a pipe. Never access a live controller.
struct Controller {
    int fd[2]{-1, -1};
    Controller() { pipe2(fd, O_NONBLOCK | O_CLOEXEC); }
    ~Controller() {
        if (fd[1] >= 0)
            close(fd[1]);
    }
    void event(int type, int code, int value) {
        input_event e{};
        e.type = type;
        e.code = code;
        e.value = value;
        QCOMPARE(write(fd[1], &e, sizeof(e)), ssize_t(sizeof(e)));
    }
    void sync() {
        event(EV_SYN, SYN_REPORT, 0);
        QApplication::processEvents();
    }
};
} // namespace

class VisualDpadTest : public QObject {
    Q_OBJECT
  private slots:
    void devices() {
        const auto hat = bits({ABS_HAT0Y});
        QVERIFY(VisualDpad::gamepad(bits({BTN_SOUTH}), hat));
        QVERIFY(VisualDpad::gamepad(bits({BTN_JOYSTICK}), hat));
        QVERIFY(VisualDpad::gamepad(bits({BTN_DPAD_UP, BTN_DPAD_DOWN}), {}));
        QVERIFY(!VisualDpad::gamepad(bits({KEY_UP, KEY_DOWN}), hat));
        QVERIFY(!VisualDpad::gamepad(bits({BTN_MOUSE}), hat));
        QVERIFY(!VisualDpad::gamepad(bits({BTN_SOUTH}), bits({ABS_Y, ABS_HAT0X})));
        QVERIFY(!VisualDpad::gamepad({}, {}));
    }

    void focusedTab() {
        QTemporaryDir empty;
        QVERIFY(empty.isValid());
        QStackedWidget tabs;
        auto page = new QWidget;
        auto mixer = new QWidget;
        tabs.addWidget(mixer);
        tabs.addWidget(page);
        QList<int> directions;
        auto pad = new VisualDpad(page, [&](int direction) { directions.append(direction); });
        pad->directory = empty.path();
        tabs.show();
        QVERIFY(QTest::qWaitForWindowActive(&tabs));
        QVERIFY(!pad->hotplug.isActive());
        tabs.setCurrentWidget(page);
        QTRY_VERIFY(pad->hotplug.isActive());
        QVERIFY(pad->devices.isEmpty());

        Controller first, second;
        QVERIFY(first.fd[0] >= 0 && second.fd[0] >= 0);
        pad->watch("event1", first.fd[0]);
        pad->watch("event2", second.fd[0]);
        first.event(EV_ABS, ABS_HAT0X, -1);
        first.event(EV_ABS, ABS_Y, 1);
        first.event(EV_KEY, KEY_UP, 1);
        first.event(EV_KEY, BTN_SOUTH, 1);
        first.sync();
        QVERIFY(directions.isEmpty());
        first.event(EV_ABS, ABS_HAT0Y, -1);
        first.sync();
        first.event(EV_ABS, ABS_HAT0Y, -1);
        first.event(EV_KEY, BTN_DPAD_UP, 1);
        first.sync();
        first.event(EV_KEY, BTN_DPAD_UP, 2);
        first.sync();
        QCOMPARE(directions, QList<int>{-1});
        first.event(EV_KEY, BTN_DPAD_UP, 0);
        first.event(EV_ABS, ABS_HAT0Y, 0);
        first.sync();
        first.event(EV_ABS, ABS_HAT0Y, 1);
        first.sync();
        second.event(EV_KEY, BTN_DPAD_DOWN, 1);
        second.sync();
        second.event(EV_KEY, BTN_DPAD_DOWN, 0);
        second.sync();
        second.event(EV_KEY, BTN_DPAD_UP, 1);
        second.sync();
        QCOMPARE(directions, QList<int>({-1, 1, 1, -1}));

        first.event(EV_SYN, SYN_DROPPED, 0);
        first.event(EV_ABS, ABS_HAT0Y, -1);
        first.sync();
        QVERIFY(!pad->devices.contains("event1"));
        close(second.fd[1]);
        second.fd[1] = -1;
        QTRY_VERIFY(pad->devices.isEmpty());
        QCOMPARE(directions.size(), 4);

        Controller reconnected;
        pad->watch("event1", reconnected.fd[0]);
        reconnected.event(EV_KEY, BTN_DPAD_DOWN, 2); // Held before opening.
        reconnected.sync();
        QCOMPARE(directions.size(), 4);
        reconnected.event(EV_KEY, BTN_DPAD_DOWN, 1);
        reconnected.event(EV_SYN, SYN_REPORT, 0);
        tabs.setCurrentWidget(mixer);
        QVERIFY(!pad->hotplug.isActive());
        QVERIFY(pad->devices.isEmpty());
        QCOMPARE(fcntl(reconnected.fd[0], F_GETFD), -1);
        tabs.setCurrentWidget(page);
        QApplication::processEvents();
        QCOMPARE(directions.size(), 4);
        QVERIFY(pad->hotplug.isActive());

        Controller focused;
        pad->watch("event2", focused.fd[0]);
        focused.event(EV_KEY, BTN_DPAD_UP, 1);
        focused.event(EV_SYN, SYN_REPORT, 0);
        qApp->applicationStateChanged(Qt::ApplicationInactive);
        QVERIFY(page->isVisible());
        QVERIFY(!pad->hotplug.isActive());
        QVERIFY(pad->devices.isEmpty());
        QCOMPARE(fcntl(focused.fd[0], F_GETFD), -1);
        qApp->applicationStateChanged(Qt::ApplicationActive);
        QApplication::processEvents();
        QVERIFY(pad->hotplug.isActive());
        QCOMPARE(directions.size(), 4);
        tabs.hide();
        QVERIFY(!pad->hotplug.isActive());
    }
};
} // namespace Viz

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    Viz::VisualDpadTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "visual_dpad.moc"
