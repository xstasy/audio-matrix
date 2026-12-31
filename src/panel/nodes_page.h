#pragma once

#include "nodes_graph.h"
#include "nodes_view.h"
#include <QProcess>
#include <QTimer>
#include <QWidget>

class MixerWidget;
class ParticipantPage;
namespace Nodes {
class Page : public View {
    Q_OBJECT
  public:
    Page(MixerWidget *mixer, ParticipantPage *voices);
    ~Page() override;

  signals:
    void showVoices();

  private:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void rebuild();
    void launch();
    void receive();
    void edit(Cable next, Cable old);
    void message(const QString &error);

    MixerWidget *mixer;
    QProcess helper;
    QJsonObject graph;
    QTimer clearMessage, retry;
    QString micInput;
    bool microphoneChange = false, pending = false, paused = false;
};
} // namespace Nodes
