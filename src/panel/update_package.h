#pragma once

#include "updates.h"
#include <QTemporaryDir>
#include <QThread>
#include <optional>

namespace Updates {
struct Package {
    Release release;
    QByteArray digest;
    QByteArray control;
    bool matches(const QString &path) const;
};

std::optional<Package> verifyPackage(const QByteArray &data, const Build &build, bool includeBeta);

QString managedImage();
QByteArray imageIdentity();

struct Installation {
    Installation(Package verified, QByteArray original);
    Package package;
    QByteArray original;
    QTemporaryDir directory;
    bool restartAudio = true;
};

// The worker never runs the downloaded file or modifies the installed copy.
class Transfer : public QThread {
    Q_OBJECT
  public:
    Transfer(Package package, QString source, QString directory, QString updater, QUrl url);
    ~Transfer() override;
    static std::optional<int> readProgress(QString &output);
    QString error;

  signals:
    void progress(int percent);

  private:
    void run() override;
    Package package;
    QString source, directory, updater;
    QUrl url;
};
}
