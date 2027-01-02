// Run with QT_QPA_PLATFORM=offscreen. Isolate all control writes from the desktop.
#include "build_info.h"
#include "update_settings.h"
#include "channel_strip.h"
#include "channel_icons.h"
#include "controls.h"
#include "filter_settings.h"
#include "headset_battery.h"
#include "layout_editor.h"
#include "mixer_widget.h"
#include "nodes_visibility.h"
#include "output_icons.h"
#include <QtTest>
#include <QtWidgets>
#include <algorithm>

static QPushButton *barButton(QWidget *bar, const QString &name) {
    for (auto *button : bar->findChildren<QPushButton *>())
        if (button->accessibleName() == name)
            return button;
    qFatal("Missing button: %s", qPrintable(name));
}

static void checkBatterySpacing(QTabWidget &tabs, QWidget *bar) {
    const auto size = tabs.size();
    auto *first = static_cast<HeadsetBattery *>(bar->findChild<QLabel *>("headsetBattery0"));
    auto *second = static_cast<HeadsetBattery *>(bar->findChild<QLabel *>("headsetBattery1"));
    if (!first || !second) qFatal("Missing battery widgets");
    auto *a0 = barButton(bar, "Crossfade A0");
    auto *a1 = barButton(bar, "Crossfade A1");
    auto *left = barButton(bar, "Left channel: Game");
    auto *right = barButton(bar, "Right channel: Chat");
    auto *slider = bar->findChild<QSlider *>();
    const QList<QWidget *> controls{first, a0, a1, second, left, slider, right};
    for (int width : {1340, 700, 1340}) {
        tabs.resize(width, size.height());
        auto checkGaps = [&] {
            QCoreApplication::processEvents();
            // The tab corner resizes after the toolbar's layout request.
            if (!QTest::qWaitFor([bar] { return bar->width() == bar->sizeHint().width(); }, 500))
                qFatal("Toolbar width did not settle: %d, expected %d", bar->width(), bar->sizeHint().width());
            const int expected = width == 700 ? 4 : 6;
            int end = -1;
            for (auto *control : controls) {
                if (control->isHidden()) continue;
                const int x = control->mapTo(bar, QPoint()).x();
                if (end >= 0 && x - end != expected)
                    qFatal("Gap before %s at width %d: got %d, expected %d",
                           qPrintable(control->accessibleName()), width, x - end, expected);
                end = x + control->width();
            }
        };
        first->setReading({{"level", 95}});
        second->setReading({});
        checkGaps();
        int position = -1;
        for (int value : {7, 57, 100}) {
            first->setReading({{"level", value}, {"dock", 100}}, true);
            second->setReading({{"level", value}}, true);
            checkGaps();
            const int next = slider->mapTo(&tabs, QPoint{}).x();
            if (position >= 0 && position != next) qFatal("Charge percentage shifted the slider");
            position = next;
        }
        first->setReading({});
        checkGaps();
        second->setReading({});
        checkGaps();
    }
    tabs.resize(size);
    QCoreApplication::processEvents();
}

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
    // The test endpoint is offline, so the requested toggle cannot be committed.
    if (mutes.count() != 1 || !mutes.first().first().toBool() || mic->isChecked() || selectedStrip() != "Game")
        qFatal("Holding F22 should request mute once and reflect the offline microphone");
    mic->setEnabled(false);
}

static void checkSpectrumMode(MixerWidget *mixer, bool enabled) {
    const auto strips = mixer->findChildren<QFrame *>("strip");
    if (strips.isEmpty()) qFatal("Missing channel strips");
    int active = 0;
    for (auto *frame : strips) {
        auto *strip = static_cast<ChannelStrip *>(frame);
        if (strip->fader->spectrumMode() != enabled) qFatal("Unexpected spectrum layout");
        if (enabled && frame->isVisible() && !mixer->window()->isMinimized()) ++active;
    }
    for (int i = 0; i < AudioSession::endpointCount; ++i)
        if (mixer->session()->spectrumEnabled(i)) --active;
    if (active) qFatal("Spectrum analysis did not follow the visible strips");
}

