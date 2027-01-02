#include "update_settings.h"
#include "update_package.h"

#include <QJsonArray>
#include <QCheckBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkReply>
#include <QPushButton>
#include <QtTest>

using namespace Updates;

static QJsonObject release(QString tag, bool beta = false, QString arch = "x86_64", QString libc = "2.30") {
    const QString file = "Audio-Matrix-" + tag + "-" + arch + "-glibc" + libc + ".AppImage";
    return {{"tag_name", tag}, {"draft", false}, {"prerelease", beta},
            {"assets", QJsonArray{QJsonObject{{"name", "Fluxer-Patcher.AppImage"}}, QJsonObject{{"name", file}}}}};
}

class Reply : public QNetworkReply {
  public:
    Reply(QObject *parent, int code, QByteArray data) : QNetworkReply(parent), buffer(this) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, code);
        buffer.setData(data);
        buffer.open(ReadOnly);
        open(ReadOnly);
        QTimer::singleShot(0, this, [this]{ setFinished(true); emit finished(); });
    }
    qint64 readData(char *data, qint64 size) override { return buffer.read(data, size); }
    void abort() override {}
    QBuffer buffer;
};

class Network : public QNetworkAccessManager {
  public:
    int calls = 0, status = 200;
    QByteArray response = QJsonDocument(QJsonArray{release("v1.1.0")}).toJson();
    QNetworkReply *createRequest(Operation, const QNetworkRequest &, QIODevice *) override {
        ++calls;
        return new Reply(this, status, response);
    }
};

class UpdatesTest : public QObject {
    Q_OBJECT
    QTemporaryDir home;
    const Build local{"v1.0.0-12-gabcd-dirty", "x86_64", "2.30", {}};
  private slots:
    void initTestCase() {
        QVERIFY(home.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, home.path());
        qputenv("XDG_DATA_HOME", home.path().toUtf8());
        qunsetenv("APPIMAGE");
    }

    void init() { QSettings("LocalAudio", "Updates").clear(); }

    void progress() {
        QString output = "\r95.73";
        QVERIFY(!Transfer::readProgress(output));
        output += "86% done (52.48 of 54.81 MiB)...\r95.74% done\r100.";
        QCOMPARE(Transfer::readProgress(output).value_or(-1), 95);
        output += "00% done";
        QCOMPARE(Transfer::readProgress(output).value_or(-1), 100);
        QVERIFY(!Transfer::readProgress(output));
        output = "7% done\r386% done";
        QCOMPARE(Transfer::readProgress(output).value_or(-1), 7);
    }

    void selection() {
        QJsonObject draft = release("v3.0.0");
        draft["draft"] = true;
        const auto data = QJsonDocument(QJsonArray{draft, release("v1.0.0"), release("v1.2.0-beta.2",true),
            release("v1.2.0-beta.10",true), release("v1.1.0"), release("v1.1.1",false, "x86_64-v4"),
            release("v1.4.0",false,"x86_64","999.99"),release("v1.10.0/../invalid")}).toJson();
        QCOMPARE(selectRelease(data,local,false).release.tag, "v1.1.0");
        QCOMPARE(selectRelease(data,local,true).release.tag, "v1.2.0-beta.10");
        Build installed{"v1.2.0-rc.1","x86_64","2.30","key"};
        QVERIFY(selectRelease(data,installed,false).release.tag.isEmpty());
        QVERIFY(selectRelease(data,installed,true).release.tag.isEmpty());
        QVERIFY(selectRelease("{}",local,false).message.contains("Invalid"));
        const auto stable = QJsonDocument(QJsonArray{release("v1.2.0")}).toJson();
        QCOMPARE(selectRelease(stable,installed,true).release.tag, "v1.2.0");
        installed.architecture = "x86_64-v4";
        QVERIFY(selectRelease(stable,installed,false).release.tag.isEmpty());
    }

    void officialBuild() {
        Network network;
        Build official{"v1.0.0", "x86_64", "2.30", "key"};
        Controller controller(nullptr, official, &network);
        QVERIFY(controller.daily());
        controller.check();
        controller.setPreferences(false, true);
        QTRY_VERIFY(!controller.checking());
        QVERIFY(controller.result().release.tag.isEmpty()); // Previous channel's reply.
        Controller reopened(nullptr, official, &network);
        QVERIFY(!reopened.daily());
        QVERIFY(reopened.beta());
        reopened.setPreferences(true, false);
        reopened.check();
        QTRY_VERIFY(!reopened.checking());
        QCOMPARE(reopened.result().release.tag, "v1.1.0");
        QVERIFY(QSettings("LocalAudio", "Updates").value("lastCheck").toLongLong() > 0);
    }

