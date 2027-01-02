#pragma once

#include "build_info.h"
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <memory>

namespace Updates {
struct Release {
    QString tag;
    QString image;
    bool beta = false;
    QUrl changelog() const;
    QUrl asset(const QString &suffix = {}) const;
};

struct Result {
    Release release;
    QString message;
};

bool compatible(const Release &release, const Build &build, bool includeBeta);
Result selectRelease(const QByteArray &response, const Build &build, bool includeBeta);

class Transfer;
struct Installation;

class Controller : public QObject {
    Q_OBJECT
  public:
    explicit Controller(QObject *parent, Build current = Build::current(), QNetworkAccessManager *manager = nullptr);
    ~Controller() override;
    const Build build;
    bool checking() const { return pending; }
    const Result &result() const { return latest; }
    void check();
    bool daily() const;
    bool beta() const;
    bool canDownload() const;
    bool autoDownload() const;
    bool downloading() const { return fetchingPackage; }
    bool ready() const { return staged && !fetchingPackage; }
    bool restartAudio() const;
    void setRestartAudio(bool enabled);
    std::unique_ptr<Installation> takeInstallation();
    void download();
    void setPreferences(bool automaticChecks, bool includeBeta, bool downloads = false);

  signals:
    void changed();
    void restartRequested();

  private:
    void schedule();
    void finishDownload(const QString &error);
    void fetch(const QUrl &url, std::function<void(QByteArray, QString)> finished);

    QNetworkAccessManager *network;
    QTimer timer;
    bool pending = false;
    Result latest;
    const QByteArray original;
    bool fetchingPackage = false;
    std::unique_ptr<Installation> staged;
    std::unique_ptr<Transfer> transfer;
};
}
