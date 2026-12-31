#include "visual_server.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QStandardPaths>
#include <QtEndian>
#include <chrono>

namespace {
const QStringList names{"aux", "media", "mix"};
const QSet<QString> allowed{"beat", "levels", "spectrum", "waveform", "pcm", "guitar", "vocals"};

void sendFrame(QLocalSocket *socket, QJsonObject header, const QByteArray &payload = {}) {
    header["bytes"] = payload.size();
    const auto json = QJsonDocument(header).toJson(QJsonDocument::Compact);
    const auto length = qToLittleEndian(quint32(json.size()));
    QByteArray packet(reinterpret_cast<const char *>(&length), sizeof(length));
    packet += json;
    packet += payload;
    socket->write(packet);
}
void append(QByteArray &data, const float *values, int count) {
    static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN);
    data.append(reinterpret_cast<const char *>(values), count * sizeof(float));
}
} // namespace

qint64 VisualServer::now() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

VisualServer::VisualServer(AudioSession &audio, const QString &path) : session(audio) {
    sharing = QSettings("LocalAudio", "Display").value("shareVisualSamples", false).toBool();
    connect(&audio, &AudioSession::sampleSharingChanged, this, &VisualServer::setSharing);
    auto location = path;
    if (location.isEmpty()) {
        const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (runtime.isEmpty())
            return;
        location = runtime + "/audio-matrix-visuals-v1.sock";
    }
    // main holds the per-user controller lock.
    listener.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(location);
    if (!listener.listen(location)) {
        qWarning() << "Visual socket:" << listener.errorString();
        return;
    }
    connect(&listener, &QLocalServer::newConnection, this, &VisualServer::accept);
    timer.setTimerType(Qt::PreciseTimer);
    timer.setInterval(17);
    connect(&timer, &QTimer::timeout, this, &VisualServer::publish);
    connect(&audio, &AudioSession::busReset, this, &VisualServer::reset);
    connect(&audio, &AudioSession::busSamples, this,
            [this](int bus, const float *data, int frames, Peaks::Pair scale, float gain, bool volume) {
                if (!data)
                    return reset(bus);
                const auto stamp = now();
                for (auto &s : streams)
                    if (s.audio.selected(bus))
                        s.audio.collect(bus, data, frames, 2, scale, gain, stamp, volume);
            });
}

VisualServer::~VisualServer() {
    session.watchVisualBuses(0);
    for (auto *client : clients.keys())
        client->disconnect(this);
}

void VisualServer::Stream::reset() {
    audio.select({}, Viz::LevelMode::Independent);
    cues.reset();
    beats = 0;
    phase = 0;
}

void VisualServer::reset(int bus) {
    for (auto &s : streams)
        if (s.audio.selected(bus)) {
            s.audio.clear(bus);
            if (s.cues)
                s.cues->reset();
            s.phase = 0;
            s.beats = 0;
        }
}

void VisualServer::setSharing(bool enabled) {
    if (enabled == sharing)
        return;
    sharing = enabled;
    if (enabled)
        return;
    for (auto *client : clients.keys()) {
        auto &sub = clients[client];
        const bool pcm = sub.feeds.remove("pcm");
        const bool wave = sub.feeds.remove("waveform");
        if (!pcm && !wave)
            continue;
        // Never flush a pending sample packet after permission is withdrawn.
        if (client->bytesToWrite()) {
            client->abort();
            continue;
        }
        sendFrame(client, {{"event", "samplesDisabled"}});
        if (sub.feeds.empty())
            client->disconnectFromServer();
    }
}

void VisualServer::accept() {
    while (auto *client = listener.nextPendingConnection()) {
        if (clients.size() >= 32) {
            client->abort();
            client->deleteLater();
            continue;
        }
        clients.insert(client, {});
        client->setReadBufferSize(4096);
        connect(client, &QLocalSocket::disconnected, this, [this, client] {
            clients.remove(client);
            client->deleteLater();
            refresh();
        });
        connect(client, &QLocalSocket::readyRead, this, [this, client] { subscribe(client); });
        QTimer::singleShot(3000, client, [this, client] {
            if (!clients.value(client).source)
                client->abort();
        });
        if (client->bytesAvailable())
            subscribe(client);
    }
}

