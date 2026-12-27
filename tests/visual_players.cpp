#include "visual_players.h"
#include "visualizer.h"
#include <QCoreApplication>

#define CHECK(expr)                                                                                               \
    do {                                                                                                          \
        if (!(expr)) {                                                                                            \
            qCritical() << #expr << __LINE__;                                                                     \
            return 1;                                                                                             \
        }                                                                                                         \
    } while (false)

using namespace Viz;
using namespace Viz::Playback;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QList<Source> sources{{"voice_out", "Mic", 0, {}},
                                {"bus_aux", "Aux", 1, {"A0", "A1"}},
                                {"bus_media", "Media", 2, {"A1"}},
                                {"A0", "Speakers", 3, {}},
                                {"A1", "Headset", 4, {}}};
    QMap<int, QString> audible{
        {0, "voice_out"}, {1, "bus_aux"}, {2, "bus_media"}, {3, "alsa.speakers"}, {4, "alsa.headset"}};
    CHECK(mixSinks(sources, {{0, "voice_out"}}, audible).isEmpty());
    CHECK(mixSinks(sources, {{1, "bus_aux"}}, audible) == QSet<QString>{"bus_aux"});
    CHECK(mixSinks(sources, {{1, "bus_aux"}, {3, "A0"}}, audible) == QSet<QString>({"bus_aux", "alsa.speakers"}));
    CHECK(mixSinks(sources, {{4, "A1"}}, audible) == QSet<QString>({"bus_aux", "bus_media", "alsa.headset"}));
    audible.remove(1);
    CHECK(mixSinks(sources, {{4, "A1"}}, audible) == QSet<QString>({"bus_media", "alsa.headset"}));
    audible.remove(4);
    CHECK(mixSinks(sources, {{4, "A1"}}, audible).isEmpty());

    Player music{"org.mpris.MediaPlayer2.spotify", "Spotify", "com.spotify.Client", "Artist", "Song", {}, 101};
    Player browser{"org.mpris.MediaPlayer2.firefox.instance1", "Firefox", "firefox", "Band", "Concert", {}, 202};
    Player movie{"org.mpris.MediaPlayer2.vlc", "VLC", "vlc", {}, "Movie", {}, 303};
    AudioSession::Application aux{}, media{}, third{};
    aux.sink = 11;
    aux.pid = 101;
    media.sink = 12;
    media.pid = 222; // The browser's audio process has a different PID.
    media.desktopId = "org.mozilla.firefox.desktop";
    third.sink = 13;
    third.binary = "vlc";
    const QList<Player> players{music, browser, movie};
    const QList<AudioSession::Application> streams{aux, media, third};
    auto pair = match(players, streams, {11, 12, 13});
    CHECK(pair.size() == 2 && pair[0].service == music.service && pair[1].service == browser.service);
    pair = match(players, streams, {12, 13});
    CHECK(pair.size() == 2 && pair[0].service == browser.service && pair[1].service == movie.service);
    CHECK(match(players, streams, {}).isEmpty());
    CHECK(match(players, {}, {11}).isEmpty());
    third.desktopId = "com.another.Client";
    CHECK(match({music}, {third}, {13}).isEmpty());
    third.desktopId = music.desktopEntry;
    CHECK(match({music}, {third}, {13}).size() == 1);
    third.desktopId.clear();
    media.corked = true;
    aux.muted = true;
    CHECK(match(players, {aux, media}, {11, 12}).isEmpty());
    media.corked = aux.muted = false;

    // Matching a player to a different route by name must not override a PID.
    third.name = "Spotify";
    CHECK(match({music}, {third, aux}, {13}).isEmpty());
    // Matching the same stream via a proxy and a native service yields one card.
    aux.name = "Spotify";
    auto proxy = music;
    proxy.service = "org.mpris.MediaPlayer2.playerctld";
    proxy.pid = 999;
    pair = match({proxy, music, browser}, {aux, media}, {11, 12});
    CHECK(pair.size() == 2 && pair[0].service == music.service && pair[1].service == browser.service);

    // Suppress a split browser session until the stream title resolves it.
    auto tab = media;
    tab.sink = 15;
    CHECK(match({browser}, {tab, media}, {12}).isEmpty());
    media.title = "Band - Concert";
    CHECK(match({browser}, {tab, media}, {12}).size() == 1);
    CHECK(match({browser}, {tab, media}, {15}).isEmpty());
    tab.desktopId.clear();
    tab.title = media.title;
    CHECK(match({browser}, {tab}, {15}).isEmpty());
    return 0;
}
