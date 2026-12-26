#pragma once
#include <QWidget>
#include <memory>

class MixerWidget;

class RoutingPage : public QWidget {
    Q_OBJECT
  public:
    explicit RoutingPage(MixerWidget *mixer);
    ~RoutingPage() override;
    void refreshLayout(const QString &removed = {}, const QString &replacement = {});
    void releaseStreams();

  signals:
    void pendingChanged(int count);

  private:
    struct State;
    std::unique_ptr<State> state;
};
