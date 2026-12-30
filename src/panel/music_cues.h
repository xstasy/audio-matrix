#pragma once
#include "visual_audio.h"
#include <QJsonObject>
#include <memory>

// One bounded worker per requested stream. The producer only copies fresh
// samples. A reset retires pending jobs as well as the last published cues.
class MusicCues {
  public:
    MusicCues();
    ~MusicCues();
    void submit(const Viz::Block &block);
    void reset();
    QJsonObject latest(qint64 now) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
