#pragma once

#include "nodes_graph.h"
#include "nodes_view.h"
#include <QProcess>
#include <QTimer>
#include <QWidget>

class MixerWidget;
class ParticipantPage;
namespace Nodes {
// A graph or edit result may already be in the pipe when the page hides.
// Only a graph after the last pause acknowledgement belongs to the new view.
class SnapshotState {
    unsigned outstanding = 0;
    bool stale = false;
  public:
    void pause() { ++outstanding; stale = true; }
    void paused() { if (outstanding) --outstanding; }
    bool waiting() const { return stale; }
    bool acceptGraph() {
        if (outstanding)
            return false;
        stale = false;
        return true;
    }
};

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
    SnapshotState snapshot;
    bool microphoneChange = false, pending = false;
};
} // namespace Nodes
