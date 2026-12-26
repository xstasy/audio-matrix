#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>

// Both the panel and the service use the same identities. The strip order is
// presentation only. A slot is allocated until the corresponding bus retires.
namespace MatrixLayout {
inline constexpr int MaxBuses = 32;
struct Bus {
    QString id, name, color, icon;
    int slot = -1;
    QString endpoint() const { return "bus_" + id; }
    QString send(int output) const {
        return endpoint() + (output == 2 ? "_stream_in" : output == 1 ? "_spdif_in" : "_maxwell_in");
    }
    bool fixed() const { return id == "game" || id == "chat"; }
};

inline QStringList icons() {
    return {"Game",       "Chat",       "Music",    "Waveform",  "Browser", "Video",
            "Microphone", "Headphones", "Speakers", "Broadcast", "Alerts",  "Keyboard"};
}
struct Layout {
    QList<Bus> buses{{"game", "Game", {}, "Game", 0},
                     {"chat", "Chat", {}, "Chat", 1},
                     {"media", "Media", {}, "Music", 2},
                     {"aux", "Aux", {}, "Waveform", 3}};
    bool a1 = true, a2 = true;
    QJsonArray rules;
    bool enabled(int output) const { return output == 0 || (output == 1 && a1) || (output == 2 && a2); }
    int index(const QString &id) const {
        for (int i = 0; i < buses.size(); ++i)
            if (buses[i].id == id)
                return i;
        return -1;
    }
    Bus bySlot(int slot) const {
        for (const auto &bus : buses)
            if (bus.slot == slot)
                return bus;
        return {};
    }
    Bus newBus() const {
        int slot = 2;
        while (slot < MaxBuses && bySlot(slot).slot >= 0)
            ++slot;
        if (slot >= MaxBuses)
            return {};
        return {"x" + QUuid::createUuid().toString(QUuid::Id128).left(12), {}, {}, "Waveform", slot};
    }
};

inline bool valid(const Layout &layout) {
    static const QRegularExpression idPattern("^x[0-9a-f]{12}$");
    static const QRegularExpression colorPattern("^#[0-9a-fA-F]{6}$");
    static const QRegularExpression control("[\\p{Cc}\\p{Cf}]");
    const Layout original;
    if (layout.buses.size() < 2 || layout.buses.size() > MaxBuses)
        return false;
    QSet<int> used;
    QSet<QString> ids, labels;
    for (int i = 0; i < layout.buses.size(); ++i) {
        const auto &b = layout.buses[i];
        int legacy = original.index(b.id);
        if (i < 2 && (legacy != i || b.name != original.buses[i].name || b.icon != original.buses[i].icon ||
                      !b.color.isEmpty()))
            return false;
        if (legacy >= 0 ? legacy != b.slot : !idPattern.match(b.id).hasMatch())
            return false;
        if (b.slot < 0 || b.slot >= MaxBuses || used.contains(b.slot) || ids.contains(b.id) ||
            b.name.isEmpty() || b.name.size() > 36 || b.name != b.name.trimmed() ||
            control.match(b.name).hasMatch() || labels.contains(b.name.toCaseFolded()) ||
            (!b.color.isEmpty() && !colorPattern.match(b.color).hasMatch()) || !icons().contains(b.icon))
            return false;
        used.insert(b.slot);
        ids.insert(b.id);
        labels.insert(b.name.toCaseFolded());
    }
    return true;
}
inline QJsonObject toJson(const Layout &layout) {
    QJsonArray array;
    for (const auto &b : layout.buses)
        array.append(QJsonObject{
            {"id", b.id}, {"name", b.name}, {"color", b.color}, {"icon", b.icon}, {"slot", b.slot}});
    return {{"version", 1}, {"rules", layout.rules}, {"buses", array}, {"a1", layout.a1}, {"a2", layout.a2}};
}
inline Layout fromJson(const QJsonObject &obj) {
    Layout result;
    result.buses.clear();
    result.rules = obj["rules"].toArray();
    result.a1 = obj["a1"].toBool();
    result.a2 = obj["a2"].toBool();
    if (obj["version"].toInt() != 1 || !obj["a1"].isBool() || !obj["a2"].isBool() ||
        (obj.contains("rules") && !obj["rules"].isArray()))
        return result;
    for (const auto &v : obj["buses"].toArray()) {
        const auto b = v.toObject();
        result.buses.append({b["id"].toString(), b["name"].toString(), b["color"].toString(),
                             b["icon"].toString(), b["slot"].toInt(-1)});
    }
    return result;
}
inline QString path() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
           "/LocalAudio/layout.json";
}
inline Layout load() {
    QFile f(path());
    if (!f.exists())
        return {};
    if (f.open(QIODevice::ReadOnly)) {
        const auto layout = fromJson(QJsonDocument::fromJson(f.readAll()).object());
        if (valid(layout))
            return layout;
    }
    // Unknown or damaged data must never enable sharing. Retain the original
    // file for recovery and expose only the fixed paths.
    qWarning("Cannot read the Audio Matrix layout. Optional outputs are unavailable.");
    Layout minimal;
    minimal.buses.resize(2);
    minimal.a1 = minimal.a2 = false;
    return minimal;
}
inline bool save(const Layout &layout) {
    if (!valid(layout) || !QDir().mkpath(QFileInfo(path()).absolutePath()))
        return false;
    QFile existing(path());
    if (existing.exists() && (!existing.open(QIODevice::ReadOnly) ||
                              !valid(fromJson(QJsonDocument::fromJson(existing.readAll()).object()))))
        return false;
    QSaveFile file(path());
    auto data = QJsonDocument(toJson(layout)).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}
} // namespace MatrixLayout
