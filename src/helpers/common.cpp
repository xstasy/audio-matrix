#include "common.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace Matrix {
Error::Error(const QString &message) : std::runtime_error(message.toUtf8().constData()) {}

CommandResult query(const QString &program, const QStringList &args, int timeoutMs) {
    QProcess process;
    process.start(program, args, QIODevice::ReadOnly);
    if (!process.waitForStarted(timeoutMs))
        throw Error(QStringLiteral("Could not start %1: %2").arg(program, process.errorString()));
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished();
        throw Error(QStringLiteral("%1 timed out").arg(program));
    }
    const int exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    return {process.readAllStandardOutput(), process.readAllStandardError(), exitCode};
}

QByteArray run(const QString &program, const QStringList &args, int timeoutMs) {
    const auto result = query(program, args, timeoutMs);
    if (result.exitCode != 0)
        throw Error(QStringLiteral("%1 failed (%2): %3").arg(program).arg(result.exitCode)
                        .arg(QString::fromLocal8Bit(result.err.trimmed())));
    return result.out;
}

QJsonDocument parseJson(const QByteArray &data) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError)
        throw Error(QStringLiteral("Invalid JSON: %1").arg(error.errorString()));
    return document;
}

// PipeWire 1.0 can append one or more change arrays to a one-shot
// pw-dump, especially when another client exits during enumeration.
static QJsonDocument applyRemovals(QByteArray data) {
    const auto batches = QJsonDocument::fromJson("[" + data.replace("]\n[", "],\n[") + "]").array();
    if (batches.size() < 2 || !batches.first().isArray())
        return {};
    QSet<qint64> removed;
    for (qsizetype i = 1; i < batches.size(); ++i) {
        if (!batches.at(i).isArray())
            return {};
        for (const auto &entry : batches.at(i).toArray()) {
            const auto event = entry.toObject();
            const auto id = event["id"].toInteger(-1);
            // Partial property updates need a new snapshot.
            if (id < 0 || !event["info"].isNull())
                return {};
            removed.insert(id);
        }
    }
    QJsonArray current;
    for (const auto &object : batches.first().toArray())
        if (!removed.contains(object.toObject()["id"].toInteger(-1)))
            current.append(object);
    return QJsonDocument(current);
}

QJsonArray dumpGraph() {
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt)
            QThread::msleep(25 * attempt);
        const auto data = run(QStringLiteral("pw-dump"));
        QJsonParseError error;
        auto document = QJsonDocument::fromJson(data, &error);
        if (error.error == QJsonParseError::GarbageAtEnd) {
            document = applyRemovals(data);
            if (document.isNull())
                continue;
        } else if (error.error != QJsonParseError::NoError)
            throw Error(QStringLiteral("Invalid PipeWire snapshot: %1").arg(error.errorString()));
        if (!document.isArray())
            throw Error(QStringLiteral("PipeWire graph is not a JSON array"));
        return document.array();
    }
    throw Error(QStringLiteral("PipeWire graph changed during enumeration"));
}

QString readText(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw Error(QStringLiteral("Cannot read %1: %2").arg(path, file.errorString()));
    const auto contents = file.readAll();
    if (file.error() != QFileDevice::NoError)
        throw Error(QStringLiteral("Cannot read %1: %2").arg(path, file.errorString()));
    return QString::fromUtf8(contents);
}

void writeText(const QString &path, const QString &contents) {
    QSaveFile file(path);
    const auto bytes = contents.toUtf8();
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(bytes) != bytes.size() || !file.commit())
        throw Error(QStringLiteral("Cannot write %1: %2").arg(path, file.errorString()));
}

QString runtimeDir() {
    const auto path = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return path.isEmpty() ? QStringLiteral("/run/user/%1").arg(getuid()) : path;
}

QString settingsDir() {
    const auto path = qEnvironmentVariable("XDG_CONFIG_HOME");
    return QDir(path.isEmpty() ? QDir::homePath() + QStringLiteral("/.config") : path).absolutePath();
}

QString configPath() {
    const auto override = qEnvironmentVariable("AUDIO_MATRIX_CONFIG");
    QFileInfo config(override.isEmpty() ? QCoreApplication::applicationDirPath() + QStringLiteral("/matrix.conf")
                                       : override);
    if (override.isEmpty() && !config.exists())
        config.setFile(QDir::homePath() + QStringLiteral("/.local/share/audio-matrix/matrix.conf"));
    const auto canonical = config.canonicalFilePath();
    return canonical.isEmpty() ? config.absoluteFilePath() : canonical;
}

void printJson(const QJsonObject &object) {
    const auto data = QJsonDocument(object).toJson(QJsonDocument::Compact);
    std::fwrite(data.constData(), 1, data.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

FileLock::FileLock(const QString &path, bool nonblocking) {
    const int file = ::open(QFile::encodeName(path).constData(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (file < 0)
        throw Error(QStringLiteral("Cannot open %1: %2").arg(path, QString::fromLocal8Bit(std::strerror(errno))));
    int result;
    do {
        result = ::flock(file, LOCK_EX | (nonblocking ? LOCK_NB : 0));
    } while (result < 0 && errno == EINTR);
    if (result == 0) {
        fd = file;
        return;
    }
    const int error = errno;
    ::close(file);
    if (nonblocking && (error == EWOULDBLOCK || error == EAGAIN))
        return;
    throw Error(QStringLiteral("Cannot lock %1: %2").arg(path, QString::fromLocal8Bit(std::strerror(error))));
}

FileLock::~FileLock() {
    if (fd >= 0)
        ::close(fd);
}
}
