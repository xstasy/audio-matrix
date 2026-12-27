#pragma once
#include "visual_catalog.h"
#include "visual_history.h"
#include <QQuickWidget>
#include <QRectF>
#include <QVector4D>
#include <array>

namespace Viz {
class SceneItem;
class Canvas : public QQuickWidget {
  public:
    explicit Canvas(QWidget *parent = nullptr, History *session = nullptr);
    void setFlyingTitle(int lane, const QString &text, const QRectF &area);
    void present(const Visual &visual, const Look &look, const Frame &frame, float time);
    static void configureGraphics();

  protected:
    void resizeEvent(QResizeEvent *) override;

  private:
    SceneItem *scene;
    QString lettering;
    History local;
    History *history;
    bool usingHistory = false;
};
} // namespace Viz
