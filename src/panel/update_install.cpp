#include "update_install.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <signal.h>
#include <sys/file.h>
#include <unistd.h>

namespace Updates {
namespace {
bool replace(const QString &from, const QString &to) {
    return ::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
}

void prepare(QProcess &process, QStringList args) {
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto key : {"APPIMAGE", "APPDIR", "ARGV0", "LD_LIBRARY_PATH"}) env.remove(key);
    process.setProcessEnvironment(env);
    process.setProgram(managedImage());
    args.prepend("--appimage-extract-and-run");
    process.setArguments(args);
}

bool setup(const QStringList &args) {
    QProcess process;
    prepare(process, args);
    process.setChildProcessModifier([] { ::setpgid(0, 0); });
    process.start();
    if (!process.waitForFinished(90000)) {
        if (const auto pid = process.processId(); pid > 0) ::kill(-pid, SIGKILL);
        process.kill();
        process.waitForFinished();
        return false;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

bool refresh() {
    return setup({"--install-services", "--defer-audio-restart"}) && setup({"--install-desktop"});
}

bool launch(QLockFile &lock, const Installation &update) {
    // Wait for the new event loop, not just the AppImage runtime's exec().
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    const auto socket = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                        "/am-" + QUuid::createUuid().toString(QUuid::Id128).left(14);
    if (!server.listen(socket)) return false;
    QProcess process;
    // Keep the original startup handshake for upgrades from v0.9.0.
    QStringList args{"--after-update", socket};
    if (!update.restartAudio) args << "--defer-audio-restart";
    prepare(process, args);
    process.setChildProcessModifier([] { ::setpgid(0, 0); });
    qint64 pid = 0;
    lock.unlock();
    if (!process.startDetached(&pid)) return false;
    QDeadlineTimer deadline(30000);
    while (!deadline.hasExpired()) {
        if (server.waitForNewConnection(250)) {
            auto *client = server.nextPendingConnection();
            if (!client || (!client->canReadLine() && !client->waitForReadyRead(2000))) return false;
            if (client->readLine(128).trimmed() != update.package.release.tag.toUtf8()) return false;
            client->write("ok\n");
            return client->waitForBytesWritten(2000);
        }
        if (pid > 0 && ::kill(pid, 0) != 0) break;
    }
    // A stalled runtime can still hold the panel lock. Limit termination to
    // the process group created for this launch, never an existing panel.
    if (deadline.hasExpired() && pid > 0 && ::getpgid(pid) == pid) ::kill(-pid, SIGTERM);
    return false;
}

bool resume(QLockFile &lock, const QString &error) {
    QSettings("LocalAudio", "Updates").setValue("lastError", error);
    QProcess previous;
    prepare(previous, {"--after-update"});
    if (lock.isLocked()) lock.unlock();
    return previous.startDetached();
}
}

bool confirmStartup(const QString &socket, const QString &version) {
    QLocalSocket connection;
    connection.connectToServer(socket);
    if (connection.waitForConnected(2000)) {
        connection.write(version.toUtf8() + '\n');
        if (connection.waitForReadyRead(3000) && connection.readLine() == "ok\n") return true;
    }
    QCoreApplication::quit();
    return false;
}

bool install(const Installation &update, QLockFile &lock) {
    const auto image = managedImage();
    const auto backup = image + ".previous";
    const auto copy = update.directory.filePath("previous");
    const auto candidate = update.directory.filePath(update.package.release.image);
    const auto failed = QStringLiteral("Update cancelled. Check the installed copy and try again.");
    if (!lock.isLocked() || update.original.isEmpty() || imageIdentity() != update.original) return false;
    // Only the verified in-memory package can reach this path. Hash again after
    // closing the mixer in case the staged file changed while awaiting consent.
    if (!update.package.matches(candidate) || !QFile::setPermissions(candidate, QFile::permissions(image)) ||
        !QFile::copy(image, copy)) return resume(lock, failed);
    const auto swap = [&](const QString &source, const QByteArray &expected) {
        // Serialize the two renames with the desktop installer. The helpers
        // need this lock themselves, so release it before invoking either.
        QFile setupLock(QFileInfo(image).dir().filePath("setup.lock"));
        if (!setupLock.open(QIODevice::ReadWrite) || ::flock(setupLock.handle(), LOCK_EX | LOCK_NB) ||
            expected.isEmpty() || imageIdentity() != expected) return false;
        if (source == candidate && !replace(copy, backup)) return false;
        return replace(source, image);
    };
    if (!swap(candidate, update.original)) return resume(lock, failed);
    const auto installed = imageIdentity();
    if (refresh() && launch(lock, update)) return true;
    // A candidate that can't complete the handshake exits. Never overwrite
    // another manual installation that happened during the handoff.
    if ((!lock.isLocked() && !lock.tryLock(5000)) || !swap(backup, installed)) {
        QSettings("LocalAudio", "Updates").setValue("lastError", "Update recovery failed. Check " + backup);
        return false;
    }
    const bool restored = refresh();
    return resume(lock, restored ? "Update failed. The previous version was restored."
                                 : "Previous AppImage restored. Check the service installation.");
}
}
