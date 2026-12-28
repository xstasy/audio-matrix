#pragma once
#include "visual_catalog.h"
#include "visual_history.h"
#include <QQuickWidget>
#include <QRectF>
#include <QVector4D>
#include <array>

namespace Viz {
class SceneItem;
class FadingScene;
class Canvas : public QQuickWidget {
  public:
    explicit Canvas(QWidget *parent = nullptr, History *session = nullptr);
    void setFlyingTitle(int lane, const QString &text, const QRectF &area);
    void beginTransition(int durationMs, const Visual &from, const Look &look);
    void takeTransitionFrom(Canvas *source);
    void finishTransition();
    bool transitioning() const { return outgoing != nullptr; }
    void present(const Visual &visual, const Look &look, const Frame &frame, float time);
    static void configureGraphics();
    bool goldSupported() const;
    QSize goldFieldSize() const;
    QSize goldOutputSize() const;

  private:
    SceneItem *scene;
    FadingScene *outgoing = nullptr;
    History local;
    History *history;
};
} // namespace Viz
