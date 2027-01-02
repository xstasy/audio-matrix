#include "visual_server.h"
#include "mixer_theme.h"
#include "update_settings.h"
#include "update_install.h"
#include "channel_icons.h"
#include "mixer_tabs.h"
#include "equalizer.h"
#include "filter_pages.h"
#include "filter_settings.h"
#include "mixer_widget.h"
#include "mic_tray.h"
#include "nodes_page.h"
#include "layout_editor.h"
#include "controls.h"
#include "meters.h"
#include "routing_page.h"
#include "participant_page.h"
#include "participant_status.h"
#include "visualizer.h"
#include "visual_canvas.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QScreen>
#include <QWindow>
#include <QtWidgets>

#ifdef MATRIX_HDR
void enableHdrLights(QWidget *);
#endif

static int runPanel(QApplication &app, const QString &socket, const QString &action, bool starting,
                    std::unique_ptr<Updates::Installation> &restart);

int main(int argc, char **argv) {

    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--restore") {
        QCoreApplication app(argc, argv);
        FilterSettings settings;
        eq::restore(settings);
        settings.restore();
        return 0;
    }
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setDesktopFileName(QStringLiteral("audio-matrix"));
    if (argc > 2 && QString::fromLocal8Bit(argv[1]) == "--setup-error") {
        QMessageBox::critical(nullptr, "Audio Matrix setup", QString::fromLocal8Bit(argv[2]));
        return 1;
    }
    const QString socket =
        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/audio-matrix-panel";
    const auto args = app.arguments();
    const bool starting = args.contains("--background");
    const bool quitting = args.contains("--quit");
    const auto action = args.value(1) == "--action" ? args.value(2) : QString{};
    QLockFile lock(socket + ".lock");
    if (!lock.tryLock(100)) {
        QLocalSocket client;
        client.connectToServer(socket);
        if (!client.waitForConnected(1000)) return 1;
        client.write((quitting ? QByteArray("quit") : !action.isEmpty() ? "action " + action.toUtf8()
                      : starting ? QByteArray("background") : QByteArray("show")) + '\n');
        client.waitForBytesWritten(1000);
        return 0;
    }
    if (quitting) return 0;
    std::unique_ptr<Updates::Installation> restart;
    const int result = runPanel(app, socket, action, starting, restart);
    if (restart) return Updates::install(*restart, lock) ? 0 : 1;
    return result;
}

