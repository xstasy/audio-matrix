#include "headset_monitor.h"

#include <QCoreApplication>
#include <QDebug>
#include <QJsonDocument>
#include <QProcess>
#include <QSet>

HeadsetRoutes HeadsetRoutes::resolve(const QMap<QString, int> &hardware, const QString &a0, const QString &a1) {
    HeadsetRoutes next;
    next.output = {hardware.value(a0, -1), hardware.value(a1, -1)};
    for (auto it = hardware.cbegin(); it != hardware.cend(); ++it) {
        if (!it.key().startsWith("alsa_input.")) continue;
        if (next.input >= 0) {
            next.inputName.clear();
            next.input = -1;
            break;
        }
        next.input = it.value();
        next.inputName = it.key();
    }
    return next;
}

HeadsetMonitor::HeadsetMonitor() {
    connect(&timer, &QTimer::timeout, this, &HeadsetMonitor::reconcile);
    timer.setInterval(1000);
}

HeadsetMonitor::~HeadsetMonitor() {
    for (auto &reader : readers) {
        auto process = reader.process;
        if (!process) continue;
        process->disconnect(this);
        process->closeWriteChannel();
        if (!process->waitForFinished(250)) {
            process->kill();
            process->waitForFinished(250);
        }
    }
}

void HeadsetMonitor::select(const HeadsetRoutes &next) {
    const bool micChanged = routes.input != next.input || routes.inputName != next.inputName;
    if (micChanged) {
        stop(routes.input);
        clearSwitch();
    }
    const bool moved = routes.output != next.output;
    routes = next;
    reconcile();
    if (moved) emit batteryChanged();
}

void HeadsetMonitor::setWindowVisible(bool shown) {
    if (shown == visible) return;
    visible = shown;
    reconcile();
    emit batteryChanged();
}

QJsonObject HeadsetMonitor::battery(int slot) const {
    return visible ? readers.value(routes.output.at(slot)).status : QJsonObject{};
}

void HeadsetMonitor::clearSwitch() {
    if (!mic.position) return;
    mic.update({});
    qInfo("mic-recovery event=headset hardware_mute=unknown");
    emit switchLost();
}

void HeadsetMonitor::stop(int card) {
    auto reader = readers.take(card);
    if (auto process = reader.process) {
        process->disconnect(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        process->kill();
        if (process->state() == QProcess::NotRunning) process->deleteLater();
    }
    if (reader.microphone) clearSwitch();
    if (!reader.status.isEmpty()) emit batteryChanged();
}

void HeadsetMonitor::reconcile() {
    QSet<int> wanted{routes.input};
    if (visible)
        for (int card : routes.output) wanted.insert(card);
    wanted.remove(-1);
    for (int card : readers.keys()) {
        const auto &reader = readers[card];
        if (!wanted.contains(card) || reader.microphone != (routes.input == card) ||
            (reader.process && reader.activity.elapsed() > 3500))
            stop(card);
    }
    for (int card : wanted) {
        auto &reader = readers[card];
        reader.microphone = routes.input == card;
        const bool show = visible && (card == routes.output[0] || card == routes.output[1]);
        if (show != reader.visible) {
            reader.visible = show;
            reader.status = {};
            if (reader.process) reader.process->write(show ? "1" : "0", 1);
        }
        if (reader.unsupported || reader.process || (reader.activity.isValid() && reader.activity.elapsed() < 5000)) continue;
        reader.activity.start();
        launch(card, reader);
    }
    if (wanted.isEmpty()) timer.stop();
    else if (!timer.isActive()) timer.start();
}

void HeadsetMonitor::launch(int card, Reader &reader) {
    auto *process = reader.process = new QProcess(this);
    process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, card, process] {
        while (process->canReadLine()) {
            const auto data = QJsonDocument::fromJson(process->readLine()).object();
            if (readers.value(card).process != process) return;
            QElapsedTimer now;
            now.start();
            const auto age = now.msecsSinceReference() - data["observed"].toInteger();
            if (age < 0 || age > 2500) {
                receive(card, {});
                continue;
            }
            auto state = data;
            state.remove("observed");
            receive(card, state);
        }
    });
    auto lost = [this, card, process](int code) {
        if (readers.value(card).process != process) return;
        readers[card].process = nullptr;
        readers[card].unsupported = code == 77;
        readers[card].activity.start();
        process->deleteLater();
        receive(card, {});
    };
    connect(process, &QProcess::finished, this, lost);
    connect(process, &QProcess::errorOccurred, this, [lost](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) lost(-1);
    });
    process->start(QCoreApplication::applicationDirPath() + "/audio-matrix-helper",
                   {"headset", QString::number(card), "watch", reader.microphone ? "mic" : "output",
                    reader.visible ? "visible" : "hidden"});
}

void HeadsetMonitor::receive(int card, const QJsonObject &data) {
    auto &reader = readers[card];
    if (reader.activity.elapsed() > 3500 && reader.microphone) clearSwitch();
    reader.activity.start();
    if (reader.visible && reader.status != data) {
        reader.status = data;
        emit batteryChanged();
    }
    if (!reader.microphone) return;
    if (!data["muted"].isBool()) {
        clearSwitch();
    } else {
        const bool muted = data["muted"].toBool();
        if (mic.position != muted)
            qInfo("mic-recovery event=headset hardware_mute=%s", muted ? "yes" : "no");
        if (auto change = mic.update(muted))
            emit switchChanged(*change);
    }
}
