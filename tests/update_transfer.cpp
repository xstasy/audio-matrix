#include "update_package.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace Updates;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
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
}
