#pragma once
#include <QQuickRhiItem>
#include <QVector4D>
#include <memory>

namespace Viz {
// Matches the uniform block in gold/common.glsl.
struct GoldFrame {
    QVector4D clock, audio, pulse, view, tint, vortices;
    float controls[16]{};
};
static_assert(sizeof(GoldFrame) == 160);
struct GoldState;
class GoldItem final : public QQuickRhiItem {
  public:
    explicit GoldItem(QQuickItem *parent);
    static bool supported(QRhi *device);
    bool failed() const;
    void present(GoldFrame frame);
    void transferFrom(GoldItem *source);

  private:
    QQuickRhiItemRenderer *createRenderer() override;
    std::shared_ptr<GoldState> state;
};
} // namespace Viz
