#pragma once

#include <QString>

class AudioSession;
class QWidget;

QWidget *participantPage(const QString &effectsHelper = {}, AudioSession *audio = nullptr);
