#pragma once
#include <QHash>
#include <QTimer>
#include <functional>

class QSocketNotifier;
class QWidget;

namespace Viz {
class VisualDpad final : public QObject {
  public:
    VisualDpad(QWidget *page, std::function<void(int)> step);
    ~VisualDpad() override;

  private:
    friend class VisualDpadTest;
    bool eventFilter(QObject *, QEvent *) override;
    bool foreground() const;
    void refresh();
    void stop();
    void scan();
    static bool gamepad(const QByteArray &keys, const QByteArray &axes);
    void watch(const QString &name, int fd);
    void detach(const QString &name);
    QWidget *page;
    std::function<void(int)> step;
    QTimer hotplug;
    QString directory = "/dev/input";
    QHash<QString, QSocketNotifier *> devices;
};
} // namespace Viz