void VisualServer::subscribe(QLocalSocket *client) {
    if (!client->canReadLine()) {
        if (client->bytesAvailable() >= 4096)
            client->abort();
        return;
    }
    const auto request = QJsonDocument::fromJson(client->readLine()).object();
    Subscriber sub;
    sub.source = names.indexOf(request["source"].toString()) + 1;
    for (auto item : request["feeds"].toArray())
        sub.feeds.insert(item.toString());
    if (clients.value(client).source || client->bytesAvailable() || !sub.source || request["version"] != 1 ||
        request["op"] != "subscribe" || sub.feeds.isEmpty() || !allowed.contains(sub.feeds)) {
        sendFrame(client, {{"error", "invalid subscription"}});
        client->disconnectFromServer();
        return;
    }
    if (!sharing && (sub.feeds.contains("pcm") || sub.feeds.contains("waveform"))) {
        sendFrame(client, {{"error", "sample sharing disabled"}});
        client->disconnectFromServer();
        return;
    }
    clients[client] = sub;
    refresh();
}

void VisualServer::refresh() {
    int mask = 0;
    for (int i = 1; i <= 3; ++i) {
        auto &s = streams[i - 1];
        bool wanted = false, recognition = false, spectrum = false;
        for (const auto &sub : std::as_const(clients))
            if (sub.source == i) {
                wanted = true;
                recognition |= sub.feeds.contains("guitar") || sub.feeds.contains("vocals");
                spectrum |= sub.feeds.contains("spectrum");
            }
        if (!wanted) {
            s.reset();
            continue;
        }
        mask |= i;
        if (recognition && !s.cues)
            s.cues = std::make_unique<MusicCues>();
        if (!recognition)
            s.cues.reset();
        s.audio.setSpectrumEnabled(spectrum);
        if (!s.audio.empty())
            continue;
        QList<Viz::Input> inputs;
        for (int bus : {1, 2})
            if (i & bus)
                inputs.append({bus, i == 3 ? -6.0206f : 0.f});
        s.audio.select(inputs, Viz::LevelMode::Independent);
    }
    session.watchVisualBuses(mask);
    if (!mask)
        timer.stop();
    else if (!timer.isActive())
        timer.start();
}

void VisualServer::publish() {
    const auto stamp = now();
    for (int i = 0; i < 3; ++i) {
        auto &s = streams[i];
        if (s.audio.empty())
            continue;
        Viz::Block block;
        const auto f = s.audio.frame(stamp, &block);
        QJsonObject cues;
        if (s.cues) {
            s.cues->submit(block);
            cues = s.cues->latest(stamp);
        }
        if (!f.bpm)
            s.beats = 0;
        else if (s.phase - f.beatPhase > .5f)
            ++s.beats;
        s.phase = f.beatPhase;
        ++s.sequence;
        for (auto *client : clients.keys()) {
            const auto sub = clients.value(client);
            if (sub.source != i + 1)
                continue;
            if (client->bytesToWrite() > 131072) {
                client->abort();
                continue;
            }
            QJsonObject h{{"version", 1}, {"source", names[i]}, {"sequence", s.sequence}, {"timeMs", stamp}};
            QByteArray payload;
            if (sub.feeds.contains("beat")) {
                h["bpm"] = f.bpm;
                h["phase"] = f.beatPhase;
                h["count"] = s.beats;
                h["confidence"] = f.tempoConfidence;
                h["hit"] = f.beat;
            }
            if (sub.feeds.contains("levels")) {
                h["level"] = f.level;
                h["bass"] = f.bass;
                h["mid"] = f.mid;
                h["high"] = f.high;
            }
            if (sub.feeds.contains("guitar") || sub.feeds.contains("vocals")) {
                h["recognition"] = cues["status"];
                h["cueMs"] = cues.value("cueMs");
                if (sub.feeds.contains("guitar"))
                    h["guitar"] = cues.value("guitar");
                if (sub.feeds.contains("vocals"))
                    h["vocals"] = cues.value("vocals");
            }
            if (sub.feeds.contains("spectrum")) {
                h["bands"] = f.bands;
                append(payload, f.left.data(), f.bands);
                append(payload, f.right.data(), f.bands);
            }
            if (sharing && sub.feeds.contains("waveform")) {
                h["waveFrames"] = int(f.waveL.size());
                append(payload, f.waveL.data(), f.waveL.size());
                append(payload, f.waveR.data(), f.waveR.size());
            }
            if (sharing && sub.feeds.contains("pcm")) {
                h["frames"] = block.frames;
                if (block.frames) {
                    h["first"] = qint64(block.first);
                    h["gap"] = block.gap;
                    append(payload, block.stereo, 2 * block.frames);
                }
            }
            sendFrame(client, h, payload);
        }
    }
}
