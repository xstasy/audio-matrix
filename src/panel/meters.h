#pragma once
#include <QWidget>
#include <memory>

namespace MatrixMeters {
class Page final : public QWidget {
  public:
    explicit Page(QWidget *parent = nullptr);
    ~Page() override;
    void setOutput(int index, const QString &name, bool reserved = false);
    void refreshLayout();

  private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace MatrixMeters