    void settings() {
        Network network;
        Controller controller(nullptr, local, &network);
        QPushButton arrow;
        bindUpdateButton(&arrow, controller);
        QVERIFY(arrow.isHidden());
        QVERIFY(!arrow.icon().isNull());
        Settings page(controller, nullptr);
        page.show();
        controller.setPreferences(true, false);
        QVERIFY(!controller.daily());
        auto *check = page.findChild<QPushButton *>("checkUpdates");
        auto *message = page.findChild<QLabel *>("updateStatus");
        auto *link = page.findChild<QLabel *>("updateChangelog");
        QVERIFY(check && message && link && link->isHidden());
        check->click();
        check->click();
        QCOMPARE(network.calls, 1);
        QTRY_VERIFY(!controller.checking());
        QCOMPARE(message->text(), "Update v1.1.0 available");
        QVERIFY(page.findChild<QPushButton *>("downloadUpdate")->isHidden());
        QVERIFY(page.findChild<QCheckBox *>("restartUpdateAudio")->isHidden());
        controller.download();
        QCOMPARE(network.calls, 1);
        QVERIFY(!arrow.isHidden());
        QVERIFY(arrow.accessibleName().contains("v1.1.0"));
        QCOMPARE(link->toolTip(), "https://github.com/xstasy/audio-matrix/blob/v1.1.0/CHANGELOG.md");
        QVERIFY(!link->isHidden());
        controller.setPreferences(true, true);
        QVERIFY(link->isHidden());
        QVERIFY(arrow.isHidden());
        for (int code : {429, 503}) {
            network.status = code;
            check->click();
            QTRY_VERIFY(check->isEnabled());
            QVERIFY(message->text().contains(code == 429 ? "limit" : "Try again"));
        }
        QCOMPARE(network.calls, 3);
    }

    void downloads() {
        Network network;
        Build official{"v1.0.0", "x86_64", "2.30", "key"};
        QFile file(managedImage());
        QVERIFY(QDir().mkpath(QFileInfo(file).absolutePath()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("fixture");
        file.close();
        const auto permissions = QFile::ReadOwner | QFile::ExeOwner;
        QVERIFY(file.setPermissions(permissions));
        qputenv("APPIMAGE", file.fileName().toUtf8());
        Controller readOnly(nullptr, official, &network);
        QVERIFY(!readOnly.canDownload());
        QVERIFY(file.setPermissions(permissions | QFile::WriteOwner));
        Controller controller(nullptr, official, &network);
        QVERIFY(controller.canDownload());
        QVERIFY(!controller.autoDownload());
        controller.check();
        QTRY_VERIFY(!controller.checking());
        QCOMPARE(network.calls, 1);
        Settings page(controller, nullptr);
        page.show();
        auto *action = page.findChild<QPushButton *>("downloadUpdate");
        auto *restart = page.findChild<QCheckBox *>("restartUpdateAudio");
        QVERIFY(restart && restart->isChecked() && restart->isHidden());
        QVERIFY(!action->isHidden());
        action->click();
        QVERIFY(controller.downloading());
        action->click();
        controller.check();
        QTRY_VERIFY(!controller.downloading());
        QCOMPARE(network.calls, 2);
        QVERIFY(controller.result().message.contains("signature"));
        QVERIFY(!controller.ready());
        controller.setPreferences(true, false, true);
        Controller reopened(nullptr, official, &network);
        QVERIFY(reopened.autoDownload());
        reopened.check();
        QTRY_VERIFY(!reopened.checking() && !reopened.downloading());
        QCOMPARE(network.calls, 4);
        QVERIFY(!Controller(nullptr, local, &network).autoDownload());
        QVERIFY(file.rename(file.fileName() + ".old"));
        QVERIFY(file.copy(managedImage()));
        QVERIFY(!controller.canDownload());
        qunsetenv("APPIMAGE");
    }
};

QTEST_MAIN(UpdatesTest)
#include "updates.moc"
