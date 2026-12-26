// Run with QT_QPA_PLATFORM=offscreen. Isolate all control writes from the desktop.
#include "channel_strip.h"
#include "filter_settings.h"
#include "mixer_widget.h"
#include "nodes_visibility.h"
#include <QtTest>
#include <QtWidgets>
#include <algorithm>

static void checkMixerShortcuts(QTabWidget &tabs, MixerWidget *mixer) {
    auto selectedStrip = [&] {
        QString selected;
        for (auto frame : mixer->findChildren<QFrame *>("strip")) {
            auto *strip = static_cast<ChannelStrip *>(frame);
            if (strip->header->accessibleDescription() == "Selected channel") {
                if (!selected.isEmpty())
                    qFatal("Multiple selected strips");
                selected = strip->header->text();
            }
        }
        return selected;
    };
    auto tab = new QWidget;
    tabs.addTab(tab, "Other controls");
    tabs.setCurrentWidget(tab);
    if (!selectedStrip().isEmpty())
        qFatal("A strip was selected before the first F22 tap");
    QTest::keyPress(tab, Qt::Key_F22);
    if (!selectedStrip().isEmpty())
        qFatal("F22 changed channels before release");
    QTest::keyRelease(tab, Qt::Key_F22);
    if (tabs.currentWidget() != mixer || selectedStrip() != "Game")
        qFatal("F22 did not show the selected mixer channel");
    QTest::keyClick(mixer, Qt::Key_F22);
    if (selectedStrip() != "Chat")
        qFatal("The second tap did not select Chat");

    auto faderFor = [mixer](const QString &title) -> QSlider * {
        for (auto *fader : mixer->findChildren<QSlider *>())
            if (fader->accessibleName() == title + " gain")
                return fader;
        qFatal("Missing fader");
    };
    auto checkGain = [&](const QString &title) {
        auto *selected = faderFor(title);
        auto *game = faderFor("Game");
        selected->setEnabled(true);
        game->setEnabled(true);
        const int gameGain = game->value();
        const int startingGain = selected->value();
        QTest::keyClick(mixer, Qt::Key_F23);
        if (selected->value() != startingGain - 10 || game->value() != gameGain)
            qFatal("F23 did not lower only the selected fader by 1 dB");
        QTest::keyClick(mixer, Qt::Key_F24);
        if (selected->value() != startingGain)
            qFatal("F24 did not raise the selected fader by 1 dB");
        selected->setEnabled(false);
        game->setEnabled(false);
    };
    checkGain("Chat");

    for (const QString &title : {"Media", "Aux", "A0", "A1", "A2", "Game"}) {
        QTest::keyClick(mixer, Qt::Key_F22);
        if (selectedStrip() != title)
            qFatal("F22 did not cycle through the playback strips in order");
        if (title == "A0")
            checkGain(title);
    }

    QPushButton *mic = nullptr;
    for (auto *mute : mixer->findChildren<QPushButton *>("mute"))
        if (mute->accessibleName() == "Mute Microphone")
            mic = mute;
    if (!mic)
        qFatal("Missing microphone mute button");
    mic->setEnabled(true);
    QSignalSpy mutes(mic, &QPushButton::toggled);
    QTest::keyPress(mixer, Qt::Key_F22);
    QKeyEvent repeat(QEvent::KeyPress, Qt::Key_F22, Qt::NoModifier, {}, true);
    QApplication::sendEvent(mixer, &repeat);
    if (mutes.count())
        qFatal("F22 muted before the hold threshold");
    // Cover a release delivered after the threshold but before the timer callback.
    QTest::qSleep(520);
    QTest::keyRelease(mixer, Qt::Key_F22);
    if (mutes.count() != 1 || !mic->isChecked() || selectedStrip() != "Game")
        qFatal("Holding F22 did not toggle only the microphone");
    mic->setEnabled(false);
}

