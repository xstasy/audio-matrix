#pragma once
#include <QNetworkAccessManager>
#include <QTemporaryDir>
#include <memory>

namespace cues {
// One transfer per panel, independent of any individual editor's lifetime.
class Download : public QObject {
  public:
    explicit Download(QObject *parent = nullptr, QString fixtures = {});
    ~Download() override;
    static Download *shared();
    static bool installed();
    bool active() const { return bool(stage); }
    QString status() const;
    QString error() const { return failure; }
    void start();
    void cancel();

  private:
    void request();
    void read();
    void finish();
    void fail(QString message);
    QNetworkAccessManager network;
    std::unique_ptr<QTemporaryDir> stage;
    QNetworkReply *reply = nullptr;
    QByteArray data;
    int step = 0;
    QString failure, source;
};
} // namespace cues
