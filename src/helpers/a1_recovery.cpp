#include "a1_recovery.h"
#include "common.h"
#include "devices.h"
#include "formats.h"
#include "../layout.h"

#include <QDir>
#include <QElapsedTimer>
#include <QThread>

namespace Matrix {
namespace {
const QString Sink = "alsa_output.usb-Generic_USB_Audio-00.HiFi__SPDIF__sink";
const QString Card = "alsa_card.usb-Generic_USB_Audio-00";
constexpr int SettleMs = 3000;

bool selected() {
    if (!MatrixLayout::load().a1) return false;
    const auto targets = outputTargets(readText(configPath()));
    if (targets.size() != OutputChannels.size() * 2) return false;
    for (qsizetype i = 1; i < targets.size(); i += 2)
        if (targets[i] != Sink || targets[i - 1] == Sink) return false;
    return true;
}

QJsonArray list(const QString &kind) {
    const auto data = parseJson(run("pactl", {"-f", "json", "list", kind}));
    if (!data.isArray() || data.array().isEmpty())
        throw Error("Cannot confirm PulseAudio " + kind);
    return data.array();
}

bool present() {
    for (const auto &entry : list("sinks")) {
        const auto name = entry.toObject()["name"].toString();
        if (name.isEmpty()) throw Error("Invalid PulseAudio sink");
        if (name == Sink) return true; // Includes muted and suspended devices.
    }
    return false;
}

struct Device {
    qint64 index = -1;
    QString path, profile;
};

Device onboard(const QString &root) {
    Device result;
    for (const auto &entry : list("cards")) {
        const auto card = entry.toObject();
        const auto props = card["properties"].toObject();
        if (props["alsa.components"].toString() != "USB26ce:0a08") continue;
        if (result.index >= 0 || card["name"].toString() != Card) return {};
        const auto number = props["alsa.card"].toString();
        bool ok;
        const int alsa = number.toInt(&ok);
        if (!ok || alsa < 0 || number != QString::number(alsa)) return {};
        const auto path = root + "/card" + number;
        if (readText(path + "/usbid").trimmed() != "26ce:0a08") return {};
        if (!card["profiles"].toObject()["HiFi"].toObject()["available"].toBool()) return {};
        result = {card["index"].toInteger(-1), path, card["active_profile"].toString()};
        if (result.index < 0 || result.profile.isEmpty()) return {};
    }
    return result;
}

bool idle(const QString &path) {
    // This USB device exposes four playback PCMs and two capture PCMs.
    // A partial enumeration must never count as an idle card.
    const auto pcms = QDir(path).entryList({"pcm*"}, QDir::Dirs);
    for (const auto *required : {"pcm0p", "pcm1p", "pcm2p", "pcm3p", "pcm0c", "pcm1c"})
        if (!pcms.contains(required)) return false;
    for (const auto &pcm : pcms) {
        const QDir dir(path + "/" + pcm);
        const auto streams = dir.entryList({"sub*"}, QDir::Dirs);
        if (!streams.contains("sub0")) return false;
        for (const auto &stream : streams)
            if (readText(dir.filePath(stream + "/status")).trimmed() != "closed") return false;
    }
    return true;
}
} // namespace

int A1Recovery::poll(qint64 loginMs, qint64 nowMs) {
    if (loginMs <= 0 || nowMs < loginMs) return 0;
    QElapsedTimer elapsed;
    elapsed.start();
    const auto age = nowMs - loginMs;
    const int interval = age < 60000 ? 5000 : 60000;
    const auto slot = age - age % interval;
    const int next = interval - int(age % interval);
    const auto root = runtimeDir();
    const auto file = root + "/audio-matrix-a1.json";
    bool restoring = false;
    try {
        // Match the layout editor's lock order. Skip a tick if an edit is underway.
        FileLock layout(root + "/audio-matrix-layout.lock", true);
        if (!layout.locked()) return next;
        FileLock config(root + "/audio-matrix-mic.lock", true);
        if (!config.locked()) return next;
        FileLock format(root + "/audio-matrix-format-edit.lock", true);
        if (!format.locked()) return next;

        QJsonObject state;
        if (QFileInfo::exists(file)) state = parseJson(readText(file).toUtf8()).object();
        if (state.value("login").toInteger() != loginMs) {
            // A lingering session can outlive a logout during the off interval.
            const auto pending = state.value("restore");
            state = {{"login", loginMs}};
            if (pending.isDouble()) state["restore"] = pending;
        }
        if (state.value("done").toBool()) return 0;
        auto save = [&] { writeText(file, QJsonDocument(state).toJson(QJsonDocument::Compact)); };

        // Use the Pulse index, not just the name. Don't switch a replacement
        // device or override a profile selected independently of this attempt.
        auto restore = [&] {
            restoring = true;
            const auto card = onboard(asound_);
            const auto index = state["restore"].toInteger(-1);
            if (card.index < 0) throw Error("Cannot verify the card for HiFi restoration");
            if (card.index == index && card.profile == "off")
                run("pactl", {"set-card-profile", QString::number(index), "HiFi"});
            state.remove("restore");
            state["settleUntil"] = nowMs + elapsed.elapsed() + SettleMs;
            save();
            return qMin(next, int(elapsed.elapsed()) + SettleMs);
        };
        if (state.contains("restore")) {
            state["checked"] = slot;
            return restore();
        }
        if (!slot) return next;
        const bool enabled = selected();
        auto finish = [&] {
            if (state.contains("settleUntil") && enabled) qInfo("A1 S/PDIF is available");
            state["done"] = true;
            save();
            return 0;
        };
        if (!enabled || present()) return finish();
        if (state.value("checked").toInteger() >= slot) return next;
        state["checked"] = slot;
        save();
        if (nowMs < state.value("settleUntil").toInteger() || QFileInfo::exists(Playback::reservationPath()))
            return next;
        const auto card = onboard(asound_);
        if (card.index < 0 || card.profile != "HiFi") return next;
        // WirePlumber may have published a suspended sink during enumeration.
        if (present()) return finish();
        if (!idle(card.path)) return next;

        // Persist before touching the card. A restarted watchdog must finish
        // this transaction and must not run the same scheduled attempt twice.
        state["restore"] = card.index;
        save();
        qInfo("A1 S/PDIF missing after login, refreshing idle onboard audio");
        try {
            run("pactl", {"set-card-profile", QString::number(card.index), "off"});
            QThread::msleep(600);
        } catch (const Error &error) {
            // A timed-out command may still have changed the profile.
            qWarning("A1 profile switch failed: %s", error.what());
        }
        return restore();
    } catch (const Error &error) {
        qWarning("A1 recovery deferred: %s", error.what());
        return restoring ? qMin(next, 5000) : next;
    }
}
} // namespace Matrix
