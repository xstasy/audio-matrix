#pragma once
#include "visual_catalog.h"
#include <QQuickWidget>
#include <QVector4D>
#include <array>

namespace Viz {
class SceneItem;
class Canvas : public QQuickWidget {
  public:
    explicit Canvas(QWidget *parent = nullptr);
    void present(const Visual &visual, const Look &look, const Frame &frame, float time);
    static void configureGraphics();

  protected:
    void resizeEvent(QResizeEvent *) override;

  private:
    SceneItem *scene;
    QString lettering;
    QImage history;
    qint64 lastColumn = 0;
};
} // namespace Viz