static void checkHiddenNodes(MixerWidget *mixer) {
    QSettings settings("LocalAudio", "Nodes");
    settings.setValue("Positions/microphones/test", QPointF(32, 50));
    Nodes::hideNode("webcam");
    Nodes::hideNode("webcam");
    Nodes::hideNode("monitor");
    QSignalSpy refresh(mixer, &MixerWidget::routingChanged);
    auto preferences = [&](int count, bool save) {
        QTimer::singleShot(0, mixer, [=] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *restore = dialog ? dialog->findChild<QCheckBox *>("restoreHiddenNodes") : nullptr;
            if (!restore || restore->isEnabled() != (count > 0) || restore->isChecked() ||
                !restore->text().contains(QString::number(count)))
                qFatal("Unexpected hidden nodes setting");
            restore->click();
            if (save)
                dialog->accept();
            else
                dialog->reject();
        });
        mixer->preferences();
    };
    preferences(2, false);
    if (Nodes::hiddenNodes().size() != 2 || !refresh.isEmpty())
        qFatal("Cancel changed hidden nodes");
    preferences(2, true);
    if (!Nodes::hiddenNodes().isEmpty() || refresh.isEmpty() ||
        settings.value("Positions/microphones/test").toPointF() != QPointF(32, 50))
        qFatal("Restoring nodes should refresh the graph and preserve positions");
    preferences(0, false);
}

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
    cli.write("#!/bin/sh\necho \"$@\" >> \"$ROUTE_LOG\"\nexit \"${TEST_ROUTE_FAILURE:-0}\"\n");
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
    if (mixer->outputName(0).isEmpty() || mixer->outputName(1).isEmpty() ||
        mixer->outputName(2) != "bus_stream" || !mixer->outputCaption(2).contains("Stream"))
        qFatal("Missing output identities while offline");
    QSignalSpy changes(mixer, &MixerWidget::routingChanged);
    QPushButton *gameStream = nullptr;
    const QStringList buses{"game", "chat", "media", "aux"};
    const QStringList destinations{"maxwell", "spdif", "stream"};
    for (int bus = 0; bus < buses.size(); ++bus) {
        for (int slot = 0; slot < destinations.size(); ++slot) {
            const auto node = "bus_" + buses[bus] + "_" + destinations[slot] + "_in";
            auto it = std::find_if(routes.begin(), routes.end(), [&](QPushButton *button) {
                return button->property("path") == node;
            });
            if (it == routes.end() || (*it)->icon().isNull() || (*it)->accessibleName().isEmpty())
                qFatal("Missing Mixer send or icon");
            auto *route = *it;
            if (node == "bus_game_stream_in")
                gameStream = route;
            const bool enabled = slot != 2 || (bus != 1 && bus != 3);
            if (mixer->sendEnabled(bus, slot) != enabled || route->isChecked() == enabled)
                qFatal("Unexpected initial send state");

            changes.clear();
            if (!mixer->setSendEnabled(bus, slot, enabled) || !changes.isEmpty())
                qFatal("Redrawing a cable should not reapply it");
            if (!mixer->setSendEnabled(bus, slot, !enabled) || changes.size() != 1 ||
                route->isChecked() != enabled || settings.routeMuted(node) != enabled)
                qFatal("Nodes did not update Mixer");
            expect(node, enabled ? "0.0000000" : "1.0000000");
            route->click();
            if (mixer->sendEnabled(bus, slot) != enabled || changes.size() != 2 ||
                settings.routeMuted(node) == enabled)
                qFatal("Mixer did not update Nodes");
            expect(node, enabled ? "1.0000000" : "0.0000000");
        }
    }
    changes.clear();
    qputenv("TEST_ROUTE_FAILURE", "1");
    if (!gameStream || mixer->setSendEnabled(0, 2, false) || !mixer->sendEnabled(0, 2) ||
        gameStream->isChecked() || !changes.isEmpty() || FilterSettings().routeMuted("bus_game_stream_in"))
        qFatal("A failed edit changed the saved route");
    expect("bus_game_stream_in", "0.0000000");
    gameStream->click();
    if (gameStream->isChecked() || !changes.isEmpty() || !mixer->sendEnabled(0, 2))
        qFatal("A failed Mixer edit did not restore the button and cable");
    expect("bus_game_stream_in", "0.0000000");
    qunsetenv("TEST_ROUTE_FAILURE");
    slider->setValue(-50);
    QTest::qWait(60);
    expect("bus_chat_maxwell_in", "0.5000000");
    if (!changes.isEmpty() || !mixer->sendEnabled(1, 0))
        qFatal("Crossfading changed the cable state");
    mixer->setSendEnabled(1, 0, false);
    expect("bus_chat_maxwell_in", "0.0000000");
    mixer->setSendEnabled(1, 0, true);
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
    checkMixerShortcuts(tabs, mixer);
    checkHiddenNodes(mixer);
}
