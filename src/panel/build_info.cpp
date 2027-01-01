#include "build_info.h"
#include "matrix_version.h"

#include <QCoreApplication>
#include <QFile>
#include <QSysInfo>

Updates::Build Updates::Build::current() {
    // The installed launcher always uses Audio-Matrix.AppImage. Its name
    // cannot tell us which release, CPU target or libc baseline is running.
    const auto dir = QCoreApplication::applicationDirPath() + "/../share/audio-matrix/";
    QFile info(dir + "build-info");
    if (info.open(QIODevice::ReadOnly)) {
        const auto fields = QString::fromUtf8(info.readAll()).trimmed().split('\n');
        QFile key(dir + "update-key.pem");
        if (fields.size() == 3)
            return {fields[0], fields[1], fields[2], key.open(QIODevice::ReadOnly) ? key.readAll() : QByteArray{}};
    }
    return {QStringLiteral(MATRIX_SOURCE_VERSION), QSysInfo::buildCpuArchitecture(), {}};
}
