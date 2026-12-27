#include "visual_players.h"
#include "visualizer.h"
#include <algorithm>
#include <utility>

namespace Viz {
namespace {
// Desktop IDs may include a reverse-DNS prefix and a .desktop suffix.
QString appKey(QString name) {
    name = name.trimmed().toCaseFolded();
    if (name.endsWith(".desktop"))
        name.chop(8);
    if (name.endsWith(".exe"))
        name.chop(4);
    name = name.section('/', -1).remove(' ').remove('-').remove('_');
    const auto leaf = name.section('.', -1);
    if (leaf != "client" && leaf != "player" && leaf != "app")
        name = leaf;
    if (name == "googlechrome" || name == "googlechromestable")
        return "chrome";
    if (name == "chromiumbrowser")
        return "chromium";
    if (name == "bravebrowser")
        return "brave";
    return name;
}

int score(const Player &player, const QSet<QString> &names, const AudioSession::Application &app) {
    int value = 0;
    if (player.pid > 0 && player.pid == app.pid)
        value = 3;
    else if (!app.desktopId.isEmpty() && !app.desktopId.compare(player.desktopEntry, Qt::CaseInsensitive))
        value = 2;
    else if (names.contains(appKey(app.desktopId)) || names.contains(appKey(app.binary)) ||
             names.contains(appKey(app.name)) || names.contains(appKey(app.node)))
        value = 1;
    // A browser can use one process for multiple tabs or a separate audio
    // process. Use the stream title to break ties, never as the only evidence.
    const bool title = !player.title.isEmpty() &&
                       (!app.title.compare(player.title, Qt::CaseInsensitive) ||
                        (player.title.size() >= 5 && app.title.contains(player.title, Qt::CaseInsensitive)));
    return value ? 2 * value + int(title) : 0;
}
} // namespace

QSet<QString> Playback::mixSinks(const QList<Source> &sources, const QMap<int, QString> &live,
                                 const QMap<int, QString> &audible) {
    QSet<QString> selected, result;
    for (const auto &s : sources)
        if (s.index != AudioSession::microphone && live.value(s.index) == s.id && audible.contains(s.index))
            selected.insert(s.id);
    for (const auto &s : sources) {
        if (s.index == AudioSession::microphone || !audible.contains(s.index))
            continue;
        if (selected.contains(s.id) || std::any_of(s.sends.cbegin(), s.sends.cend(),
                                                   [&](const QString &id) { return selected.contains(id); }))
            result.insert(audible.value(s.index));
    }
    return result;
}

QList<Player> Playback::match(const QList<Player> &players, const QList<AudioSession::Application> &streams,
                              const QSet<uint32_t> &sinks) {
    struct Match {
        const AudioSession::Application *stream;
        int score;
        Player player;
    };
    QList<Match> matches;
    for (const auto &player : players) {
        if (player.title.isEmpty() && player.artist.isEmpty())
            continue;
        QSet<QString> names{appKey(player.identity), appKey(player.desktopEntry),
                            appKey(player.service.section('.', 3, 3))};
        names.remove(QString());
        // Rank all streams first. An exact match on another route must
        // never fall back to a similarly named app on a selected channel.
        int best = 0;
        const AudioSession::Application *chosen = nullptr;
        bool elsewhere = false;
        for (const auto &stream : streams) {
            const int rank = score(player, names, stream);
            if (rank == 0 || rank < best)
                continue;
            if (rank > best) {
                best = rank;
                chosen = nullptr;
                elsewhere = false;
            }
            if (stream.corked || stream.muted)
                continue;
            if (!sinks.contains(stream.sink))
                elsewhere = true;
            else if (!chosen)
                chosen = &stream;
        }
        if (!chosen || elsewhere)
            continue;
        // Player proxies may re-export a native service. Keep one card per
        // matched stream, preferring a direct match to a forwarded identity.
        auto previous = std::find_if(matches.begin(), matches.end(),
                                     [chosen](const Match &entry) { return entry.stream == chosen; });
        if (previous == matches.end())
            matches.append({chosen, best, player});
        else if (best > previous->score)
            *previous = {chosen, best, player};
    }
    QList<Player> result;
    for (const auto &entry : std::as_const(matches)) {
        result.append(entry.player);
        if (result.size() == 2)
            break;
    }
    return result;
}

QList<Player> playersForMix(const QList<Player> &players, const AudioSession &audio, const QList<Source> &sources,
                            const QMap<int, QString> &live) {
    if (players.isEmpty() || live.isEmpty())
        return {};
    QMap<int, QString> audible;
    for (const auto &s : sources) {
        if (s.index == AudioSession::microphone || !audio.visualAvailable(s.index))
            continue;
        const auto &endpoint = audio.endpoint(s.index);
        const auto name = audio.sinkName(endpoint.id);
        if (!endpoint.muted && endpoint.volume > PA_VOLUME_MUTED && !name.isEmpty())
            audible.insert(s.index, name);
    }
    const auto destinations = Playback::mixSinks(sources, live, audible);
    QSet<uint32_t> sinks;
    for (const auto &app : audio.applications())
        if (destinations.contains(audio.destination(app.sink)))
            sinks.insert(app.sink);
    return Playback::match(players, audio.applications(), sinks);
}
} // namespace Viz
