#include "common.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <functional>

namespace Matrix {
namespace {
constexpr QFileDevice::Permissions publicFile = QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                QFileDevice::ReadGroup | QFileDevice::ReadOther;
constexpr QFileDevice::Permissions executableFile = publicFile | QFileDevice::ExeOwner |
                                                    QFileDevice::ExeGroup | QFileDevice::ExeOther;

bool equalFiles(const QFileInfo &first, const QFileInfo &second) {
    if (first.canonicalFilePath() == second.canonicalFilePath())
        return true;
    if (first.size() != second.size())
        return false;
    QFile left(first.filePath());
    QFile right(second.filePath());
    if (!left.open(QIODevice::ReadOnly) || !right.open(QIODevice::ReadOnly))
        return false;
    while (!left.atEnd()) {
        if (left.read(64 * 1024) != right.read(64 * 1024) || left.error() != QFileDevice::NoError)
            return false;
    }
    return right.error() == QFileDevice::NoError;
}

void replaceFile(const QFileInfo &destination, QFileDevice::Permissions mode,
                 const std::function<void(QFile &)> &write) {
    QTemporaryFile temp(destination.dir().filePath(QStringLiteral(".audio-matrix-XXXXXX")));
    if (!temp.open() || !temp.setPermissions(mode))
        throw Error(temp.errorString());
    write(temp);
    if (!temp.flush())
        throw Error(temp.errorString());
    temp.close();
    if (::rename(QFile::encodeName(temp.fileName()).constData(),
                 QFile::encodeName(destination.filePath()).constData()) != 0)
        throw Error(QStringLiteral("Cannot replace %1: %2").arg(destination.filePath(),
                          QString::fromLocal8Bit(std::strerror(errno))));
}

void copyIfChanged(const QString &sourcePath, const QString &targetPath, QFileDevice::Permissions mode) {
    const QFileInfo source(sourcePath);
    const QFileInfo target(targetPath);
    if (!source.isFile())
        throw Error(QStringLiteral("Missing launcher asset %1").arg(sourcePath));
    if (target.isFile() && !target.isSymLink() && equalFiles(source, target)) {
        constexpr auto mask = publicFile | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther |
                              QFileDevice::WriteGroup | QFileDevice::WriteOther;
        if ((target.permissions() & mask) != mode && !QFile::setPermissions(targetPath, mode))
            throw Error(QStringLiteral("Cannot set permissions on %1").arg(targetPath));
        return;
    }
    QFile input(sourcePath);
    if (!input.open(QIODevice::ReadOnly))
        throw Error(input.errorString());
    replaceFile(target, mode, [&](QFile &output) {
        while (!input.atEnd()) {
            const auto block = input.read(64 * 1024);
            if (input.error() != QFileDevice::NoError)
                throw Error(input.errorString());
            if (output.write(block) != block.size())
                throw Error(output.errorString());
        }
    });
}

QString desktopValue(QString value) {
    value.replace(u'\\', QStringLiteral("\\\\"));
    value.replace(u'\n', QStringLiteral("\\n"));
    value.replace(u'\r', QStringLiteral("\\r"));
    value.replace(u'\t', QStringLiteral("\\t"));
    return value;
}

QString execArg(const QString &value) {
    QString quoted = QStringLiteral("\"");
    for (const auto character : value) {
        if (character == u'%')
            quoted += u'%';
        else if (QStringLiteral("\"`$\\").contains(character))
            quoted += u'\\';
        quoted += character;
    }
    return desktopValue(quoted + u'"');
}

QString launcherContents(QString source, const QString &image, const QString &icon) {
    // Keep paths containing literal percent signs out of the executable token.
    const auto command = QStringLiteral("/bin/sh -c %1 audio-matrix %2 --appimage-extract-and-run")
                             .arg(execArg(QStringLiteral("exec \"$@\"")), execArg(image));
    static const QRegularExpression group(QStringLiteral(R"regex((?ms)^\[Desktop Entry\]\n(.*?)(?=^\[|\z))regex"));
    const auto entry = group.match(source);
    if (!entry.hasMatch())
        throw Error(QStringLiteral("Missing Audio Matrix desktop entry"));
    auto body = entry.captured(1);
    const QList<QPair<QString, QString>> keys = {{QStringLiteral("Exec"), command},
                                                  {QStringLiteral("Icon"), desktopValue(icon)}};
    for (const auto &key : keys) {
        const QRegularExpression expression(QStringLiteral("(?m)^%1=.*$").arg(key.first));
        const auto match = expression.match(body);
        const auto value = key.first + u'=' + key.second;
        if (match.hasMatch())
            body.replace(match.capturedStart(), match.capturedLength(), value);
        else
            body.prepend(value + u'\n');
    }
    return source.replace(entry.capturedStart(1), entry.capturedLength(1), body);
}
}

int installDesktopCommand(const QStringList &args) {
    const auto source = qEnvironmentVariable("APPIMAGE");
    if (args.size() != 1 || source.isEmpty())
        throw Error(QStringLiteral("Run the AppImage file to install the desktop shortcut."));
    const QDir appdir(args[0]);
    const auto data = qEnvironmentVariable("XDG_DATA_HOME");
    const QDir dataDir(data.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/share") : data);
    const QDir state(dataDir.absoluteFilePath(QStringLiteral("audio-matrix/appimage")));
    const QDir menu(dataDir.absoluteFilePath(QStringLiteral("applications")));
    if (!QDir().mkpath(state.path()) || !QDir().mkpath(menu.path()))
        throw Error(QStringLiteral("Cannot create the Audio Matrix menu directories"));

    const FileLock lock(state.filePath(QStringLiteral("setup.lock")));
    const auto image = state.filePath(QStringLiteral("Audio-Matrix.AppImage"));
    const auto icon = state.filePath(QStringLiteral("audio-matrix.png"));
    const QFileInfo desktop(menu.filePath(QStringLiteral("audio-matrix.desktop")));
    copyIfChanged(source, image, executableFile);
    copyIfChanged(appdir.filePath(QStringLiteral("audio-matrix.png")), icon, publicFile);
    const auto installed = desktop.isFile() ? readText(desktop.filePath()) : QString{};
    const auto original = installed.contains(QStringLiteral("[Desktop Entry]\n"))
                          ? installed : readText(appdir.filePath(desktop.fileName()));
    const auto contents = launcherContents(original, image, icon);
    if (contents != installed || desktop.isSymLink()) {
        replaceFile(desktop, publicFile, [&](QFile &output) {
            const auto bytes = contents.toUtf8();
            if (output.write(bytes) != bytes.size())
                throw Error(output.errorString());
        });
    }
    return 0;
}
}
