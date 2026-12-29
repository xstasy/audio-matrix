#pragma once

#include <QWidget>

class AudioSession;
class ParticipantPage : public QWidget {
  public:
    virtual bool setCallerMuted(const QString &id, bool muted) = 0;
};

ParticipantPage *participantPage(const QString &effectsHelper = {}, AudioSession *audio = nullptr);