static void checkRoutingWindow(QTabWidget &tabs, MixerWidget *mixer) {
    auto gear = new QPushButton(&tabs);
    gear->setFixedSize(36, 36);
    QPointer<QWidget> routing = new QWidget;
    mixer->setRoutingWindow(routing, gear);
    if (!routing->isWindow() || routing->isVisible() || tabs.indexOf(routing) >= 0)
        qFatal("Routing must start as a separate hidden window");
    auto badge = gear->findChild<QLabel *>();
    mixer->setRoutingPending(12);
    if (!badge || badge->isHidden() || badge->text() != "9+" || !gear->toolTip().contains("12"))
        qFatal("Pending approvals missing on Settings");
    const auto selected = tabs.currentWidget();
    QTimer::singleShot(0, mixer, [mixer] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) qFatal("Settings did not open");
        auto *version = dialog->findChild<QLabel *>("runningVersion");
        const auto build = Updates::Build::current();
        if (!version || build.version.isEmpty() || !version->text().contains(build.version) ||
            !version->toolTip().contains(build.architecture))
            qFatal("Missing running version or CPU target");
        if (!dialog->findChild<QPushButton *>("checkUpdates"))
            qFatal("Missing manual update check");
        for (auto *button : dialog->findChildren<QPushButton *>()) {
            if (button->property("controlId") != "routing") continue;
            if (!button->text().contains("12 pending")) qFatal("Missing approvals on Routing");
            mixer->setRoutingPending(1);
            if (!button->text().contains("1 pending")) qFatal("Stale approval count in Settings");
            button->click();
            return;
        }
        qFatal("Missing Routing in Settings");
    });
    mixer->preferences();
    if (QApplication::activeModalWidget() || !routing->isVisible() || routing->isModal() ||
        tabs.currentWidget() != selected || !routing->windowTitle().contains("1 pending"))
        qFatal("Opening Routing must leave the current tab available");
    const auto size = routing->size();
    routing->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (!routing || routing->isVisible() || badge->isHidden())
        qFatal("Closing Routing dropped the window or a pending approval");
    mixer->setRoutingPending(0);
    if (!badge->isHidden() || gear->toolTip() != "Settings")
        qFatal("Settings did not clear the approval count");
    if (!Controls::instance().dispatch("routing") || !routing->isVisible() || routing->size() != size)
        qFatal("Routing action must reopen the same window");
    routing->close();
    QTimer::singleShot(0, mixer, [] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *spectrum = dialog->findChild<QCheckBox *>("mixerSpectrum");
        spectrum->click();
        QTimer::singleShot(0, dialog, [] {
            auto *question = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!question) qFatal("Routing discarded unsaved settings");
            question->button(QMessageBox::Cancel)->click();
        });
        for (auto *button : dialog->findChildren<QPushButton *>())
            if (button->property("controlId") == "routing") button->click();
        if (!dialog->isVisible() || !spectrum->isChecked()) qFatal("Canceled launch lost pending edits");
        dialog->reject();
    });
    mixer->preferences();
    if (routing->isVisible()) qFatal("Canceled launch opened Routing");
}

static void checkRestartPrompt(MixerWidget *mixer) {
    QSignalSpy requests(mixer->updates(), &Updates::Controller::restartRequested);
    for (auto choice : {QMessageBox::Cancel, QMessageBox::Discard, QMessageBox::Save}) {
        requests.clear();
        QTimer::singleShot(0, mixer, [choice] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *page = dialog->findChild<Updates::Settings *>();
            for (auto *action : page->findChildren<QAction *>())
                if (action->text() == "Beta and stable") action->trigger();
            if (!page->modified()) qFatal("Update controls lost unsaved edits");
            QTimer::singleShot(0, dialog, [choice] {
                auto *question = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (!question || !question->text().contains("restart")) qFatal("No restart confirmation");
                question->button(choice)->click();
            });
            page->restartRequested();
            if (choice == QMessageBox::Cancel) {
                if (!dialog->isVisible() || !page->modified()) qFatal("Cancel lost unsaved edits");
                dialog->reject();
            }
        });
        mixer->preferences(true);
        QCoreApplication::processEvents();
        if (requests.count() != (choice != QMessageBox::Cancel) ||
            mixer->updates()->beta() != (choice == QMessageBox::Save))
            qFatal("Restart did not honor the Settings choice");
    }
    mixer->updates()->setPreferences(false, false);
}

