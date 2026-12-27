#pragma once
#include "mpris.h"
#include <QWidget>

namespace Viz {
QString trackLabel(const QString &artist, const QString &title, const QString &separator = " – ");
class CoverArt;
class TrackCard final : public QWidget {
  public:
    explicit TrackCard(QWidget *parent);
    bool setTrack(const Player &player);
    static void arrange(TrackCard *left, TrackCard *right, QRect picture, QRect toolbar);

  private:
    CoverArt *art;
    bool rightSide = false;
    QUrl url;
    QString playerName, artist, title;
    QString description() const { return trackLabel(artist, title); }
    void paintEvent(QPaintEvent *) override;
};
} // namespace Viz
