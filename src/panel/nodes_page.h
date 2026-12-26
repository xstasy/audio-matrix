#pragma once

#include "nodes_graph.h"
#include <QProcess>
#include <QTimer>
#include <QWidget>

class MixerWidget;
class QLabel;
class QPushButton;
namespace Nodes {
class Canvas;
class Page : public QWidget {
  public:
    explicit Page(MixerWidget *mixer);
    ~Page() override;

  private:
    void showEvent(QShowEvent *) override;
    void rebuild();
    void launch();
    void receive();
    void edit(Cable next, Cable old);
    void message(const QString &error);
    void showStatus();

    MixerWidget *mixer;
    Canvas *canvas;
    QLabel *status;
    QPushButton *disconnectButton;
    QProcess helper;
    QJsonObject graph;
    QTimer clearMessage, retry;
    QString hint, failure, warning, micInput;
    bool microphoneChange = false, pending = false;
};
} // namespace Nodes
