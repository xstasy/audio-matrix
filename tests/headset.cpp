#include "../src/helpers/maxwell.h"
#include "../src/helpers/maxwell_recovery.h"
#include "headset_battery.h"
#include "headset_monitor.h"
#include "mic_tray.h"

#include <QtTest>
#include <QHelpEvent>
#include <QToolTip>

class HeadsetTest : public QObject {
    Q_OBJECT
  private slots:
    void maxwell() {
        using namespace Maxwell;
        for (auto pid : {0x4b18, 0x4b19, 0x4b28, 0x4b29, 0x4ba8, 0x4ba9})
            QVERIFY(wireless(0x3329, pid) == true);
        for (auto pid : {0x4b1a, 0x4b1e, 0x4b2a, 0x4b2e})
            QVERIFY(wireless(0x3329, pid) == false);
        QVERIFY(!wireless(0x3329, 0xffff));
        QVERIFY(!wireless(0x1038, 0x4b28));
        QCOMPARE(request(Query::Mute, true), QByteArray::fromHex("060880055a040001092200") + QByteArray(51, 0));
        QCOMPARE(request(Query::Battery, false), QByteArray::fromHex("060700055a0300d60c00") + QByteArray(52, 0));
        QCOMPARE(request(Query::ReceiverVersion, true), QByteArray::fromHex("060700055a0300071c00") + QByteArray(52, 0));
        const auto parse = [](Query query, const QByteArray &report) { return Response(query).feed(report); };
        Response fragments(Query::Mute);
        QVERIFY(!fragments.feed(QByteArray::fromHex("070500055b060001")));
        QVERIFY(fragments.feed(QByteArray::fromHex("07050009220000ff")) == 0);
        QVERIFY(parse(Query::Battery, QByteArray::fromHex("071000055b0300d60c00055d0500d60c00004c")) == 76);
        auto mute = QByteArray::fromHex("070a00055b0600010922000000");
        QVERIFY(parse(Query::Mute, mute) == 1);
        mute[12] = char(0xff);
        QVERIFY(parse(Query::Mute, mute) == 0);
        mute[12] = 1;
        QVERIFY(!parse(Query::Mute, mute));
        QVERIFY(!parse(Query::Mute, mute.left(12)));
        mute[12] = 0;
        mute[9] = 0x24;
        QVERIFY(!parse(Query::Mute, mute));
        QVERIFY(!parse(Query::Battery, QByteArray::fromHex("070700055b0300d60c00")));
        auto level = QByteArray::fromHex("070900055d0500d60c000000");
        QVERIFY(parse(Query::Battery, level) == 0);
        level[11] = 100;
        QVERIFY(parse(Query::Battery, level) == 100);
        level[9] = 2;
        QVERIFY(!parse(Query::Battery, level));
        level[9] = 0;
        level[11] = 101;
        QVERIFY(!parse(Query::Battery, level));
    }

    void maxwellPower() {
        using Maxwell::usbPowered;
        QVERIFY(usbPowered(0x4b1a, {}));
        QVERIFY(usbPowered(0x4b2e, {}));
        QVERIFY(!usbPowered(0x4b28, {0x4b28}));
        QVERIFY(usbPowered(0x4b28, {0x4b28, 0x4b2e}));
        QVERIFY(usbPowered(0x4b19, {0x4b19, 0x4b1a}));
        QVERIFY(!usbPowered(0x4b28, {0x4b28, 0x4b1e, 0x4b2a}));
        QVERIFY(!usbPowered(0x4b28, {0x4b28, 0x4b28, 0x4b2e}));
        QVERIFY(!usbPowered(0x4b28, {0x4b28, 0x4b2e, 0x4b2e}));
        QVERIFY(!usbPowered(0x4b28, {0x4b28, 0x4ba8, 0x4b2e}));
        QVERIFY(!usbPowered(0x0000, {0x4b2e}));
    }

