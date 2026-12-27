#pragma once

#include <QFutureWatcher>
#include <QImage>
#include <QUrl>

namespace Viz {
class CoverArt final : public QObject {
    Q_OBJECT
  public:
    explicit CoverArt(QObject *parent = nullptr);
    ~CoverArt() override;
    void setUrl(const QUrl &url);
    QImage image() const { return cover; }

  signals:
    void changed();

  private:
    void start();
    QUrl requested, loading;
    QImage cover;
    QFutureWatcher<QImage> worker;
};
} // namespace Viz
