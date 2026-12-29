#include "visual_settings.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <algorithm>

namespace Viz {
constexpr int terrainSeed = 8;

bool TerrainBookmark::matches(const Look &look) const {
    return seed == qRound(look.values[terrainSeed]) && landscape == look.landscape &&
           qFuzzyCompare(relief, look.relief);
}

int ShuffleBag::next(const QStringList &favorites, int currentIndex) {
    QSet<int> active;
    for (const auto &name : favorites) {
        const int index = findVisual(name);
        if (index >= 0)
            active.insert(index);
    }
    if (active.size() < 2) {
        reset();
        return -1;
    }

    // Reordering keeps the round intact. New stars join immediately, and
    // removing a star drops it from both the draw and the played history.
    played.intersect(active);
    active.remove(currentIndex);
    auto choices = active - played;
    if (choices.isEmpty()) {
        reset();
        choices = active;
    }
    const auto indices = choices.values();
    const int selected = indices.at(QRandomGenerator::global()->bounded(int(indices.size())));
    played.insert(selected);
    return selected;
}

QJsonObject Mix::save() const {
    QJsonObject gains;
    for (auto it = trim.cbegin(); it != trim.cend(); ++it)
        gains[it.key()] = it.value();
    return {{"sources", QJsonArray::fromStringList(ids)}, {"gains", gains}, {"mode", int(mode)}};
}

Mix Mix::restore(const QJsonObject &obj) {
    Mix mix;
    const int index = obj["mode"].toInt();
    if (index >= 0 && index <= int(LevelMode::Independent))
        mix.mode = LevelMode(index);
    if (obj["sources"].isArray()) {
        mix.ids.clear();
        for (const auto &value : obj["sources"].toArray()) {
            const auto id = value.toString();
            // Never let a settings read (including a per-visual override)
            // activate a recording source. Only a live user action can do so.
            if (id != "voice_out" && !id.isEmpty() && !mix.ids.contains(id))
                mix.ids << id;
        }
    }
    const auto gains = obj["gains"].toObject();
    for (auto it = gains.begin(); it != gains.end(); ++it)
        mix.trim[it.key()] = std::clamp(float(it.value().toDouble()), -60.f, 36.f);
    return mix;
}

double Settings::targetFps(double display, MeterPerformance performance) const {
    if (frameRate == followSettings)
        return performance.targetHz(display);
    if (frameRate > 0)
        return frameRate;
    return qMin(performance.effectiveDisplayHz(display), double(maxFps));
}

Settings::Settings() {
    bool ok = false;
    const auto rate = store.value("frameRate", followSettings).toInt(&ok);
    if (ok && (rate == followSettings || rate == followDisplay || (rate >= minFps && rate <= maxFps)))
        frameRate = rate;
    const int bands = store.value("spectrumBands").toInt(&ok);
    if (ok && validBandCount(bands))
        spectrumBands = bands;
    global = Mix::restore(QJsonDocument::fromJson(store.value("mix").toByteArray()).object());
    libraryPinned = store.value("libraryPinned").toBool();
    settingsPinned = store.value("settingsPinned").toBool();
    const int style = store.value("trackStyle").toInt(&ok);
    if (ok && style >= int(TrackStyle::Off) && style <= int(TrackStyle::FlyingCover))
        setTrackStyle(TrackStyle(style));
    else if (!store.value("showNowPlaying", true).toBool())
        trackStyle = TrackStyle::Off;
    if (trackStyle == TrackStyle::Off) {
        const int previous = store.value("lastTrackStyle").toInt();
        if (previous >= int(TrackStyle::StaticCover) && previous <= int(TrackStyle::FlyingCover))
            lastTrackStyle = TrackStyle(previous);
    }
    favorites = store.value("favorites").toStringList();
    favorites.removeDuplicates();
    favorites.removeIf([](const QString &name) { return findVisual(name) < 0; });
    const auto enabled = store.value("shuffle").toString();
    shuffle = enabled == "1" || enabled.compare("true", Qt::CaseInsensitive) == 0;
    const int interval = store.value("shuffleInterval").toString().toInt(&ok);
    if (ok && interval >= minShuffleInterval && interval <= maxShuffleInterval)
        shuffleInterval = interval;
    const int fade = store.value("shuffleTransitionMs").toString().toInt(&ok);
    if (ok && fade >= minShuffleTransitionMs && fade <= maxShuffleTransitionMs)
        shuffleTransitionMs = fade;
    // An unavailable visual should use the initial selection. Its named
    // looks and mix stay in the store if the visual returns later.
    const int saved = findVisual(store.value("visual").toString());
    select(saved >= 0 ? saved : qMax(0, findVisual("Galaxy")));
}

void Settings::setTrackStyle(TrackStyle style) {
    if (style < TrackStyle::Off || style > TrackStyle::FlyingCover)
        style = TrackStyle::FlyingCover;
    trackStyle = style;
    if (style != TrackStyle::Off)
        lastTrackStyle = style;
}

void Settings::toggleTracks() {
    setTrackStyle(trackStyle == TrackStyle::Off ? lastTrackStyle : TrackStyle::Off);
}

void Settings::toggleFavorite(const QString &name) {
    if (!favorites.removeOne(name) && findVisual(name) >= 0)
        favorites.append(name);
}

void Settings::moveFavorite(const QStringList &visible, int from, int to) {
    if (from == to || from < 0 || to < 0 || from >= visible.size() || to >= visible.size())
        return;

    // Only rewrite the visible positions. Reject stale rows before changing anything.
    QList<qsizetype> positions;
    qsizetype next = 0;
    for (const auto &name : visible) {
        const auto index = favorites.indexOf(name, next);
        if (index < 0)
            return;
        positions.append(index);
        next = index + 1;
    }
    auto reordered = visible;
    reordered.move(from, to);
    for (qsizetype i = 0; i < positions.size(); ++i)
        favorites[positions.at(i)] = reordered.at(i);
}

void Settings::select(int index) {
    if (selected == index)
        return;
    if (selected >= 0)
        save();
    selected = index;
    const auto &v = visual();
    const auto saved = QJsonDocument::fromJson(store.value("looks/" + v.name).toByteArray()).object();
    look = v.restore(saved["active"].toObject());
    personal.clear();
    const auto entries = saved["presets"].toObject();
    for (auto it = entries.begin(); it != entries.end(); ++it)
        personal.insert(it.key(), v.restore(it.value().toObject()));
    newTerrainOnOpen = false;
    bookmarks.clear();
    if (v.name == "Gold Rivers") {
        const auto &seed = v.controls.at(terrainSeed);
        const auto terrains = saved["terrainBookmarks"].toObject();
        for (auto it = terrains.begin(); it != terrains.end(); ++it) {
            const auto name = it.key().trimmed();
            // Numeric bookmarks predate profiles. Their original terrain
            // was always the winding channel at its standard relief.
            TerrainBookmark bookmark{it.value().toInt(-1), 1, 1.f};
            if (it.value().isObject()) {
                const auto obj = it.value().toObject();
                bookmark.seed = obj["seed"].toInt(-1);
                bookmark.landscape = obj["landscape"].toInt(-1);
                bookmark.relief = float(obj["relief"].toDouble(-1));
            }
            if (!name.isEmpty() && name.size() <= 64 && bookmark.seed >= seed.min && bookmark.seed <= seed.max &&
                bookmark.landscape >= 0 && bookmark.landscape <= 4 && bookmark.relief >= 0 && bookmark.relief <= 1.5f)
                bookmarks.insert(name, bookmark);
        }
        // Older settings had no switch. Preserve a custom seed or an active
        // personal preset while letting the original default landscape vary.
        const bool useDefault = look.values[terrainSeed] == v.presets.first().values[terrainSeed] &&
            std::none_of(personal.cbegin(), personal.cend(), [this](const Look &preset) {
                return preset.save() == look.save();
            });
        newTerrainOnOpen = saved["newTerrainOnOpen"].toBool(useDefault);
    }
    own = saved["mix"].isObject();
    if (own) {
        local = overrides.contains(v.name) ? overrides.value(v.name) : Mix::restore(saved["mix"].toObject());
    }
}

void Settings::generateTerrain() {
    if (visual().name != "Gold Rivers")
        return;
    const auto &seed = visual().controls.at(terrainSeed);
    const int count = int(seed.max - seed.min) + 1;
    const int previous = qRound(look.values[terrainSeed] - seed.min);
    const int profile = look.landscapeId();
    do {
        const int step = QRandomGenerator::global()->bounded(1, count);
        look.values[terrainSeed] = seed.min + (previous + step) % count;
    } while (look.landscape == 0 && look.landscapeId() == profile);
}

bool Settings::saveTerrainBookmark(const QString &name) {
    const auto key = name.trimmed();
    if (visual().name != "Gold Rivers" || key.isEmpty() || key.size() > 64)
        return false;
    const float relief = std::clamp(look.relief, 0.f, 1.5f);
    bookmarks.insert(key, TerrainBookmark{qRound(look.values[terrainSeed]), look.landscape, relief});
    return true;
}

bool Settings::recallTerrainBookmark(const QString &name) {
    const auto it = bookmarks.constFind(name);
    if (it == bookmarks.cend())
        return false;
    look.values[terrainSeed] = it->seed;
    look.landscape = it->landscape;
    look.relief = it->relief;
    newTerrainOnOpen = false;
    return true;
}

bool Settings::removeTerrainBookmark(const QString &name) {
    return bookmarks.remove(name) != 0;
}

void Settings::setCustomMix(bool enabled) {
    if (enabled == own)
        return;
    if (enabled)
        local = global;
    else
        overrides.remove(visual().name);
    own = enabled;
}

void Settings::save() {
    store.setValue("visual", visual().name);
    store.setValue("frameRate", frameRate);
    store.setValue("spectrumBands", spectrumBands);
    store.setValue("libraryPinned", libraryPinned);
    store.setValue("settingsPinned", settingsPinned);
    store.setValue("trackStyle", int(trackStyle));
    store.setValue("lastTrackStyle", int(lastTrackStyle));
    store.setValue("favorites", favorites);
    store.setValue("shuffle", shuffle);
    store.setValue("shuffleInterval", shuffleInterval);
    store.setValue("shuffleTransitionMs", shuffleTransitionMs);
    store.setValue("mix", QJsonDocument(global.save()).toJson(QJsonDocument::Compact));
    QJsonObject entries;
    for (auto it = personal.cbegin(); it != personal.cend(); ++it)
        entries[it.key()] = it.value().save();
    QJsonObject saved{{"active", look.save()}, {"presets", entries}};
    if (visual().name == "Gold Rivers") {
        saved["newTerrainOnOpen"] = newTerrainOnOpen;
        QJsonObject terrains;
        for (auto it = bookmarks.cbegin(); it != bookmarks.cend(); ++it)
            terrains[it.key()] = QJsonObject{{"seed", it->seed}, {"landscape", it->landscape}, {"relief", it->relief}};
        saved["terrainBookmarks"] = terrains;
    }
    if (own) {
        overrides.insert(visual().name, local);
        saved["mix"] = local.save();
    }
    store.setValue("looks/" + visual().name, QJsonDocument(saved).toJson(QJsonDocument::Compact));
}
} // namespace Viz
