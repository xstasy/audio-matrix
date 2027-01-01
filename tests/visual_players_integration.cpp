// Run only on the private PipeWire graph created by meter_integration.sh.
#include "visual_players.h"
#include "visualizer.h"
#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QtTest/QTest>

using namespace Viz;

int main(int argc, char **argv) {
    const auto path = qgetenv("MATRIX_METER_TEST_DIR");
    if (path.isEmpty() || qgetenv("PIPEWIRE_RUNTIME_DIR") != path ||
        qgetenv("PULSE_SERVER") != "unix:" + path + "/pulse/native")
        return 77;
    QCoreApplication app(argc, argv);
    AudioSession audio;
    audio.setMeterView(AudioSession::MeterView::Hidden);
    audio.bindEndpoint(1, "meter_before");
    audio.bindEndpoint(2, "meter_after");
    audio.start();

    // Both real streams identify as pacat. Only their process IDs distinguish
    // them, so deliberately give the simulated players unrelated names.
    auto streamAt = [&](int index) {
        if (!audio.visualAvailable(index))
            return AudioSession::Application{};
        for (const auto &stream : audio.applications())
            if (stream.sink == audio.endpoint(index).id && !stream.corked && !stream.muted)
                return stream;
        return AudioSession::Application{};
    };
    if (!QTest::qWaitFor([&] { return streamAt(1).pid && streamAt(2).pid; }, 4000)) {
        qCritical() << "Missing active pacat streams or process IDs";
        return 1;
    }
    const auto first = streamAt(1), second = streamAt(2);
    for (auto pid : {first.pid, second.pid}) {
        QFile name(QString("/proc/%1/comm").arg(pid));
        if (!name.open(QIODevice::ReadOnly) || name.readAll().trimmed() != "pacat") {
            qCritical() << "Unexpected playback process" << pid;
            return 1;
        }
    }
    const QList<Player> players{{"org.mpris.MediaPlayer2.first", "First", {}, {}, "One", {}, first.pid},
                                {"org.mpris.MediaPlayer2.second", "Second", {}, {}, "Two", {}, second.pid}};
    const QList<Source> sources{{"bus_aux", "Aux", 1, {}}, {"A0", "Output", 2, {}}};
    const QMap<int, QString> both{{1, "bus_aux"}, {2, "A0"}};
    auto tracks = [&](const QMap<int, QString> &selected) {
        QStringList titles;
        for (const auto &player : playersForMix(players, audio, sources, selected))
            titles.append(player.title);
        return titles;
    };
    if (tracks({{1, "bus_aux"}}) != QStringList{"One"} || tracks({{2, "A0"}}) != QStringList{"Two"} ||
        tracks(both) != QStringList{"One", "Two"}) {
        qCritical() << "Incorrect two-source playback match" << tracks(both);
        return 1;
    }
    if (QProcess::execute("pactl", {"set-sink-input-mute", QString::number(first.index), "1"}) ||
        !QTest::qWaitFor([&] { return tracks(both) == QStringList{"Two"}; }, 4000)) {
        qCritical() << "Stream mute did not remove only the first player" << tracks(both);
        return 1;
    }
    return 0;
}
