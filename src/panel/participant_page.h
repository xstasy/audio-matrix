#pragma once

#include <QWidget>

class AudioSession;
enum class CallerSection { Voice, Equalizer, Plugins };

class ParticipantPage : public QWidget {
  public:
    virtual bool setCallerMuted(const QString &id, bool muted) = 0;
    virtual bool openCaller(const QString &id, CallerSection section) = 0;
};

ParticipantPage *participantPage(const QString &effectsHelper = {}, AudioSession *audio = nullptr);
