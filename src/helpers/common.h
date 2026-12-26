#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <stdexcept>

namespace Matrix {
class Error : public std::runtime_error {
public:
    explicit Error(const QString &message);
};

struct CommandResult {
    QByteArray out;
    QByteArray err;
    int exitCode;
};

CommandResult query(const QString &program, const QStringList &args = {}, int timeoutMs = 4000);
QByteArray run(const QString &program, const QStringList &args = {}, int timeoutMs = 4000);
QJsonDocument parseJson(const QByteArray &data);
QJsonArray dumpGraph();
QString readText(const QString &path);
void writeText(const QString &path, const QString &contents);
QString runtimeDir();
QString settingsDir();
QString configPath();
void printJson(const QJsonObject &object);

class FileLock {
public:
    explicit FileLock(const QString &path, bool nonblocking = false);
    ~FileLock();
    FileLock(const FileLock &) = delete;
    FileLock &operator=(const FileLock &) = delete;
    bool locked() const { return fd >= 0; }

private:
    int fd = -1;
};
}
