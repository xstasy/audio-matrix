#include "nodes_page.h"
#include "mixer_widget.h"
#include "nodes_canvas.h"
#include "nodes_visibility.h"
#include "participant_page.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>

namespace Nodes {
Page::Page(MixerWidget *mixer, ParticipantPage *voices) : View(mixer->session()), mixer(mixer) {
    connect(canvas, &Canvas::muteCaller, this, [this, voices](const QString &id, bool muted) {
        if (!voices->setCallerMuted(id, muted))
            message("Couldn’t change this caller’s mute. Check the saved voice settings.");
    });
    connect(canvas, &Canvas::openCaller, this, [this, voices](const QString &id, CallerSection section) {
        if (voices->openCaller(id, section))
            emit showVoices();
        else
            message("This caller’s settings are no longer available.");
    });
    connect(canvas, &Canvas::edit, this, &Page::edit);
    connect(canvas, &Canvas::visibilityChanged, this, &Page::rebuild);
    connect(mixer, &MixerWidget::routingChanged, this, &Page::rebuild, Qt::QueuedConnection);
    connect(&helper, &QProcess::readyReadStandardOutput, this, &Page::receive);
    connect(&helper, &QProcess::readyReadStandardError, this, [this] { helper.readAllStandardError(); });
    auto lost = [this] {
        canvas->setBusy(false);
        warning = pending ? "Connection lost during edit. Checking the live graph…"
                          : "Reconnecting to PipeWire…";
        pending = paused = false;
        graph = {};
        rebuild();
        retry.start(2500);
    };
    connect(&helper, &QProcess::finished, this, lost);
    connect(&helper, &QProcess::errorOccurred, this, [lost](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            lost();
    });
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, &Page::launch);
    clearMessage.setSingleShot(true);
    connect(&clearMessage, &QTimer::timeout, this, [this] {
        failure.clear();
        showStatus();
    });
    warning = "Reading PipeWire graph…";
}
void Page::showEvent(QShowEvent *) {
    rebuild();
    if (helper.state() == QProcess::NotRunning)
        launch();
    else
        helper.write("{\"op\":\"resume\"}\n");
}
void Page::hideEvent(QHideEvent *) {
    retry.stop();
    if (helper.state() != QProcess::NotRunning)
        helper.write("{\"op\":\"pause\"}\n");
}
void Page::launch() {
    if (helper.state() == QProcess::NotRunning && isVisible() && !window()->isMinimized())
        helper.start(QApplication::applicationDirPath() + "/audio-matrix-helper", {"nodes", "watch"});
}
Page::~Page() {
    helper.disconnect(this);
    if (helper.state() != QProcess::NotRunning) {
        helper.closeWriteChannel();
        // Let pending changes finish and the worker close its monitor.
        if (!helper.waitForFinished(pending ? 10000 : 2000)) {
            helper.terminate();
            helper.waitForFinished(1000);
        }
    }
}
void Page::message(const QString &error) {
    failure = error;
    if (!error.isEmpty())
        clearMessage.start(8000);
    showStatus();
}
void Page::receive() {
    while (helper.canReadLine()) {
        auto data = QJsonDocument::fromJson(helper.readLine()).object();
        if (data["op"] == "result") {
            pending = false;
            canvas->setBusy(false);
            if (microphoneChange)
                mixer->refreshMicrophone();
            microphoneChange = false;
            message(data["error"].toString());
        } else if (data["op"] == "paused") {
            // Keep the layout, but don't offer edits against a stale snapshot.
            paused = true;
            canvas->setBusy(true);
        } else if (data["op"] == "graph" && (paused || data != graph)) {
            if (paused) {
                paused = false;
                canvas->setBusy(pending);
            }
            graph = data;
            warning = data["warning"].toString();
            rebuild();
        }
    }
}
void Page::rebuild() {
    if (!isVisible())
        return;
    MixerState state;
    state.config = mixer->layoutConfig();
    for (int s = 0; s < 3; ++s) {
        state.devices[s] = mixer->outputName(s);
        state.labels[s] = mixer->outputLabel(s);
        if (state.labels[s].isEmpty())
            state.labels[s] = "Output";
        state.outputIcons[s] = mixer->outputIcon(s);
        for (int b = 0; b < state.config.buses.size(); ++b)
            state.enabled[b][s] = mixer->sendEnabled(b, s);
    }
    micInput.clear();
    for (auto item : graph["nodes"].toArray()) {
        auto n = item.toObject();
        if (n["node"] == "voice_in")
            micInput = n["id"].toString();
    }
    canvas->setLayoutData(arrange(graph, state, hiddenNodes()));
}
void Page::edit(Cable next, Cable old) {
    if (pending || paused)
        return;
    message({});
    if (next.type == Link::Send || old.type == Link::Send) {
        auto change = [this](const Cable &e, bool enable) {
            if (e.source.isEmpty())
                return true;
            return mixer->setSendEnabled(e.bus, e.slot, enable);
        };
        if (!change(next, true)) {
            message("Could not enable the new send. The previous route is unchanged.");
        } else if (!change(old, false)) {
            message(change(next, false) ? "Could not disable the send. The previous route is unchanged."
                                        : "Could not restore all sends. Check Mixer.");
        }
        return;
    }
    if (helper.state() != QProcess::Running) {
        message("The routing service is unavailable. Try again when it reconnects.");
        return;
    }
    const auto source = next.source.isEmpty() ? old.source : next.source;
    QJsonObject command{
        {"op", "edit"}, {"source", source}, {"old", old.target}, {"target", next.target}};
    if (helper.write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n') < 0) {
        message("Could not send the routing change.");
        return;
    }
    pending = true;
    microphoneChange = !micInput.isEmpty() && (micInput == next.target || micInput == old.target);
    canvas->setBusy(true);
}
} // namespace Nodes
