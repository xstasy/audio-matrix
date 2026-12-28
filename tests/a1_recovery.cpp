#include "a1_recovery.h"
#include "common.h"
#include "../src/layout.h"

#include <QTemporaryDir>
#include <QtTest>
#include <memory>

using namespace Matrix;

namespace {
constexpr qint64 Login = 200000;
const QString Spdif = "alsa_output.usb-Generic_USB_Audio-00.HiFi__SPDIF__sink";
const QString Speaker = R"([{"index":91,"card":197,"state":"SUSPENDED",
    "name":"alsa_output.usb-Generic_USB_Audio-00.HiFi__Speaker__sink"}])";
const QString Card = R"({"index":197,"name":"alsa_card.usb-Generic_USB_Audio-00",
    "properties":{"alsa.card":"3","api.alsa.card":"3","alsa.components":"USB26ce:0a08","object.serial":"197"},
    "active_profile":"PROFILE","profiles":{"HiFi":{"available":true},"off":{"available":true}}})";
const QString Cycle = "set-card-profile 197 off\nset-card-profile 197 HiFi\n";
} // namespace

class A1RecoveryTest : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> dir;
    QString path(const QString &file) const { return dir->filePath(file); }
    QString proc() const { return path("asound"); }
    QString commands() const { return readText(path("commands")); }

  private slots:
    void init() {
        dir = std::make_unique<QTemporaryDir>();
        QVERIFY(dir->isValid());
        for (const auto key : {"PATH", "HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME"})
            qputenv(key, dir->path().toUtf8());
        qputenv("AUDIO_MATRIX_CONFIG", path("matrix.conf").toUtf8());
        qputenv("PULSE_SERVER", "unix:/nonexistent");
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent");
        const auto pair = QString(R"({"target.object":"alsa_output.a0"},{"target.object":"%1"})").arg(Spdif);
        writeText(path("matrix.conf"), "[" + QStringList(4, pair).join(',') + "]");
        for (const auto pcm : {"0p", "1p", "2p", "3p", "0c", "1c"}) {
            const QString sub = proc() + "/card3/pcm" + pcm + "/sub0";
            QVERIFY(QDir().mkpath(sub));
            writeText(sub + "/status", "closed\n");
        }
        writeText(proc() + "/card3/usbid", "26ce:0a08\n");
        writeText(path("sinks"), Speaker);
        writeText(path("cards"), "[" + Card + "]");
        writeText(path("profile"), "HiFi\n");
        writeText(path("commands"), {});
        // PATH contains only this fixture. No real sound server or user manager is reachable.
        writeText(path("pactl"), R"(#!/bin/sh
set -eu
cd "$HOME"
case "$*" in
    '-f json list sinks') exec /usr/bin/cat sinks ;;
    '-f json list cards')
        if [ -f returning ]; then /usr/bin/cat returning >sinks; fi
        read -r profile <profile
        exec /usr/bin/sed "s/PROFILE/$profile/g" cards ;;
esac
echo "$*" >>commands
if [ "$3" = HiFi ] && [ -e fail-restore ]; then exit 1; fi
case "$*" in
    'set-card-profile 197 off'|'set-card-profile 197 HiFi') echo "$3" >profile ;;
    *) exit 1 ;;
