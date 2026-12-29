#pragma once

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <cerrno>
#include <optional>
#include <sys/stat.h>

// The panel writes these profiles. The playback service must distinguish a new
// caller from an unreadable profile, which may contain a saved mute.
namespace ParticipantProfile {
inline constexpr qint64 MaxBytes = 2 * 1024 * 1024;
inline constexpr int MaxPlugins = 32;

inline QString path(const QString &id) {
    static const QRegularExpression validId(QStringLiteral(R"(\A[1-9][0-9]{0,19}\z)"));
    const auto base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (base.isEmpty() || !validId.match(id).hasMatch())
        return {};
    return base + "/LocalAudio/Fluxer/" + id + ".json";
}

inline QJsonObject defaults() {
    QJsonArray bands;
    for (int hz : {32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000})
        bands.append(QJsonObject{{"hz", hz}, {"gain", 0}, {"q", 1}, {"type", 0}});
    return {{"volume", 0},      {"muted", false},      {"denoise", "off"},   {"gate", false},
            {"gateDb", -45},    {"compressor", false}, {"threshold", -18},   {"ratio", 3},
            {"limiter", false}, {"ceiling", -1},       {"normalize", false}, {"target", -18},
            {"eq", false},      {"preamp", 0},         {"bands", bands},     {"plugins", QJsonArray{}}};
}

inline bool valid(const QJsonObject &profile) {
    auto within = [](QJsonValue v, double min, double max) {
        return v.isDouble() && v.toDouble() >= min && v.toDouble() <= max;
    };
    if (!within(profile["volume"], -60, 12) || !profile["muted"].isBool())
        return false;
    for (auto key : {"gate", "compressor", "limiter", "normalize", "eq"})
        if (!profile[key].isBool())
            return false;
    auto mode = profile["denoise"].toString();
    if (mode != "off" && mode != "rnnoise" && mode != "deep")
        return false;
    if (!within(profile["gateDb"], -75, -10) || !within(profile["threshold"], -50, 0) ||
        !within(profile["ratio"], 1, 12) || !within(profile["ceiling"], -15, 0) ||
        !within(profile["target"], -40, -5) || !within(profile["preamp"], -24, 12))
        return false;
    const auto bands = profile["bands"].toArray();
    if (bands.isEmpty() || bands.size() > 16)
        return false;
    for (const auto &value : bands) {
        const auto b = value.toObject();
        if (!within(b["hz"], 20, 20000) || !within(b["gain"], -12, 12) || !within(b["q"], .1, 12) ||
            b["type"].toInt(-1) < 0 || b["type"].toInt() > 3)
            return false;
    }
    if (!profile["plugins"].isArray() || profile["plugins"].toArray().size() > MaxPlugins)
        return false;
    QSet<QString> instances;
    static const QRegularExpression validUid(QStringLiteral(R"(\A[a-f0-9]{32}\z)"));
    for (auto value : profile["plugins"].toArray()) {
        const auto plugin = value.toObject();
        const auto uid = plugin["uid"].toString();
        if (!validUid.match(uid).hasMatch() || instances.contains(uid) || plugin["id"].toString().isEmpty() ||
            !plugin["params"].isObject() || !plugin["enabled"].isBool())
            return false;
        instances.insert(uid);
        for (auto param : plugin["params"].toObject())
            if (!param.isDouble())
                return false;
    }
    return true;
}

inline std::optional<QJsonObject> load(const QString &id) {
    const auto fileName = path(id);
    if (fileName.isEmpty())
        return std::nullopt;
    struct stat st{};
    if (::lstat(QFile::encodeName(fileName).constData(), &st) != 0) {
        if (errno == ENOENT)
            return defaults();
        return std::nullopt;
    }
    QFile file(fileName);
    if (!S_ISREG(st.st_mode) || st.st_size > MaxBytes || !file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const auto data = file.read(MaxBytes + 1);
    if (data.size() > MaxBytes || file.error() != QFile::NoError)
        return std::nullopt;
    const auto profile = QJsonDocument::fromJson(data).object();
    if (!valid(profile))
        return std::nullopt;
    return profile;
}

inline bool save(const QString &id, const QJsonObject &profile) {
    const auto fileName = path(id);
    if (fileName.isEmpty() || !valid(profile))
        return false;
    const auto data = QJsonDocument(profile).toJson(QJsonDocument::Compact);
    QSaveFile file(fileName);
    return data.size() <= MaxBytes && QDir().mkpath(QFileInfo(fileName).absolutePath()) &&
           file.open(QIODevice::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
           file.write(data) == data.size() && file.commit();
}
} // namespace ParticipantProfile