static void checkPreferences(MixerWidget *mixer) {
    QSettings settings("LocalAudio", "Nodes");
    settings.setValue("Positions/microphones/test", QPointF(32, 50));
    Nodes::hideNode("webcam");
    Nodes::hideNode("webcam");
    Nodes::hideNode("monitor");
    QSignalSpy refresh(mixer, &MixerWidget::routingChanged);
    auto preferences = [&](int count, bool save, bool expectMaxwell, bool expectSpectrum) {
        QTimer::singleShot(0, mixer, [=] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *restore = dialog ? dialog->findChild<QCheckBox *>("restoreHiddenNodes") : nullptr;
            if (!restore || restore->isEnabled() != (count > 0) || restore->isChecked() ||
                !restore->text().contains(QString::number(count)))
                qFatal("Unexpected hidden nodes setting");
            auto *maxwell = dialog->findChild<QCheckBox *>("maxwellRecovery");
            if (!maxwell || !maxwell->isEnabled() || maxwell->isChecked() != expectMaxwell)
                qFatal("Unexpected Maxwell recovery preference");
            auto *spectrum = dialog->findChild<QCheckBox *>("mixerSpectrum");
            if (!spectrum || spectrum->isChecked() != expectSpectrum)
                qFatal("Unexpected analyzer preference");
            spectrum->click();
            maxwell->click();
            restore->click();
            if (save)
                dialog->accept();
            else
                dialog->reject();
        });
        mixer->preferences();
    };
    checkSpectrumMode(mixer, false);
    preferences(2, false, true, false);
    checkSpectrumMode(mixer, false);
    if (Nodes::hiddenNodes().size() != 2 || !refresh.isEmpty())
        qFatal("Cancel changed hidden nodes");
    preferences(2, true, true, false);
    checkSpectrumMode(mixer, true);
    if (!Nodes::hiddenNodes().isEmpty() || refresh.isEmpty() ||
        settings.value("Positions/microphones/test").toPointF() != QPointF(32, 50))
        qFatal("Restoring nodes should refresh the graph and preserve positions");
    preferences(0, false, false, true);
    checkSpectrumMode(mixer, true);
    QSettings recovery(QSettings::IniFormat, QSettings::UserScope, "LocalAudio", "Recovery");
    if (recovery.value("maxwell", true).toBool())
        qFatal("Cancel should preserve the saved Maxwell recovery opt-out");
}

