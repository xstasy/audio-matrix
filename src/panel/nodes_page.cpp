#include "nodes_page.h"
#include "mixer_widget.h"
#include "nodes_canvas.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace Nodes {
Page::Page(MixerWidget *mixer) : mixer(mixer), canvas(new Canvas(mixer->session(), this)) {
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(15, 8, 15, 7);
    toolbar->setSpacing(4);
    root->addLayout(toolbar);
    auto title = new QLabel("Routing graph");
    title->setStyleSheet("font-weight:600;font-size:15px;");
    toolbar->addWidget(title);
    toolbar->addSpacing(14);
    auto search = new QLineEdit;
    search->setPlaceholderText("Search nodes, routes or devices    Ctrl+K");
    search->setAccessibleName("Search nodes, routes or devices");
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(430);
    search->setMinimumWidth(140);
    toolbar->addWidget(search, 2);
    toolbar->addStretch();
    auto focus = new QShortcut(QKeySequence("Ctrl+K"), this);
    connect(focus, &QShortcut::activated, this, [search] {
        search->setFocus();
        search->selectAll();
    });
    connect(search, &QLineEdit::textChanged, canvas, &Canvas::search);
    connect(search, &QLineEdit::returnPressed, canvas, &Canvas::nextMatch);
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), search);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, this, [this, search] {
        search->clear();
        canvas->setFocus();
        canvas->fit();
    });
    auto button = [&](const QString &title, const QString &tip, auto action) {
        auto b = new QPushButton(title);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        connect(b, &QPushButton::clicked, this, action);
        toolbar->addWidget(b);
        return b;
    };
    button("−", "Zoom out", [this] { canvas->zoom(1 / 1.15, canvas->rect().center()); });
    auto zoom = button("100%", "Actual size", [this] { canvas->actualSize(); });
    zoom->setFixedWidth(70);
    connect(canvas, &Canvas::zoomChanged, this, [zoom](int v) { zoom->setText(QString::number(v) + "%"); });
    button("+", "Zoom in", [this] { canvas->zoom(1.15, canvas->rect().center()); });
    toolbar->addSpacing(8);
    button("Fit", "Fit all nodes (F)", [this] { canvas->fit(); });
    button("Auto arrange", "Reset node positions and fit all nodes", [this] { canvas->resetLayout(); });
    root->addWidget(canvas, 1);
    auto footer = new QHBoxLayout;
    footer->setContentsMargins(17, 1, 15, 1);
    root->addLayout(footer);
    status = new QLabel;
    status->setTextFormat(Qt::PlainText);
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    footer->addWidget(status, 1);
    disconnectButton = new QPushButton("Disconnect");
    disconnectButton->setEnabled(false);
    connect(disconnectButton, &QPushButton::clicked, canvas, &Canvas::disconnectSelection);
    footer->addWidget(disconnectButton);
    connect(canvas, &Canvas::hintChanged, this, [this](const QString &label, bool canDelete) {
        hint = label;
        disconnectButton->setEnabled(canDelete);
        showStatus();
    });
    connect(canvas, &Canvas::edit, this, &Page::edit);
    connect(mixer, &MixerWidget::routingChanged, this, &Page::rebuild, Qt::QueuedConnection);
    connect(&helper, &QProcess::readyReadStandardOutput, this, &Page::receive);
    connect(&helper, &QProcess::readyReadStandardError, this, [this] { helper.readAllStandardError(); });
    auto lost = [this] {
        canvas->setBusy(false);
        warning =
            pending ? "Connection lost during edit. Checking the live graph…" : "Reconnecting to PipeWire…";
        pending = false;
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
    launch();
}
void Page::launch() {
    if (helper.state() == QProcess::NotRunning && isVisible())
        helper.start("/usr/bin/python3",
                     {QApplication::applicationDirPath() + "/routing/patchbay.py", "watch"});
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
void Page::showStatus() {
    auto s = !failure.isEmpty() ? failure : !warning.isEmpty() ? warning : hint;
    status->setText(s);
    status->setToolTip(s.toHtmlEscaped());
    status->setStyleSheet(QString("font-size:12px;color:%1")
                              .arg(!failure.isEmpty()   ? "#ff8e8a"
                                   : !warning.isEmpty() ? "#eec480"
                                                        : "#afbcc4"));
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
        } else if (data["op"] == "graph" && data != graph) {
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
    for (int s = 0; s < 3; ++s) {
        state.devices[s] = mixer->outputName(s);
        state.labels[s] = mixer->outputLabel(s);
        if (state.labels[s].isEmpty())
            state.labels[s] = "Output";
        if (s < 2)
            state.speakers[s] = mixer->isSpeaker(s);
        for (int b = 0; b < 4; ++b)
            state.enabled[b][s] = mixer->sendEnabled(b, s);
    }
    micInput.clear();
    for (auto item : graph["nodes"].toArray()) {
        auto n = item.toObject();
        if (n["node"] == "voice_in")
            micInput = n["id"].toString();
    }
    canvas->setLayoutData(arrange(graph, state));
}
void Page::edit(Cable next, Cable old) {
    if (pending)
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
    QJsonObject command{{"op", "edit"}, {"source", source}, {"old", old.target}, {"target", next.target}};
    if (helper.write(QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n') < 0) {
        message("Could not send the routing change.");
        return;
    }
    pending = true;
    microphoneChange = !micInput.isEmpty() && (micInput == next.target || micInput == old.target);
    canvas->setBusy(true);
}
} // namespace Nodes
