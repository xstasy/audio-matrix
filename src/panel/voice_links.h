#pragma once

#include <QElapsedTimer>
#include <QSet>
#include <memory>

// Pulse can lose the source index when filters sit between Voice Mic and
// a capture stream. Observe the PipeWire registry only for these candidates.
class VoiceLinks {
  public:
    VoiceLinks();
    ~VoiceLinks();
    void setRecorders(const QSet<quint64> &serials);
    bool active() const { return !recorders.isEmpty(); }
    bool poll();

  private:
    struct Graph;
    std::unique_ptr<Graph> graph;
    QSet<quint64> recorders;
    QElapsedTimer retry;
};