static void checkMeterPerformance(MixerWidget *mixer) {
    using Profile = MeterPerformance;
    auto *session = mixer->session();
    session->setDisplayRefreshRate(60);
    if (session->meterTargetHz() != 144 || session->meterPerformance().fixedHz != 144)
        qFatal("Saving unrelated settings lost the old fixed rate");
    auto change = [&](Profile::Level level, bool save) {
        QTimer::singleShot(0, mixer, [=] {
            auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *slider = d->findChild<QSlider *>("meterPerformance");
            auto *description = d->findChild<QLabel *>("meterPerformanceDescription");
            if (!slider || !description || d->findChild<QComboBox *>("meterRefreshHz"))
                qFatal("Expected one shared performance slider");
            slider->setValue(level);
            if (level == Profile::High && !session->meterPerformance().displayOverrideHz) {
                session->setDisplayRefreshRate(165);
                if (!description->text().contains("165 Hz") || !description->text().contains("below 200 Hz"))
                    qFatal("High did not follow the screen while Settings was open");
                session->setDisplayRefreshRate(60);
            }
            if (save) d->accept();
            else d->reject();
        });
        mixer->preferences();
    };
    change(Profile::High, false);
    if (session->meterTargetHz() != 144) qFatal("Cancel changed a fixed refresh rate");
    change(Profile::High, true);
    if (session->meterTargetHz() != 60 || !session->meterPerformance().extraBass())
        qFatal("High lost bass detail on a 60 Hz display");
    change(Profile::Medium, true);
    if (session->meterTargetHz() != 60 || session->meterPerformance().extraBass())
        qFatal("Medium should use standard EQ detail at 60 Hz");
    change(Profile::High, true);
    session->setDisplayRefreshRate(144);
    if (session->meterTargetHz() != 144) qFatal("High did not follow the display");
    change(Profile::VeryHigh, true);
    if (session->meterTargetHz() != 288) qFatal("Very High did not double the display rate");
    session->setDisplayRefreshRate(540);
    if (session->meterTargetHz() != 1000) qFatal("Very High exceeded the cap");
    change(Profile::High, true);
    auto setOverride = [&](int hz, bool save) {
        const int previous = session->meterPerformance().displayOverrideHz;
        QTimer::singleShot(0, mixer, [=] {
            auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *toggle = d->findChild<QCheckBox *>("displayOverride");
            auto *rate = d->findChild<QSpinBox *>("displayOverrideHz");
            if (!toggle || !rate || toggle->isChecked() != bool(previous) ||
                (previous && rate->value() != previous))
                qFatal("Settings did not restore the display override");
            toggle->setChecked(hz != 0);
            if (hz) rate->setValue(hz);
            if (save) d->accept();
            else d->reject();
        });
        mixer->preferences();
        const int expected = save ? hz : previous;
        if (session->meterPerformance().displayOverrideHz != expected ||
            Profile::load(QSettings("LocalAudio", "Display")).displayOverrideHz != expected)
            qFatal("Unexpected display override after closing Settings");
    };
    setOverride(137, true);
    session->setDisplayRefreshRate(180);
    setOverride(240, false);
    if (session->meterTargetHz() != 137 || !session->meterPerformance().extraBass())
        qFatal("High lost the display override or bass detail");
    change(Profile::Medium, true);
    if (session->meterTargetHz() != 137 || session->meterPerformance().extraBass())
        qFatal("Medium should switch to standard detail at the override rate");
    change(Profile::Ultra, false);
    if (session->meterPerformance().level != Profile::Medium || session->meterTargetHz() != 137)
        qFatal("Cancel changed the saved detail or override");
    change(Profile::High, true);
    if (session->meterTargetHz() != 137 || !session->meterPerformance().extraBass())
        qFatal("High should restore bass detail at the override rate");
    setOverride(0, true);
    if (session->meterTargetHz() != 180) qFatal("High did not resume following the current screen");
    checkSpectrumMode(mixer, true);
}