esac
)");
        QVERIFY(QFile::setPermissions(path("pactl"), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    }

    void retryAndStop() {
        A1Recovery first(proc());
        first.poll(0, Login - 5000);
        first.poll(Login, Login + 4999);
        const auto capture = proc() + "/card3/pcm1c/sub0/status";
        writeText(capture, "state: RUNNING\n");
        for (int ms = 5000; ms < 60000; ms += 5000)
            QCOMPARE(first.poll(Login, Login + ms), 5000);
        QCOMPARE(first.poll(Login, Login + 60000), 60000);
        writeText(capture, "closed\n");
        first.poll(Login, Login + 65000);
        QVERIFY(commands().isEmpty());

        first.poll(Login, Login + 120000);
        QCOMPARE(commands(), Cycle);
        A1Recovery restarted(proc());
        restarted.poll(Login, Login + 120000);
        QCOMPARE(commands(), Cycle);
        restarted.poll(Login, Login + 180000);
        QCOMPARE(commands(), Cycle.repeated(2));

        // The sink can appear after the profile change and before the next scheduled check.
        writeText(path("sinks"), QString(R"([{"name":"%1","index":92,"card":197,"state":"SUSPENDED","mute":true}])")
                                     .arg(Spdif));
        QCOMPARE(restarted.poll(Login, Login + 240000), 0);
        writeText(path("sinks"), Speaker);
        A1Recovery later(proc());
        later.poll(Login, Login + 300000);
        QCOMPARE(commands(), Cycle.repeated(2));
        later.poll(Login + 400000, Login + 405000);
        QCOMPARE(commands(), Cycle.repeated(3));
    }

    void returnsDuringEnumeration() {
        writeText(path("returning"), QString(R"([{"name":"%1","state":"SUSPENDED"}])").arg(Spdif));
        A1Recovery recovery(proc());
        QCOMPARE(recovery.poll(Login, Login + 5000), 0);
        QVERIFY(commands().isEmpty());
    }

    void concurrentEdit() {
        FileLock editing(runtimeDir() + "/audio-matrix-format-edit.lock");
        A1Recovery recovery(proc());
        QCOMPARE(recovery.poll(Login, Login + 5000), 5000);
        QVERIFY(commands().isEmpty());
    }

    void delayedCheck() {
        A1Recovery first(proc());
        first.poll(Login, Login + 9900);
        QCOMPARE(commands(), Cycle);
        // A second watcher must let the profile settle across the next tick.
        A1Recovery restarted(proc());
        restarted.poll(Login, Login + 10000);
        QCOMPARE(commands(), Cycle);
        restarted.poll(Login, Login + 15000);
        QCOMPARE(commands(), Cycle.repeated(2));
    }

    void interruptedRestore_data() {
        QTest::addColumn<bool>("newLogin");
        QTest::newRow("service restart") << false;
        QTest::newRow("next login") << true;
    }

    void interruptedRestore() {
        QFETCH(bool, newLogin);
        writeText(path("fail-restore"), {});
        A1Recovery first(proc());
        first.poll(Login, Login + 5000);
        QCOMPARE(readText(path("profile")), "off\n");
        QVERIFY(QFile::remove(path("fail-restore")));
        A1Recovery restarted(proc());
        restarted.poll(newLogin ? Login + 10000 : Login, Login + 10000);
        QCOMPARE(commands(), Cycle + "set-card-profile 197 HiFi\n");
        QCOMPARE(readText(path("profile")), "HiFi\n");
    }

    void skipUnsafeRefresh_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("contents");
        QTest::newRow("playing") << QString("asound/card3/pcm2p/sub0/status") << QString("state: RUNNING\n");
        QTest::newRow("unknown capture") << QString("asound/card3/pcm0c/sub0/status") << QString("unknown\n");
        QTest::newRow("missing playback") << QString("asound/card3/pcm0p/sub0/status") << QString();
        QTest::newRow("wrong USB device") << QString("asound/card3/usbid") << QString("1234:5678\n");
        QTest::newRow("wrong card") << QString("cards") << ("[" + QString(Card).replace("USB26ce", "USB1234") + "]");
        QTest::newRow("ambiguous") << QString("cards") << ("[" + Card + "," + Card + "]");
        QTest::newRow("unplugged") << QString("cards") << QString("[]");
        QTest::newRow("disabled profile") << QString("profile") << QString("off\n");
        QTest::newRow("different profile") << QString("profile") << QString("pro-audio\n");
        QTest::newRow("exclusive playback") << QString("audio-matrix-direct.json")
            << QString(R"({"output":"%1","tag":"spdif"})").arg(Spdif);
    }

    void skipUnsafeRefresh() {
        QFETCH(QString, file);
        QFETCH(QString, contents);
        if (contents.isNull())
            QVERIFY(QFile::remove(path(file)));
        else
            writeText(path(file), contents);
        A1Recovery recovery(proc());
        recovery.poll(Login, Login + 5000);
        QVERIFY(commands().isEmpty());
    }

    void disabledOrReassigned() {
        MatrixLayout::Layout layout;
        layout.a1 = false;
        QVERIFY(MatrixLayout::save(layout));
        A1Recovery recovery(proc());
        QCOMPARE(recovery.poll(Login, Login + 5000), 0);
        layout.a1 = true;
        QVERIFY(MatrixLayout::save(layout));
        writeText(configPath(), readText(configPath()).replace(Spdif, "alsa_output.other"));
        QCOMPARE(recovery.poll(Login + 10000, Login + 15000), 0);
        QVERIFY(commands().isEmpty());
    }
};

QTEST_GUILESS_MAIN(A1RecoveryTest)
#include "a1_recovery.moc"
