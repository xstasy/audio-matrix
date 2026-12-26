#pragma once
#include <QWidget>

class AudioSession;
class QHBoxLayout;
class QLabel;
class QLineEdit;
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
    void resizeEvent(QResizeEvent *) override;
    void sizeControls(bool small);
    bool compact = false;
    QHBoxLayout *toolbar, *footer;
    QLabel *title;
    QLineEdit *search;
    QPushButton *zoomOut, *zoomLevel, *zoomIn, *fitButton, *arrangeButton;
    Status *status;
    QPushButton *disconnectButton;
    QString hint;
    QColor accent;
};
} // namespace Nodes