static void checkOutputIcons(MixerWidget *mixer, FilterSettings &settings, QWidget *bar) {
    QSettings display("LocalAudio", "Display");
    const QStringList devices{mixer->outputName(0), mixer->outputName(1), mixer->outputName(2)};
    display.setValue(devices[0] + "/icon", 0);
    if (OutputIcons::preference(display, devices[0]) != "Auto")
        qFatal("Legacy automatic icon was lost");
    display.setValue(devices[0] + "/icon", 1);
    display.setValue(devices[1] + "/icon", 2);
    display.sync();
    mixer->refreshOutputIcons();
    if (mixer->outputIcon(0) != "Headphones" || mixer->outputIcon(1) != "Speakers" ||
        mixer->outputIcon(2) != "Stream" || OutputIcons::resolve("usb_Arctis_Nova", "Auto") != "Headphones")
        qFatal("Legacy preferences or automatic output detection failed");
    QSignalSpy layoutChanges(mixer, &MixerWidget::layoutChanged);
    QSignalSpy devicesChanged(mixer, &MixerWidget::outputsChanging);
    QSignalSpy refresh(mixer, &MixerWidget::routingChanged);
    auto eq = new QPushButton(mixer);
    eq->setProperty("output", 2);
    mixer->addOutputEqGroup(eq);
    const QStringList old{"Headphones", "Speakers", "Auto"};
    const QStringList next{"Speakers", "Headphones", "Broadcast"};
    auto edit = [&](bool apply) {
        QTimer::singleShot(0, mixer, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto buttons = dialog ? dialog->findChild<QDialogButtonBox *>() : nullptr;
            if (!buttons || buttons->button(QDialogButtonBox::Apply)->isEnabled())
                qFatal("Expected an unchanged Channels and outputs dialog");
            for (int slot = 0; slot < 3; ++slot) {
                auto picker = dialog->findChild<QComboBox *>(QString("outputIcon%1").arg(slot));
                if (!picker || !picker->isEnabled() || picker->currentText() != old[slot] ||
                    picker->count() != 14)
                    qFatal("Missing output icon options or incorrect initial preference");
                for (const auto &choice : OutputIcons::choices())
                    if (picker->itemIcon(picker->findText(choice)).isNull())
                        qFatal("Missing output icon preview");
                picker->setCurrentText(next[slot]);
                if (!slot) continue;
                auto active = dialog->findChild<QCheckBox *>(QString("enableA%1").arg(slot));
                active->click();
                if (picker->isEnabled()) qFatal("Disabled output retained an active picker");
                active->click();
                if (!picker->isEnabled() || picker->currentText() != next[slot])
                    qFatal("Toggling an output lost its staged icon");
            }
            if (!buttons->button(QDialogButtonBox::Apply)->isEnabled())
                qFatal("Icon changes did not enable Apply");
            buttons->button(apply ? QDialogButtonBox::Apply : QDialogButtonBox::Cancel)->click();
        });
        editLayout(*mixer, settings, mixer);
    };
    edit(false);
    if (!refresh.isEmpty() || mixer->outputIcon(2) != "Stream" || display.contains(devices[0] + "/outputIcon"))
        qFatal("Cancel saved an output icon");
    edit(true);
    if (!layoutChanges.isEmpty() || !devicesChanged.isEmpty() || refresh.size() != 1 ||
        mixer->isSpeaker(0) || !mixer->isSpeaker(1) || QFileInfo(qEnvironmentVariable("ROUTE_LOG")).size())
        qFatal("Icon-only Apply should refresh Nodes without changing layout, audio or spatial defaults");
    auto matches = [&](QPushButton *button, int slot) {
        return button->icon().pixmap(24).toImage() == ChannelIcons::routeIcon(next[slot]).pixmap(24).toImage();
    };
    for (int slot = 0; slot < 3; ++slot)
        if (mixer->outputName(slot) != devices[slot] || mixer->outputIcon(slot) != next[slot])
            qFatal("Output identity or icon mismatch after Apply");
    if (!matches(eq, 2)) qFatal("A2 EQ group did not refresh");
    for (auto frame : mixer->findChildren<QFrame *>("strip")) {
        auto header = static_cast<ChannelStrip *>(frame)->header;
        int slot = QStringList{"A0", "A1", "A2"}.indexOf(header->text());
        if (slot < 0) continue;
        auto expected = QIcon(ChannelIcons::busIcon(next[slot], mixerTheme().accent));
        if (header->icon().pixmap(24).toImage() != expected.pixmap(24).toImage() ||
            !matches(frame->findChild<QPushButton *>("mute"), slot))
            qFatal("Output strip icon did not refresh");
    }
    for (auto button : mixer->findChildren<QPushButton *>("route"))
        if (!matches(button, button->property("output").toInt()))
            qFatal("Mixer send icon did not refresh");
    for (auto button : bar->findChildren<QPushButton *>())
        if (button->accessibleName().startsWith("Crossfade A") &&
            !matches(button, button->accessibleName().right(1).toInt()))
            qFatal("Crossfader output icon did not refresh");

    // Start a fresh mixer against the saved settings, with a helper reporting the reverse order.
    QTemporaryDir fixture;
    const auto executable = fixture.filePath("check-icons");
    QFile helper(fixture.filePath("audio-matrix-helper"));
    if (!fixture.isValid() || !QFile::copy(QCoreApplication::applicationFilePath(), executable) ||
        !helper.open(QIODevice::WriteOnly))
        qFatal("Could not create output swap fixture");
    helper.write("#!/bin/sh\n[ \"$1\" = outputs ] || exit 1\nprintf '%s' \"$TEST_OUTPUTS\"\n");
    helper.close();
    helper.setPermissions(QFile::ReadOwner | QFile::ExeOwner);
    auto env = QProcessEnvironment::systemEnvironment();
    const QJsonObject swapped{{"selected", QJsonArray{devices[1], devices[0]}}};
    env.insert("TEST_OUTPUTS", QString::fromUtf8(QJsonDocument(swapped).toJson(QJsonDocument::Compact)));
    QProcess child;
    child.setProcessEnvironment(env);
    child.start(executable, {"--check-swapped-icons"});
    if (!child.waitForFinished(5000) || child.exitStatus() != QProcess::NormalExit || child.exitCode())
        qFatal("Output icons did not follow the device on restart: %s", child.readAllStandardError().constData());
}

