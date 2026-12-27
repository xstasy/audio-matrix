#pragma once
#include "audio_session.h"
#include "mpris.h"

namespace Viz {
struct Source;
QList<Player> playersForMix(const QList<Player> &players, const AudioSession &audio, const QList<Source> &sources,
                            const QMap<int, QString> &live);

namespace Playback {
QSet<QString> mixSinks(const QList<Source> &sources, const QMap<int, QString> &live,
                       const QMap<int, QString> &audible);
QList<Player> match(const QList<Player> &players, const QList<AudioSession::Application> &streams,
                    const QSet<uint32_t> &sinks);
} // namespace Playback
} // namespace Viz