    void receiverRecovery() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("10-2-4b28.reset");
        Maxwell::Recovery recovery(path);
        const Maxwell::Poll silent{}, traffic{false, false}, answer{false, true};
        bool safe = true, receiverSilent = false;
        int probes = 0;
        const auto check = [&](int at, Maxwell::Poll result) {
            return recovery.shouldReset(result, at, [&] { return safe; }, [&] {
                ++probes;
                return receiverSilent;
            });
        };
        QVERIFY(!check(0, silent));
        QVERIFY(!check(500, silent));
        QVERIFY(!check(4000, silent));
        QVERIFY(!check(8000, traffic)); // Partial reply, ACK or error breaks the streak.
        QCOMPARE(probes, 0);
        QVERIFY(!check(12000, silent));
        QVERIFY(!check(16000, silent));
        QVERIFY(!check(20000, silent)); // A sleeping headset with a healthy receiver.
        QCOMPARE(probes, 1);
        safe = false;
        receiverSilent = true;
        for (int t = 30000; t <= 50000; t += 4000) QVERIFY(!check(t, silent));
        QCOMPARE(probes, 1);
        safe = true;
        // The route becomes busy after the preflight but before the ioctl.
        QVERIFY(!recovery.shouldReset(silent, 60000, [&] { return safe; }, [&] {
            safe = false;
            return true;
        }));
        QVERIFY(!check(70000, answer)); // Recovered during the call. Cancel pending reset.
        safe = true;
        QVERIFY(!check(74000, silent));
        QVERIFY(!check(78000, silent));
        QVERIFY(check(82000, silent));
        QCOMPARE(probes, 2);
        QVERIFY(recovery.claim());
        QVERIFY(!recovery.claim());