static int runPanel(QApplication &app, const QString &socket, const QString &action, bool starting,
                    std::unique_ptr<Updates::Installation> &restart) {
    FilterSettings settings;
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(socket);
    server.listen(socket);
    Viz::Canvas::configureGraphics();
    QWidget w;
    QObject::connect(&server, &QLocalServer::newConnection, &w, [&] {
        while (auto client = server.nextPendingConnection()) {
            client->setReadBufferSize(512);
            auto receive = [client, &w] {
                if (!client->canReadLine()) return;
                const auto request = client->readLine().trimmed();
                // A modal action can outlive the sender and the socket timeout.
                // Finish reading before entering any nested dialog event loop.
                QObject::disconnect(client, &QLocalSocket::readyRead, client, nullptr);
                client->deleteLater();
                QMetaObject::invokeMethod(&w, [request, &w] {
                    if (request == "quit") qApp->quit();
                    else if (request.startsWith("action "))
                        Controls::instance().dispatch(QString::fromUtf8(request.mid(7)));
                    else if (request == "show") {
                        w.showNormal();
                        w.raise();
                        w.activateWindow();
                    }
                }, Qt::QueuedConnection);
            };
            QObject::connect(client, &QLocalSocket::readyRead, client, receive);
            QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
            QTimer::singleShot(3000, client, &QObject::deleteLater);
            receive();
        }
    });
    w.setWindowTitle("Audio Matrix");
    w.resize(1340, 820);
    auto applyTheme = [&] {
        const auto &theme = mixerTheme();
        const auto &colors = theme.window;
        auto style = QStringLiteral(R"(
 QWidget{background:%1;color:#f1f1f6;font:10pt "Noto Sans";selection-background-color:%4;selection-color:white}
 QGroupBox{border:none;border-top:1px solid #393940;border-radius:0px;margin-top:13px;padding:12px}
 QGroupBox::title{subcontrol-origin:margin;left:12px;color:%7}
 QTabWidget::pane{border:none}
 QPushButton,QComboBox{background:%2;padding:6px 10px;border-radius:6px;margin:2px}
 QPushButton:hover{background:%6}
 QPushButton:disabled,QComboBox:disabled,QAbstractSpinBox:disabled,QCheckBox:disabled{color:#888995}
 QPushButton:checked{background:%4;border:1px solid %3}
 QLineEdit,QAbstractSpinBox{background:%5;border:1px solid #44454e;padding:5px;border-radius:4px}
 QLineEdit:focus,QAbstractSpinBox:focus{border-color:%3}
 QSlider::groove:horizontal{height:5px;background:#393a43;border-radius:2px}
 QSlider::sub-page:horizontal{background:%3;border-radius:2px}
 QSlider::handle:horizontal{background:white;width:14px;margin:-5px 0;border-radius:7px}
 QSlider::groove:vertical{width:5px;background:#41424b;border-radius:2px}
 QSlider::add-page:vertical{background:%3;border-radius:2px}
 QSlider::handle:vertical{background:white;height:14px;margin:0 -5px;border-radius:7px}
 QCheckBox::indicator{width:18px;height:18px;border-radius:5px;background:#454650}
 QCheckBox::indicator:checked{background:%3;border:2px solid %7;width:14px;height:14px}
 )").arg(colors.background.name(), colors.control.name(), colors.slider.name(), colors.checked.name(),
         colors.field.name(), colors.hover.name(), colors.slider.lighter(125).name());
        if (theme.highContrast)
            style += QStringLiteral(R"(
 QWidget {color:#f5f5f5;selection-background-color:#555;selection-color:white}
 QPushButton,QComboBox,QLineEdit,QSpinBox,QDoubleSpinBox {border:1px solid #646464}
 QPushButton:hover,QComboBox:hover {background:#292929}
 QPushButton:checked {background:#303030;border:1px solid #909090}
 QPushButton:focus,QComboBox:focus,QLineEdit:focus,QSpinBox:focus,QDoubleSpinBox:focus {border:1px solid #b0b0b0}
 QComboBox QAbstractItemView {background:#101010;color:#f5f5f5;selection-background-color:#555}
 QSlider::handle:horizontal,QSlider::handle:vertical {background:#a7a7a7}
 QCheckBox::indicator {background:#080808;border:1px solid #707070}
 QCheckBox::indicator:checked {background:#909090;border:1px solid #b0b0b0}
)");
        w.setStyleSheet(style);
    };
    auto outer = new QVBoxLayout(&w);
    outer->setContentsMargins(0, 2, 0, 0);
    auto tabs = new MatrixTabs;
    outer->addWidget(tabs);
    eq::restore(settings);
    auto *mixer = new MixerWidget(tabs, settings);
    QObject::connect(mixer->updates(), &Updates::Controller::restartRequested, &w, [&] {
        restart = mixer->updates()->takeInstallation();
        if (restart) app.quit();
    });
    VisualServer effects(*mixer->session());
    MicTray tray;
    app.setWindowIcon(tray.icon());
    auto syncTray = [mixer,&tray] {
        const auto &mic = mixer->session()->endpoint(AudioSession::microphone);
        tray.updateStatus(mic.id == AudioSession::noDevice ? std::nullopt
                                                          : std::optional<bool>(mic.muted || mixer->mutedOnHeadset()),
                          mixer->mutedOnHeadset());
    };
    QObject::connect(mixer, &MixerWidget::micStatusChanged, &tray, syncTray);
    syncTray();
    QObject::connect(&tray, &QSystemTrayIcon::activated, &w, [&](QSystemTrayIcon::ActivationReason reason) {
        if (reason != QSystemTrayIcon::Trigger) return;
        tabs->setCurrentWidget(mixer);
        w.showNormal();
        w.raise();
        w.activateWindow();
    });
    tray.show();
    applyTheme();
    auto addNavigation = [tabs](QWidget *page, const QString &name) {
        const int index = tabs->addTab(page, QString{});
        tabs->setTabToolTip(index, name);
        tabs->tabBar()->setAccessibleTabName(index, name);
        return index;
    };
    const int mixerIndex = addNavigation(mixer, "Mixer");
    auto *voices = participantPage({}, mixer->session());
    auto *nodes = new Nodes::Page(mixer, voices);
    const int nodesIndex = addNavigation(nodes, "Nodes");
    auto routing = new RoutingPage(mixer);
    auto visualizer = new Viz::Page(mixer->session());
    const int visualizerIndex = addNavigation(visualizer, "Visualizer");
    const int participantIndex = addNavigation(voices, "Fluxer voices");
    QObject::connect(nodes, &Nodes::Page::showVoices, tabs, [tabs, participantIndex] {
        tabs->setNavigationVisible(participantIndex, true);
        tabs->setCurrentIndex(participantIndex);
    });
    auto syncVisualInputs = [mixer, visualizer] {
        QList<Viz::Source> sources{{"voice_out", "Voice Mic", AudioSession::microphone, {}}};
        const auto &layout = mixer->layoutConfig();
        for (int i = 0; i < layout.buses.size(); ++i) {
            const auto &bus = layout.buses[i];
            Viz::Source source{bus.endpoint(), bus.name, i + 1, {}};
            for (int slot = 0; slot < 3; ++slot)
                if (layout.enabled(slot) && mixer->sendEnabled(i, slot))
                    source.sends.append("A" + QString::number(slot));
            sources.append(source);
        }
        for (int slot = 0; slot < 3; ++slot)
            if (layout.enabled(slot))
                sources.append(
                    {"A" + QString::number(slot), mixer->outputCaption(slot), mixer->outputBase() + slot, {}});
        visualizer->setSources(sources);
    };
    syncVisualInputs();
    QObject::connect(mixer, &MixerWidget::routingChanged, visualizer, syncVisualInputs);
    QObject::connect(mixer, &MixerWidget::layoutChanged, visualizer, syncVisualInputs);
    QObject::connect(&app,&QCoreApplication::aboutToQuit,routing,&RoutingPage::releaseStreams);
    auto meterWindow = new QDialog(&w, Qt::Window);
    meterWindow->setWindowTitle("Meters · Audio Matrix");
    meterWindow->resize(QSize(1180, 760).boundedTo(w.screen()->availableSize() * 0.9));
    auto meters = new MatrixMeters::Page(meterWindow);
    auto meterLayout = new QVBoxLayout(meterWindow);
    meterLayout->setContentsMargins(0, 0, 0, 0);
    meterLayout->addWidget(meters);
    auto syncMeters = [mixer,meters] {
        for (int i = 0; i < 3; ++i)
            meters->setOutput(i, mixer->outputName(i), mixer->isReserved(i));
    };
    syncMeters();
    QObject::connect(mixer,&MixerWidget::routingChanged,meters,syncMeters);
    const int firstFilter = tabs->count();
    addFilterPages(tabs, mixer, settings);
    auto controls = new QWidget;
    auto row = new QHBoxLayout(controls);
    // Match the tab bar height so the corner buttons share its center line.
    row->setContentsMargins(0, 4, 0, 4);
    auto crossfade = mixer->createCrossfader(settings);
    row->addWidget(crossfade);
    auto toolbar = new QHBoxLayout;
    row->addLayout(toolbar);
    auto cornerButton = [toolbar](const QString &name) {
        auto button = new QPushButton;
        button->setAccessibleName(name);
        button->setToolTip(name);
        button->setIconSize(NavigationIcons::size);
        button->setFixedSize(36, 36);
        button->setStyleSheet("padding:0");
        toolbar->addWidget(button);
        return button;
    };
    auto *updateButton = cornerButton("Update available");
    Updates::bindUpdateButton(updateButton, *mixer->updates());
    auto meterButton = cornerButton("Meters");
    meterButton->setCheckable(true);
    QObject::connect(meterButton, &QPushButton::clicked, meterWindow, [meterWindow, meterButton](bool show) {
        if (QApplication::activeModalWidget()) {
            meterButton->setChecked(meterWindow->isVisible());
            return;
        }
        if (show) {
            meterWindow->show();
            meterWindow->raise();
            meterWindow->activateWindow();
        } else {
            meterWindow->close();
        }
    });
    QObject::connect(meterWindow, &QDialog::finished, meterButton, [meterButton]{ meterButton->setChecked(false); });
    auto gear = cornerButton("Settings");
    // Routing owns the live stream filters even when its window is closed.
    mixer->setRoutingWindow(routing, gear);
    QObject::connect(routing, &RoutingPage::pendingChanged, mixer, &MixerWidget::setRoutingPending);
    auto more = cornerButton("All playback channels");
    more->setText("•••");
    toolbar->removeWidget(more);
    row->insertWidget(0, more);
    tabs->setCornerWidget(controls);
    tabs->setCrossfader(crossfade);
    tabs->setChannelMenu(more, firstFilter);
    auto syncParticipantTab = [tabs, participantIndex] {
        tabs->setNavigationVisible(participantIndex, ParticipantStatus::clientAvailable());
    };
    syncParticipantTab();
    QTimer participantDetection;
    QObject::connect(&participantDetection, &QTimer::timeout, tabs, syncParticipantTab);
    participantDetection.start(1500);
    auto fitControls = [tabs, controls, row, toolbar, mixer] {
        // The corner buttons each contribute a 2 px margin to the visible gap.
        const auto spacing = mixer->toolbarSpacing();
        row->setSpacing(spacing.gap - 2);
        toolbar->setSpacing(spacing.gap - 4);
        controls->layout()->activate();
        controls->updateGeometry();
        tabs->fitChannels();
    };
    fitControls();
    QObject::connect(mixer, &MixerWidget::batteryLayoutChanged, tabs, fitControls, Qt::QueuedConnection);
    QObject::connect(mixer->updates(), &Updates::Controller::changed, tabs, fitControls, Qt::QueuedConnection);
    auto refreshIcons = [&] {
        auto navigation = [tabs](int index, NavigationIcons::Icon id) {
            QIcon icon(NavigationIcons::draw(id, mixerTheme().icon));
            icon.addPixmap(NavigationIcons::draw(id, mixerTheme().accent), QIcon::Selected);
            tabs->setTabIcon(index, icon);
        };
        navigation(mixerIndex, NavigationIcons::Mixer);
        navigation(nodesIndex, NavigationIcons::Nodes);
        navigation(visualizerIndex, NavigationIcons::Visualizer);
        navigation(participantIndex, NavigationIcons::Participants);
        visualizer->refreshTheme();
        meterButton->setIcon(NavigationIcons::draw(NavigationIcons::Meters, mixerTheme().icon));
        gear->setIcon(NavigationIcons::draw(NavigationIcons::Settings, mixerTheme().icon));
        int index = firstFilter;
        for (const auto &bus : mixer->layoutConfig().buses)
            tabs->setTabIcon(index++, ChannelIcons::busIcon(bus));
        tabs->setTabIcon(index, ChannelIcons::stripIcon(0));
    };
    refreshIcons();
    QObject::connect(mixer, &MixerWidget::editChannelsRequested, &w, [&](QWidget *parent) {
        editLayout(*mixer, settings, parent);
    });
    const auto settingsDialog = [&](bool updates) {
        if (QApplication::activeModalWidget()) return;
        mixer->preferences(updates);
        applyTheme();
        refreshIcons();
    };
    QObject::connect(gear, &QPushButton::clicked, &w, [&] { settingsDialog(false); });
    QObject::connect(updateButton, &QPushButton::clicked, &w, [&] { settingsDialog(true); });
    auto bindCorner = [&] {
        mixer->registerButton(more, "channels-menu", "All playback channels");
        mixer->registerButton(meterButton, "meters", "Meters");
        mixer->registerButton(gear, "settings", "Settings");
    };
    bindCorner();
    QObject::connect(mixer, &MixerWidget::layoutChanged, &w, [&](const QString &removed, const QString &replacement) {
        const auto selected = tabs->currentWidget()->property("channelId").toString();
        if (!selected.isEmpty()) tabs->setCurrentWidget(mixer);
        while (tabs->count() > firstFilter) {
            auto page = tabs->widget(firstFilter);
            tabs->removeTab(firstFilter);
            delete page;
        }
        delete crossfade;
        crossfade = mixer->createCrossfader(settings);
        row->insertWidget(1, crossfade);
        tabs->setCrossfader(crossfade);
        // QTabWidget asks for its corner's size as the EQ tabs are added.
        // Include the replacement crossfader in the very first size hint.
        crossfade->show();
        row->activate();
        controls->updateGeometry();
        bindCorner();
        eq::restore(settings);
        addFilterPages(tabs, mixer, settings);
        for (int i = firstFilter; i < tabs->count(); ++i)
            if (tabs->widget(i)->property("channelId").toString() == selected) tabs->setCurrentIndex(i);
        tabs->fitChannels();
        routing->refreshLayout(removed, replacement);
        meters->refreshLayout();
        syncMeters();
    });
    QObject::connect(&app,&QGuiApplication::lastWindowClosed,mixer,[mixer]{
        mixer->session()->setMeterView(AudioSession::MeterView::Hidden);
    });
    Controls::instance().start(&w);
    if (!action.isEmpty())
        QTimer::singleShot(350,mixer,[action]{ Controls::instance().dispatch(action); });
    if (!starting && action.isEmpty()) w.show();
    else w.winId(); // Establish the screen and HDR context without taking focus.
    if (auto *handle = w.windowHandle()) {
        auto *session = mixer->session();
        mixer->trackMeterVisibility(nodes, visualizer);
        mixer->setWindowVisible(handle->isVisible());
        QObject::connect(handle, &QWindow::visibleChanged, mixer, &MixerWidget::setWindowVisible);
        auto trackScreen = [session, refreshChanged = QMetaObject::Connection{}](QScreen *screen) mutable {
            QObject::disconnect(refreshChanged);
            session->setDisplayRefreshRate(screen ? screen->refreshRate() : 0.);
            if (screen)
                refreshChanged = QObject::connect(screen, &QScreen::refreshRateChanged,
                                                  session, &AudioSession::setDisplayRefreshRate);
        };
        trackScreen(handle->screen());
        QObject::connect(handle, &QWindow::screenChanged, session, std::move(trackScreen));
    }
#ifdef MATRIX_HDR
    enableHdrLights(mixer);
#endif
    const auto args = app.arguments();
    if (args.value(1) == "--after-update" && !args.value(2).isEmpty()) {
        QTimer::singleShot(500, &w, [&] {
            const auto &build = mixer->updates()->build;
            if (Updates::confirmStartup(args.at(2), build.version) && !build.local() &&
                !args.contains("--defer-audio-restart") && !Updates::imageIdentity().isEmpty())
                Updates::activateUpdatedAudio(&w);
        });
    }
    return app.exec();
}
