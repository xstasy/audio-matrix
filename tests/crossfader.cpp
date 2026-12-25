// Run with QT_QPA_PLATFORM=offscreen. Isolate all control writes from the desktop.
#include "filter_settings.h"
#include "mixer_widget.h"
#include <QtTest>
#include <QtWidgets>

int main(int argc, char **argv) {
    QTemporaryDir dir;
    if (!dir.isValid())
        return 1;
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    qputenv("PULSE_SERVER", "unix:/nonexistent/audio-matrix-test");
    qputenv("PATH", dir.path().toUtf8());
    qputenv("ROUTE_LOG", dir.filePath("routes").toUtf8());
    QFile cli(dir.filePath("pw-cli"));
    if (!cli.open(QIODevice::WriteOnly))
        return 1;
    cli.write("#!/bin/sh\necho \"$@\" >> \"$ROUTE_LOG\"\n");
    cli.close();
    cli.setPermissions(QFile::ReadOwner | QFile::ExeOwner);

    QApplication app(argc, argv);
    FilterSettings settings;
    QTabWidget tabs;
    auto mixer = new MixerWidget(&tabs, settings);
    tabs.addTab(mixer, "Mixer");
    auto bar = mixer->createCrossfader(settings);
    tabs.setCornerWidget(bar);
    tabs.show();
    QTest::qWait(30);
    auto slider = bar->findChild<QSlider *>();
    auto button = [bar](QString label) -> QPushButton * {
        for (auto b : bar->findChildren<QPushButton *>())
            if (b->accessibleName() == label)
                return b;
        qFatal("Missing button");
    };
    auto expect = [&](QString node, QString gain) {
        QFile log(dir.filePath("routes"));
        if (!log.open(QIODevice::ReadWrite))
            qFatal("No route log");
        auto line = log.readLine();
        if (!line.contains(node.toUtf8()) || !line.contains(gain.toUtf8()))
            qFatal("Unexpected command: %s", line.constData());
        const auto rest = log.readAll();
        log.resize(0);
        log.seek(0);
        log.write(rest);
    };
    auto routes = mixer->findChildren<QPushButton *>("route");
    if (routes.size() != 12 || mixer->findChildren<QPushButton *>("mute").size() != 8)
        qFatal("Unexpected number of mute controls");
    for (auto route : routes) {
        if (route->icon().isNull() || route->accessibleName().isEmpty())
            qFatal("Route is missing an icon or accessible name");
        if (route->property("path") == "bus_game_stream_in") {
            route->click();
            expect("bus_game_stream_in", "0.0000000");
            if (!route->isChecked() || !settings.routeMuted("bus_game_stream_in"))
                qFatal("Failed to mute the Game stream");
            route->click();
            expect("bus_game_stream_in", "1.0000000");
        }
    }
    slider->setValue(-50);
    QTest::qWait(60);
    expect("bus_chat_maxwell_in", "0.5000000");
    button("Crossfade A1")->click();
    expect("bus_chat_maxwell_in", "1.0000000");
    expect("bus_chat_spdif_in", "0.5000000");
    settings.setValue("bus_chat_spdif_in", "routeMuted", true);
    settings.apply("bus_chat_spdif_in");
    expect("bus_chat_spdif_in", "0.0000000");
    QTimer::singleShot(0, [] {
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu || menu->actions().size() != 3)
            qFatal("Unexpected channel menu");
        for (auto action : menu->actions()) {
            if (action->text() == "Media") {
                menu->setActiveAction(action);
                QTest::keyClick(menu, Qt::Key_Return);
                return;
            }
        }
        qFatal("Missing Media");
    });
    button("Right channel: Chat")->click();
    expect("bus_chat_spdif_in", "0.0000000");
    expect("bus_media_spdif_in", "0.5000000");
    slider->setValue(100);
    QTest::qWait(60);
    expect("bus_media_spdif_in", "1.0000000");
    expect("bus_game_spdif_in", "0.0000000");
    QTest::mouseDClick(slider, Qt::LeftButton);
    QTest::qWait(60);
    expect("bus_game_spdif_in", "1.0000000");
    if (slider->value() || QFileInfo(dir.filePath("routes")).size())
        qFatal("Unexpected residual fade or extra route writes");
}
