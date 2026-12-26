#include "formats.h"
#include "common.h"
#include <QFile>
#include <QRegularExpression>
#include <algorithm>

namespace Matrix::Playback {
namespace {
QString contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

QString spaName(QString name) {
    // ALSA S24_LE is 24 in 32. S24_3LE is packed 24.
    if (name == "S24_LE")
        return "S24_32LE";
    if (name == "S24_3LE")
        return "S24LE";
    if (name == "FLOAT_LE")
        return "F32LE";
    return name.remove('_');
}
int width(QString name) {
    if (name.startsWith("S16"))
        return 16;
    if (name.startsWith("S24"))
        return 24;
    if (name.startsWith("S32") || name.startsWith("F32"))
        return 32;
    return 0;
}
void offer(Formats &out, int rate, const QString &name) {
    const int bits = width(name);
    if (rate >= 8000 && rate <= 192000 && bits > out.value(rate).bits)
        out.insert(rate, {rate, bits, name});
}
int number(QJsonValue v) {
    return v.toVariant().toInt();
}
QString field(const QString &text, const QString &key) {
    return QRegularExpression("(?m)^\\s*" + key + ":\\s*([^\\n]+)").match(text).captured(1).trimmed();
}
} // namespace

QString label(int hz) {
    return QString::number(hz / 1000., 'g', 6) + " kHz";
}

Formats usbFormats(const QString &description, int channels) {
    Formats result;
    const auto playback = description.section("Playback:", 1, 1).section("Capture:", 0, 0);
    const auto modes = playback.split(QRegularExpression("(?m)^\\s*Altset [0-9]+"));
    for (const auto &mode : modes) {
        if (field(mode, "Channels").toInt() != channels)
            continue;
        const auto name = spaName(field(mode, "Format"));
        const int valid = field(mode, "Bits").toInt();
        const auto rates = field(mode, "Rates").split(',');
        for (const auto &hz : rates) {
            int rate = hz.trimmed().toInt();
            if (valid && valid < width(name)) {
                if (valid > result.value(rate).bits && rate >= 8000 && rate <= 192000)
                    result.insert(rate, {rate, valid, name});
            } else
                offer(result, rate, name);
        }
    }
    return result;
}

Formats advertised(const QJsonArray &enumeration, int channels) {
    Formats out;
    for (const auto &entry : enumeration) {
        const auto object = entry.toObject();
        if (object["mediaSubtype"] != QJsonValue("raw") || number(object["channels"]) != channels)
            continue;
        auto format = object["format"];
        QStringList names;
        if (format.isString())
            names << format.toString();
        else
            for (const auto &v : format.toObject())
                names << v.toString();
        const auto rate = object["rate"];
        QList<int> rates;
        if (rate.isDouble())
            rates << rate.toInt();
        else {
            const auto range = rate.toObject();
            if (range.contains("min") && range.contains("max")) {
                for (int hz : {8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000})
                    if (hz >= number(range["min"]) && hz <= number(range["max"]))
                        rates << hz;
            } else
                for (const auto &item : range)
                    rates << number(item);
        }
        for (int hz : rates)
            for (const auto &name : names)
                offer(out, hz, name);
    }
    return out;
}

Format negotiated(const QJsonObject &format) {
    const auto name = format["format"].toString();
    return {number(format["rate"]), width(name), name};
}

bool needsPcmOverride(const Format &desired, const Format &current, const QJsonArray &enumeration, int mix) {
    // RateNode already requests the mix rate. Let PipeWire negotiate it
    // when the device has the required precision, including on a rate change.
    if (current.valid())
        return current.bits < desired.bits || (current.rate != desired.rate && mix != desired.rate);
    // A suspended device has no active PCM. Only the preferred format of
    // the first raw mode tells us what it will open without an override.
    for (const auto &value : enumeration) {
        const auto mode = value.toObject();
        if (mode["mediaSubtype"] != QJsonValue("raw"))
            continue;
        const auto preferred = [](const QJsonValue &v) {
            return v.isObject() ? v.toObject().value("default") : v;
        };
        return preferred(mode["format"]).toString() != desired.name ||
               (number(preferred(mode["rate"])) != desired.rate && mix != desired.rate);
    }
    return true;
}

Format hardware(const QString &params) {
    const auto name = spaName(field(params, "format"));
    return {field(params, "rate").section(' ', 0, 0).toInt(), width(name), name};
}

int selectRate(const Formats &supported, int requested) {
    if (supported.isEmpty() || !requested)
        return 0;
    const auto it = supported.lowerBound(requested);
    return it == supported.cend() ? supported.lastKey() : it.key();
}

int Node::channels() const {
    const auto n = number(format["channels"]);
    return n ? n : number(props["audio.channels"]);
}
int Node::driver() const {
    // Drivers can omit their own ID. A follower must explicitly report it.
    return props.contains("node.driver-id") ? number(props["node.driver-id"]) : id;
}
bool Node::application() const {
    return type == "Stream/Output/Audio" && !name.startsWith("bus_") && !name.startsWith("matrix_") &&
           !props.contains("node.link-group") && !props["node.virtual"].toBool();
}
bool Node::unity(bool device) const {
    if (controls.isEmpty() || controls["mute"].toBool() || controls["softMute"].toBool() ||
        controls["volume"].toDouble(1.) != 1.)
        return false;
    const auto gains =
        controls[device && controls.contains("softVolumes") ? "softVolumes" : "channelVolumes"].toArray();
    if (gains.size() != 2)
        return false;
    for (const auto &gain : gains)
        if (gain.toDouble() != 1.)
            return false;
    const auto params = controls["params"].toArray();
    for (int i = 1; i < params.size(); i += 2) {
        const auto key = params[i - 1].toString();
        if ((key == "dither.method" && params[i].toString() != "none") ||
            (key == "dither.noise" && number(params[i]) != 0) ||
            (key == "audioconvert.filter-graph" && !params[i].toString().isEmpty()))
            return false;
    }
    return true;
}
QString Node::pcmPath() const {
    if (!props.contains("alsa.card") || !props.contains("alsa.device"))
        return {};
    return QString("/proc/asound/card%1/pcm%2p/sub%3/hw_params")
        .arg(number(props["alsa.card"]))
        .arg(number(props["alsa.device"]))
        .arg(number(props["alsa.subdevice"]));
}
Formats Node::capabilities() const {
    if (type != "Audio/Sink" || !name.startsWith("alsa_output."))
        return {};
    // EnumFormat may give an inclusive range even for a discrete USB endpoint.
    if (props["alsa.driver_name"] == QJsonValue("snd_usb_audio") && !pcmPath().isEmpty()) {
        const auto path = QString("/proc/asound/card%1/stream%2")
                              .arg(number(props["alsa.card"]))
                              .arg(number(props["alsa.device"]));
        const auto modes = usbFormats(contents(path), channels());
        if (!modes.isEmpty())
            return modes;
    }
    auto modes = advertised(enumeration, channels());
    const int valid = number(props["alsa.resolution_bits"]);
    for (auto &mode : modes)
        if (mode.name.startsWith("S32") && valid > 0)
            mode.bits = std::min(mode.bits, valid);
    return modes;
}
Format Node::active() const {
    const auto path = pcmPath();
    auto result = path.isEmpty() ? negotiated(format) : hardware(contents(path));
    // 32-bit words can contain fewer significant bits.
    const int valid = number(props["alsa.resolution_bits"]);
    if (result.name.startsWith("S32") && valid > 0 && valid < result.bits)
        result.bits = valid;
    return result;
}

Graph::Graph(const QJsonArray &data) {
    QString cookie;
    QMap<QString, int> captures, sends;
    for (const auto &v : data) {
        const auto obj = v.toObject();
        const auto kind = obj["type"].toString().section(':', -1);
        const auto info = obj["info"].toObject();
        const auto props = info["props"].toObject();
        const int id = number(obj["id"]);
        if (kind == "Core")
            cookie = info["cookie"].toVariant().toString();
        if (kind == "Node") {
            auto &node = nodes[id];
            node.id = id;
            node.props = props;
            node.name = props["node.name"].toString();
            node.type = props["media.class"].toString();
            node.token = cookie + ':' + props["object.serial"].toVariant().toString();
            node.running = info["state"] == QJsonValue("running");
            const auto params = info["params"].toObject();
            node.enumeration = params["EnumFormat"].toArray();
            node.controls = params["Props"].toArray().at(0).toObject();
            for (const auto &section : params["Props"].toArray()) {
                const auto fields = section.toObject()["params"].toArray();
                for (int i = 1; i < fields.size(); i += 2) {
                    const auto key = fields[i - 1].toString();
                    if (key == "audio.rate" || key == "audio.allowed-rates" || key == "audio.format") {
                        node.hardwareSettings.append(key);
                        node.hardwareSettings.append(fields[i]);
                    }
                }
            }
            node.format = params["Format"].toArray().at(0).toObject();
            const auto group = props["node.link-group"].toString();
            if (!group.isEmpty()) {
                if (node.type == "Stream/Input/Audio")
                    captures[group] = id;
                if (node.type == "Stream/Output/Audio")
                    sends[group] = id;
            }
        } else if (kind == "Port") {
            auto &node = nodes[number(props["node.id"])];
            const auto channel = props["audio.channel"].toString();
            if (channel.isEmpty() || props["port.control"].toBool())
                continue;
            ports[id] = props["object.serial"].toVariant().toString();
            (props["port.direction"] == QJsonValue("out") ? node.outputs : node.inputs)[channel] = id;
        } else if (kind == "Link") {
            const auto source = number(info["output-node-id"]), target = number(info["input-node-id"]);
            links.append({id, source, target, number(info["output-port-id"]), number(info["input-port-id"]),
                          props["link.passive"].toBool()});
            upstream[target].insert(source);
        }
    }
    for (auto it = sends.cbegin(); it != sends.cend(); ++it)
        if (captures.contains(it.key()))
            upstream[it.value()].insert(captures[it.key()]);
}
const Node *Graph::named(const QString &name) const {
    for (const auto &node : nodes)
        if (node.name == name)
            return &node;
    return nullptr;
}
const Node *Graph::identified(const QString &token) const {
    for (const auto &node : nodes)
        if (node.token == token)
            return &node;
    return nullptr;
}
QSet<int> Graph::sources(int node) const {
    QSet<int> result;
    QList<int> queue{node};
    while (!queue.isEmpty()) {
        int next = queue.takeLast();
        if (result.contains(next))
            continue;
        result.insert(next);
        queue.append(upstream.value(next).values());
    }
    return result;
}
int Graph::demand(const QSet<int> &ancestors) const {
    int rate = 0;
    for (auto id : ancestors) {
        auto it = nodes.constFind(id);
        if (it != nodes.cend() && it->running && it->application() && !it->controls["mute"].toBool())
            rate = std::max(rate, number(it->format["rate"]));
    }
    return rate;
}
bool Graph::connected(int from, int to) const {
    return std::any_of(links.cbegin(), links.cend(),
                       [=](const Link &link) { return link.from == from && link.to == to; });
}

QString reservationPath() {
    return runtimeDir() + "/audio-matrix-direct.json";
}
QJsonObject reservation() {
    return QJsonDocument::fromJson(contents(reservationPath()).toUtf8()).object();
}
bool reserved(const QString &name) {
    auto session = reservation();
    return !name.isEmpty() && (session["output"].toString() == name || session["app"].toString() == name);
}
} // namespace Matrix::Playback
