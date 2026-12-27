#pragma once
#include "mpris.h"
#include "visual_settings.h"
#include <QWidget>

namespace Viz {
QString trackLabel(const QString &artist, const QString &title, const QString &separator = " – ");
class CoverArt;
class TrackOverlay final : public QWidget {
  public:
    explicit TrackOverlay(QWidget *parent);
    bool setTrack(const Player &player, TrackStyle style);
    void setMotion(float time, float level, float beat);
    QString flyingTitle() const;
    QRect titleArea() const;
    static void arrange(TrackOverlay *left, TrackOverlay *right, QRect picture, QRect toolbar);

  private:
    CoverArt *art;
    TrackStyle style = TrackStyle::Off;
    bool rightSide = false;
    float roll = 0, yaw = 0, pitch = 0, lift = 0, scale = 1;
    int coverWidth() const;
    QUrl url;
    QString playerName, artist, title;
    QString description() const { return trackLabel(artist, title); }
    void paintEvent(QPaintEvent *) override;
};
} // namespace Viz
