#pragma once
#include <QWidget>

class AudioSession;
class QPushButton;
namespace Nodes {
class Canvas;
class Status;
class View : public QWidget {
  public:
    explicit View(AudioSession *);

  protected:
    void showStatus();
    Canvas *canvas;
    QString failure, warning;

  private:
    Status *status;
    QPushButton *disconnectButton;
    QString hint;
    QColor accent;
};
} // namespace Nodes