        // Replacement reader on the same physical port must respect the latch.
        Maxwell::Recovery replacement(path);
        const auto always = [] { return true; };
        QVERIFY(!replacement.shouldReset(answer, 0, always, always));
        QVERIFY(QFile::exists(path));
        QFile marker(path);
        QVERIFY(marker.open(QIODevice::ReadWrite));
        QVERIFY(marker.setFileTime(QDateTime::currentDateTime().addSecs(-65), QFile::FileModificationTime));
        marker.close();
        for (int t = 0; t < 100000; t += 5000)
            QVERIFY(!replacement.shouldReset(silent, t, always, always));
        QVERIFY(!replacement.shouldReset(traffic, 110000, always, always));
        QVERIFY(QFile::exists(path));
        QVERIFY(!replacement.shouldReset(answer, 115000, always, always));
        QVERIFY(!QFile::exists(path));
        QVERIFY(!replacement.shouldReset(silent, 120000, always, always));
        QVERIFY(!replacement.shouldReset(silent, 124000, always, always));
        QVERIFY(replacement.shouldReset(silent, 128000, always, always));
    }

    void routes() {
        QMap<QString, int> cards{{"alsa_output.speakers", 0}, {"alsa_output.a", 4}, {"alsa_input.b", 5}};
        auto routes = HeadsetRoutes::resolve(cards, "alsa_output.a", "alsa_output.speakers");
        QCOMPARE(routes.input, 5);
        QCOMPARE(routes.output[0], 4);
        QCOMPARE(routes.output[1], 0);
        cards.insert("alsa_input.a", 4);
        routes = HeadsetRoutes::resolve(cards, "alsa_output.speakers", "alsa_output.a");
        QCOMPARE(routes.input, -1);
        QCOMPARE(routes.output[1], 4);
    }

    void edges() {
        MicSwitch mic;
        QVERIFY(!mic.update(false));
        QVERIFY(!mic.update(false));
        QVERIFY(mic.update(true) == true);
        QVERIFY(!mic.update(true));
        QVERIFY(mic.update(false) == false);
        QVERIFY(!mic.update(false));
        QVERIFY(mic.update(true) == true);
        QVERIFY(!mic.update({}));
        QVERIFY(!mic.update(false)); // Initial reading after reconnect.
        QVERIFY(!mic.update({}));
        QVERIFY(mic.update(true) == true);
    }

    void battery() {
        QWidget tabs;
        tabs.resize(800, 80);
        tabs.setStyleSheet("QWidget { font: 12pt 'Noto Sans'; }");
        tabs.show();
        HeadsetBattery label(&tabs, 0);
        label.setParent(&tabs);
        label.ensurePolished();
        label.setReading({{"level", 0}});
        QVERIFY(label.text().isEmpty());
        QCOMPARE(label.toolTip(), "Headset battery 0%");
        const auto width = label.width();
        QCOMPARE(width, 30);
        const auto accentPixels = [&] {
            const auto image = label.grab().toImage();
            int count = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y) == mixerTheme().accent) ++count;
            return count;
        };
        QCOMPARE(accentPixels(), 0);
        label.setReading({{"level", 100}});
        const int full = accentPixels();
        QVERIFY(full > 0);
        label.setReading({{"level", 50}});
        const int half = accentPixels();
        QVERIFY(half > full * 0.4 && half < full * 0.6);
        QCOMPARE(label.width(), width);
        QVERIFY(label.text().isEmpty());
        const auto center = label.rect().center();
        QHelpEvent hover(QEvent::ToolTip, center, label.mapToGlobal(center));
        QApplication::sendEvent(&label, &hover);
        QCOMPARE(QToolTip::text(), "Headset battery 50%");
        QToolTip::hideText();
        label.setReading({{"level", 0}, {"usbPowered", true}});
        QVERIFY(label.text().isEmpty());
        QVERIFY(accentPixels() > 0);
        const auto chargingWidth = label.width();
        label.setReading({{"level", 99}, {"usbPowered", true}});
        QVERIFY(label.text().isEmpty());
        QCOMPARE(label.toolTip(), "Headset battery 99%\nCharging over USB-C");
        QCOMPARE(label.accessibleName(), "Headset battery 99%, Charging over USB-C");
        QCOMPARE(label.width(), chargingWidth);
        QVERIFY(accentPixels() > 0);
        const auto charging = label.grab().toImage();
        label.setReading({{"level", 99}, {"usbPowered", false}});
        QVERIFY(label.grab().toImage() != charging);
        QCOMPARE(label.toolTip(), "Headset battery 99%");
        QCOMPARE(label.width(), width);
        QVERIFY(accentPixels() > 0);
        label.setReading({{"level", 100}, {"usbPowered", true}});
        QVERIFY(label.text().isEmpty());
        QCOMPARE(label.toolTip(), "Headset battery 100%\nFully charged");
        QCOMPARE(label.accessibleName(), "Headset battery 100%, Fully charged");
        QCOMPARE(label.width(), width);
        QCOMPARE(accentPixels(), full);
        label.setReading({{"usbPowered", true}});
        QVERIFY(label.isHidden());
        QVERIFY(label.toolTip().isEmpty());
        QVERIFY(label.accessibleName().isEmpty());
        label.setReading({{"level", 75}, {"dock", 100}});
        QVERIFY(label.text().isEmpty());
        QCOMPARE(label.toolTip(), "Headset battery 75%\nSpare battery in base charger 100%");
        QCOMPARE(label.accessibleName(), "Headset battery 75%, Spare battery in base charger 100%");
        const auto pairWidth = label.width();
        QCOMPARE(pairWidth, width * 2 + 16);
        for (int theme = 0; theme < int(std::size(MixerTheme::all())); ++theme) {
            MixerTheme::select(theme);
            const int fullDock = accentPixels();
            label.setReading({{"level", 75}, {"dock", 10}});
            QVERIFY(accentPixels() < fullDock);
            QVERIFY(label.toolTip().endsWith("Spare battery in base charger 10%"));
            label.setReading({{"level", 75}, {"dock", 100}});
            QCOMPARE(label.width(), pairWidth);
        }
        MixerTheme::select(0);
        label.setReading({{"level", 75}, {"dock", 0}});
        QCOMPARE(label.width(), width);
        QCOMPARE(label.toolTip(), "Headset battery 75%");
        label.setReading({{"level", 100}, {"dock", 100}});
        QCOMPARE(label.width(), pairWidth);
        label.setReading({{"level", 100}, {"dock", 100}}, true);
        QCOMPARE(label.size(), QSize(19, 32));
        tabs.resize(640, 80);
        QCOMPARE(label.size(), QSize(19, 32));
        QCOMPARE(label.toolTip(), "Headset battery 100%\nSpare battery in base charger 100%");
        label.setReading({{"level", 75}, {"dock", 101}});
        QVERIFY(label.text().isEmpty());
        QCOMPARE(label.toolTip(), "Headset battery 75%");
        QCOMPARE(label.width(), width);
        tabs.resize(800, 80);
        QCOMPARE(label.width(), width);
        label.setReading({{"dock", 100}});
        QVERIFY(label.isHidden());
        QVERIFY(label.text().isEmpty());
        QVERIFY(label.toolTip().isEmpty());
        QVERIFY(label.accessibleName().isEmpty());
        label.setReading({{"left", 72}, {"right", 45}});
        QVERIFY(label.text().isEmpty());
        QCOMPARE(label.toolTip(), "Left earbud battery 72%\nRight earbud battery 45%");
        const auto budsSize = label.size();
        QVERIFY(budsSize.width() > pairWidth);
        tabs.resize(640, 80);
        QVERIFY(label.width() < budsSize.width() / 2);
        QCOMPARE(label.height(), 32);
        QCOMPARE(label.accessibleName(), "Left earbud battery 72%, Right earbud battery 45%");
        tabs.resize(800, 80);
        QCOMPARE(label.size(), budsSize);
        QCOMPARE(label.font().pointSize(), tabs.font().pointSize());
        label.setReading({{"left", 72}});
        QCOMPARE(label.toolTip(), "Left earbud battery 72%");
        const auto left = label.grab().toImage();
        label.setReading({{"left", 101}, {"right", 72}});
        QVERIFY(label.text().isEmpty());
        QVERIFY(label.grab().toImage() != left);
        QCOMPARE(label.toolTip(), "Right earbud battery 72%");
        label.setReading({});
        QVERIFY(label.isHidden());
        QVERIFY(label.text().isEmpty());
        QVERIFY(label.toolTip().isEmpty());
        QVERIFY(label.accessibleName().isEmpty());
    }

    void tray() {
        MicTray tray;
        const auto logo = tray.icon().cacheKey();
        QVERIFY(!tray.icon().pixmap(24).isNull());
        tray.updateStatus(false, false);
        QCOMPARE(tray.icon().cacheKey(), logo);
        tray.updateStatus(true, true);
        QVERIFY(tray.toolTip().contains("Muted on headset"));
        const auto red = tray.icon().cacheKey();
        QVERIFY(red != logo);
        tray.updateStatus(false, false);
        const auto green = tray.icon().cacheKey();
        QVERIFY(green != red && green != logo);
        QTest::qWait(250);
        tray.updateStatus(true, false);
        QCOMPARE(tray.icon().cacheKey(), red);
        QTest::qWait(250);
        tray.updateStatus(false, false);
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 9600) {
            QTest::qWait(150);
            tray.updateStatus(false, false);
            QCOMPARE(tray.icon().cacheKey(), green);
        }
        QTRY_COMPARE_WITH_TIMEOUT(tray.icon().cacheKey(), logo, 1200);
        QVERIFY(elapsed.elapsed() >= 10000);
        tray.updateStatus(true, false);
        tray.updateStatus({}, false);
        QCOMPARE(tray.icon().cacheKey(), logo);
    }
};
QTEST_MAIN(HeadsetTest)
#include "headset.moc"
