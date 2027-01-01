#pragma once

#include "build_info.h"
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUrl>
#include <functional>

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

class Controller : public QObject {
    Q_OBJECT
  public:
    explicit Controller(QObject *parent, Build current = Build::current(), QNetworkAccessManager *manager = nullptr);
    const Build build;
    bool checking() const { return pending; }
    const Result &result() const { return latest; }
    void check();
    bool daily() const;
    bool beta() const;
    void setPreferences(bool automaticChecks, bool includeBeta);

  signals:
    void changed();

  private:
    void schedule();
    void fetch(const QUrl &url, std::function<void(QByteArray, QString)> finished);

    QNetworkAccessManager *network;
    QTimer timer;
    bool pending = false;
    Result latest;
};
}