int main(int argc, char **argv) {
    if (argc == 2 && QByteArray(argv[1]) == "--check-swapped-icons" &&
        qEnvironmentVariableIsSet("TEST_OUTPUTS")) {
        QApplication app(argc, argv);
        FilterSettings settings;
        QTabWidget tabs;
        MixerWidget mixer(&tabs, settings);
        checkSpectrumMode(&mixer, true);
        mixer.session()->setDisplayRefreshRate(75);
        if (mixer.session()->meterTargetHz() != 75 || !mixer.session()->meterPerformance().extraBass())
            qFatal("Restart lost the automatic High preset");
        const bool swapped = mixer.outputIcon(0) == "Headphones" && mixer.outputIcon(1) == "Speakers" &&
                             mixer.outputIcon(2) == "Broadcast" && mixer.isSpeaker(0) && !mixer.isSpeaker(1);
        return swapped ? 0 : 1;
    }
    QTemporaryDir dir;
    if (!dir.isValid())
        return 1;
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
    qputenv("DBUS_SESSION_BUS_ADDRESS","unix:path=/nonexistent/audio-matrix-test");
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
    QSettings("LocalAudio", "Display").setValue("meterRefreshHz", 144);
    FilterSettings settings;
    QTabWidget tabs;
    auto mixer = new MixerWidget(&tabs, settings);
    tabs.addTab(mixer, "Mixer");
    auto bar = mixer->createCrossfader(settings);
    tabs.setCornerWidget(bar);
    Controls::instance().start(&tabs);
    tabs.show();
    QTest::qWait(30);
    checkBatterySpacing(tabs, bar);
    auto slider = bar->findChild<QSlider *>();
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
    bar->showControls(false);
    if (!slider->isHidden() || slider->value() != -50 ||
        !Controls::instance().dispatch("crossfade.a1"))
        qFatal("Hiding ChatMix lost the live balance or disabled the output shortcut");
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
    if (!Controls::instance().dispatch("crossfade.right")) qFatal("Hidden channel shortcut failed");
    bar->showControls(true);
    if (!barButton(bar, "Crossfade A1")->isChecked() || slider->value() != -50 ||
        !barButton(bar, "Right channel: Media")->isVisible())
        qFatal("Restoring ChatMix lost an active control");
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
    checkRoutingWindow(tabs, mixer);
    checkRestartPrompt(mixer);
    checkPreferences(mixer);
    checkMeterPerformance(mixer);
    auto *visualizer = new QWidget;
    auto *nodes = new QWidget;
    tabs.addTab(visualizer, "Visualizer");
    tabs.addTab(nodes, "Nodes");
    mixer->trackMeterVisibility(nodes, visualizer);
    QSignalSpy ticks(mixer->session(), &AudioSession::metersUpdated);
    auto expectMeterClock = [&](bool enabled) {
        QCoreApplication::processEvents();
        ticks.clear();
        if (enabled) {
            if (!ticks.wait(400)) qFatal("No meter clock on a visible meter page");
        } else if (ticks.wait(100)) {
            qFatal("Hidden meter clock kept running");
        }
    };
    tabs.setCurrentWidget(visualizer);
    expectMeterClock(false);
    tabs.setCurrentWidget(nodes);
    expectMeterClock(true);
    tabs.setCurrentIndex(1);
    expectMeterClock(true); // An EQ editor uses the shared clock.
    checkSpectrumMode(mixer, true);
    tabs.setCurrentWidget(mixer);
    checkSpectrumMode(mixer, true);
    tabs.showMinimized();
    QCoreApplication::processEvents();
    expectMeterClock(false);
    checkSpectrumMode(mixer, true);
    tabs.showNormal();
    QCoreApplication::processEvents();
    expectMeterClock(true);
    tabs.hide();
    expectMeterClock(false);
    tabs.show();
    expectMeterClock(true);
    checkSpectrumMode(mixer, true);
    checkOutputIcons(mixer, settings, bar);

    auto layout = MatrixLayout::load();
    auto extra = layout.newBus();
    extra.name = "Browser";
    extra.icon = "Browser";
    extra.color = "#3399ff";
    layout.buses.insert(2, extra);
    layout.a1 = false;
    auto reload = [&] {
        if (!MatrixLayout::save(layout)) qFatal("Could not write test layout");
        mixer->reloadLayout();
        tabs.setCornerWidget(nullptr);
        delete bar;
        bar = mixer->createCrossfader(settings);
        tabs.setCornerWidget(bar);
        QTest::qWait(30);
    };
    // Settings stays open across a live layout edit, including changes to the A1 row.
    QSignalSpy editChannels(mixer, &MixerWidget::editChannelsRequested);
    QTimer::singleShot(0, mixer, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) qFatal("Missing Settings dialog");
        for (auto button : dialog->findChildren<QPushButton *>())
            if (button->property("controlId") == "layout") button->click();
        if (editChannels.size() != 1 || editChannels.takeFirst().at(0).value<QWidget *>() != dialog)
            qFatal("Settings should open Channels and outputs as a child dialog");
        auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        if (fields.size() != 2 || !fields[1]->isVisible()) qFatal("Missing output fields");
        fields[0]->setText("Main");
        reload();
        if (fields[0]->text() != "Main" || fields[1]->isVisible())
            qFatal("Disabling A1 should hide its field and preserve edits to A0");
        dialog->reject();
    });
    mixer->preferences();
    if (!Controls::instance().dispatch("layout") || editChannels.size() != 1)
        qFatal("Closing Settings or reloading a layout lost the Channels shortcut");
    if (mixer->findChildren<QPushButton *>("route").size() != 10 ||
        mixer->sendEnabled(2, 2) || !mixer->sendEnabled(3, 2) || mixer->outputName(2) != "bus_stream")
        qFatal("Live edit changed an unrelated route or shared a new channel");
    auto &controls = Controls::instance();
    const auto action = "bus." + extra.id + ".gain.down";
    auto exercise = [&](const QString &title) {
        QSlider *fader = nullptr;
        for (auto *slider : mixer->findChildren<QSlider *>())
            if (slider->accessibleName() == title + " gain") fader = slider;
        if (!fader) qFatal("Missing custom channel fader");
        fader->setEnabled(true);
        const int original = fader->value();
        if (!controls.dispatch(action) || fader->value() != original - 10)
            qFatal("Fader shortcut failed after live layout change");
    };
    exercise("Browser");
    layout.buses.swapItemsAt(2, 4);
    layout.buses[4].name = "Music";
    layout.a2 = false;
    reload();
    exercise("Music");
    if (mixer->findChildren<QPushButton *>("route").size() != 5 ||
        controls.dispatch("output.a2.mute") || controls.dispatch("crossfade.a1"))
        qFatal("Disabled outputs retained controls");
    layout.buses.removeAt(4);
    layout.a1 = layout.a2 = true;
    reload();
    if (mixer->outputIcon(1) != "Headphones" || mixer->outputIcon(2) != "Broadcast")
        qFatal("Re-enabling outputs lost their icons");
    if (controls.dispatch(action) || mixer->findChildren<QPushButton *>("route").size() != 12)
        qFatal("Deleted action persisted or restored layout is incomplete");

    tabs.resize(720, 680);
    QCoreApplication::processEvents();
    if (!mixer->findChildren<QScrollBar *>().isEmpty() || controls.dispatch("mixer.next-page"))
        qFatal("The standard mixer should fit without scrolling or paging");
    auto visibleStrips = [&] {
        QCoreApplication::processEvents();
        checkSpectrumMode(mixer, true);
        QStringList names;
        for (auto *frame : mixer->findChildren<QFrame *>("strip")) {
            auto *strip = static_cast<ChannelStrip *>(frame);
            if (!strip->isVisible()) continue;
            if (!mixer->rect().contains(QRect(strip->mapTo(mixer, QPoint()), strip->size())))
                qFatal("A visible channel is clipped");
            if (strip->header->toolTip().isEmpty()) qFatal("A channel lost its tooltip");
            names << strip->header->text();
        }
        return names;
    };
    const auto normal = visibleStrips();
    if (normal.size() != 8) qFatal("Missing a default mixer strip");
    // Distribute an uneven number of pixels across the bank on both sides of compact mode.
    for (int width : {1150, 1058, 1048, 1340, 720}) {
        tabs.resize(width, 680);
        if (visibleStrips() != normal) qFatal("Resizing hid a default strip");
        const auto panel = static_cast<ChannelStrip *>(mixer->findChild<QFrame *>("strip"))->controlsRect();
        for (auto *frame : mixer->findChildren<QFrame *>("strip")) {
            const auto rect = static_cast<ChannelStrip *>(frame)->controlsRect();
            if (rect.y() != panel.y() || rect.size() != panel.size())
                qFatal("Uneven strip widths misaligned the mixer buttons");
        }
        for (auto *send : mixer->findChildren<QPushButton *>("route"))
            if (send->width() != send->height()) qFatal("A send button stretched at width %d", width);
    }
    for (int n = 1; n <= 5; ++n) {
        auto bus = layout.newBus();
        bus.name = QString("Channel %1").arg(n);
        layout.buses.append(bus);
    }
    reload();
    if (visibleStrips() != normal || !controls.dispatch("mixer.next-page"))
        qFatal("Could not open the next group of playback channels");
    const auto second = visibleStrips();
    if (mixer->session()->spectrumEnabled(1) || !mixer->session()->spectrumEnabled(5))
        qFatal("Paging kept a hidden spectrum or skipped a newly visible one");
    for (const auto *title : {"Mic", "A0", "A1", "A2", "Channel 1", "Channel 4"})
        if (!second.contains(title)) qFatal("Missing pinned or paged channel");
    if (!controls.dispatch("mixer.next-page") || !visibleStrips().contains("Channel 5") ||
        controls.dispatch("mixer.next-page"))
        qFatal("Last playback channel is unreachable");
    if (!controls.dispatch("next-channel") || !visibleStrips().contains("Chat"))
        qFatal("Keyboard selection did not reveal the target strip");
    tabs.resize(1400, 700);
    if (visibleStrips().size() != 13 || controls.dispatch("mixer.next-page"))
        qFatal("Enlarging the window should restore all mixer channels");
    for (int n = 0; n < 4; ++n) controls.dispatch("next-channel");
    tabs.resize(720, 680);
    if (!visibleStrips().contains("Channel 2")) qFatal("Resizing hid the selected channel");
    // Use the same borderless pane as the panel, so the tab width is the strip row width.
    tabs.setStyleSheet("QTabWidget::pane{border:none}");
    const auto allBuses = layout.buses;
    for (bool a1 : {false, true}) for (bool a2 : {false, true}) {
        layout.a1 = a1;
        layout.a2 = a2;
        const int pinned = 2 + a1 + a2;
        for (int count : {2, 3, 4, 6}) {
            layout.buses = allBuses.mid(0, count);
            reload();
            const int minimum = 5 + 84 * (pinned + std::min(4, count));
            if (mixer->minimumWidth() != minimum)
                qFatal("Wrong floor for %d channels with A1=%d, A2=%d", count, a1, a2);
            tabs.resize(minimum, 680);
            const auto names = visibleStrips();
            if (mixer->width() != minimum) qFatal("Could not reach the strip row minimum");
            if (names.size() != pinned + std::min(4, count) || !names.contains("Mic") ||
                !names.contains("A0") || names.contains("A1") != a1 || names.contains("A2") != a2)
                qFatal("Wrong channels at minimum width");
            if (controls.dispatch("mixer.next-page") != (count > 4))
                qFatal("Paging must start with the fifth channel");
            if (count <= 4) continue;
            const auto last = visibleStrips();
            const QStringList expected{allBuses[2].name, allBuses[3].name, "Channel 1", "Channel 2"};
            if (last.mid(1, 4) != expected || controls.dispatch("mixer.next-page"))
                qFatal("The last page should overlap to stay full");
            tabs.resize(minimum + 83, 680);
            if (visibleStrips() != last) qFatal("Changed pages before the fifth strip fit");
            tabs.resize(minimum + 84, 680);
            if (visibleStrips().size() != pinned + 5) qFatal("Should fit five playback channels");
            tabs.resize(minimum + 168, 680);
            if (visibleStrips().size() != pinned + 6 || controls.dispatch("mixer.next-page") ||
                controls.dispatch("mixer.previous-page"))
                qFatal("Pager should disappear when all channels fit");
        }
    }
    QTimer::singleShot(0, mixer, [] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        dialog->findChild<QCheckBox *>("mixerSpectrum")->click();
        dialog->accept();
    });
    mixer->preferences();
    checkSpectrumMode(mixer, false);
}
