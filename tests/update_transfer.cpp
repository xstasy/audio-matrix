#include "update_install.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QSettings>
#include <QTemporaryDir>

using namespace Updates;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.value(1) == "--confirm") {
        return confirmStartup(args[2], args[3]) ? 0 : 1;
    }
    if (args.size() != 6) qFatal("Expected public key, seed, new AppImage, tool and loopback URL");
    QFile key(args[1]), manifest(args[3] + ".update");
    if (!key.open(QIODevice::ReadOnly) || !manifest.open(QIODevice::ReadOnly)) return 1;
    Build build{"v1.0.0", "x86_64", "2.30", key.readAll()};
    auto data = manifest.readAll();
    const auto verified = verifyPackage(data, build, false);
    if (!verified || !verified->matches(args[3]) || verified->matches(args[2]))
        qFatal("Wrong image digest or signature");
    auto invalid = build;
    invalid.key.clear();
    if (verifyPackage(data, invalid, false)) qFatal("Accepted unsigned build");
    QFile other("other-public");
    if (!other.open(QIODevice::ReadOnly)) return 1;
    invalid.key = other.readAll();
    if (verifyPackage(data, invalid, false)) qFatal("Accepted an unknown signing key");
    invalid = build;
    invalid.architecture = "x86_64-v4";
    if (verifyPackage(data, invalid, true)) qFatal("Wrong architecture");
    invalid = build;
    invalid.version = "v1.2.0";
    if (verifyPackage(data, invalid, true)) qFatal("Downgrade");
    data[1] ^= 1;
    if (verifyPackage(data, build, true)) qFatal("Wrong signature");
    data[1] ^= 1;
    data[data.size()-1] ^= 1;
    if (verifyPackage(data, build, true)) qFatal("Tampered control file");
    QTemporaryDir stage;
    if (!stage.isValid()) return 1;
    Transfer interrupted(*verified, args[2], stage.path(), args[4], QUrl(args[5]));
    interrupted.start();
    interrupted.requestInterruption();
    if (!interrupted.wait(5000) || interrupted.error.isEmpty()) qFatal("Transfer ignored interruption");
    Transfer transfer(*verified, args[2], stage.path(), args[4], QUrl(args[5]));
    transfer.start();
    if (!transfer.wait(30000)) qFatal("Update transfer timed out");
    if (!transfer.error.isEmpty()) qFatal("%s", qPrintable(transfer.error));
    if (!verified->matches(stage.filePath(verified->release.image))) qFatal("Reconstruction failed");

    const auto home = QDir::currentPath() + "/test-home";
    if (!QDir().mkpath(home)) return 1;
    qputenv("XDG_DATA_HOME", home.toUtf8());
    qputenv("XDG_CONFIG_HOME", home.toUtf8());
    qputenv("APPIMAGE", managedImage().toUtf8());
    if (!QDir().mkpath(QFileInfo(managedImage()).absolutePath()) ||
        !QFile::copy(args[2], managedImage())) qFatal("Cannot set up isolated install");
    const auto exercise = [&](bool fail, bool defer = false) {
        QLockFile lock(home + "/panel.lock");
        if (!lock.tryLock() || imageIdentity().isEmpty()) qFatal("Expected a writable AppImage");
        Installation next(*verified, imageIdentity());
        if (!next.restartAudio) qFatal("Expected an audio restart by default");
        if (defer) next.restartAudio = false;
        if (!QFile::copy(stage.filePath(verified->release.image), next.directory.filePath(verified->release.image)))
            qFatal("Cannot stage candidate");
        qputenv("FAIL_START", fail ? "yes" : "no");
        if (!install(next, lock)) qFatal("Update or recovery could not start");
        if (verified->matches(managedImage()) == fail) qFatal("Wrong AppImage after installation");
        QFile original(args[2]), saved(fail ? managedImage() : managedImage() + ".previous");
        if (!original.open(QIODevice::ReadOnly) || !saved.open(QIODevice::ReadOnly) ||
            original.readAll() != saved.readAll()) qFatal("Previous installation lost");
        if (fail && !QSettings("LocalAudio", "Updates").value("lastError").toString().contains("restored"))
            qFatal("Missing recovery notice");
    };
    exercise(true);
    exercise(false, true);
    if (!QFile::remove(managedImage()) || !QFile::copy(args[2], managedImage()))
        qFatal("Cannot restore the fixture");
    exercise(false);
}
