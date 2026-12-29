#include "effect_catalog.h"

#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <lv2/atom/atom.h>
#include <lv2/core/lv2.h>
#include <lv2/port-props/port-props.h>
#include <lv2/resize-port/resize-port.h>
#include <lv2/ui/ui.h>
#include <lv2/urid/urid.h>

namespace Effects {
namespace {
struct World {
    LilvWorld *handle = lilv_world_new();
    World() { lilv_world_load_all(handle); }
    ~World() { lilv_world_free(handle); }
};
LilvWorld *world() {
    static World catalog;
    return catalog.handle;
}
using Node = std::unique_ptr<LilvNode, decltype(&lilv_node_free)>;
Node uri(const char *s) { return Node(lilv_new_uri(world(), s), lilv_node_free); }
QString text(const LilvNode *node) { return node ? QString::fromUtf8(lilv_node_as_string(node)) : QString{}; }
QString path(const LilvNode *node) {
    char *file = node ? lilv_node_get_path(node, nullptr) : nullptr;
    auto result = QString::fromUtf8(file);
    lilv_free(file);
    return result;
}
float number(const LilvNode *node, float fallback) {
    if (!node || (!lilv_node_is_int(node) && !lilv_node_is_float(node)))
        return fallback;
    float n = lilv_node_as_float(node);
    return std::isfinite(n) ? n : fallback;
}
bool supported(LilvNodes *features, bool ui) {
    bool ok = true;
    if (features) {
        LILV_FOREACH(nodes, i, features) {
            auto feature = text(lilv_nodes_get(features, i));
            if (feature == LV2_URID__map || feature == LV2_URID__unmap)
                continue;
            if (ui &&
                (feature == LV2_UI__parent || feature == LV2_UI__idleInterface || feature == LV2_UI__resize))
                continue;
            ok = false;
        }
        lilv_nodes_free(features);
    }
    return ok;
}

void editor(const LilvPlugin *plugin, Description &d) {
    auto *uis = lilv_plugin_get_uis(plugin);
    if (!uis)
        return;
    LILV_FOREACH(uis, i, uis) {
        const auto *ui = lilv_uis_get(uis, i);
        if (!lilv_ui_is_a(ui, uri(LV2_UI__X11UI).get()))
            continue;
        const auto *id = lilv_ui_get_uri(ui);
        if (!supported(lilv_world_find_nodes(world(), id, uri(LV2_CORE__requiredFeature).get(), nullptr),
                       true))
            continue;
        d.uiUri = text(id);
        d.uiFile = path(lilv_ui_get_binary_uri(ui));
        d.uiBundle = path(lilv_ui_get_bundle_uri(ui));
        if (!d.uiFile.isEmpty() && !d.uiBundle.isEmpty())
            break;
    }
    lilv_uis_free(uis);
}

Description describe(const LilvPlugin *plugin) {
    Description d;
    if (!plugin || !supported(lilv_plugin_get_required_features(plugin), false))
        return {};
    const auto n = lilv_plugin_get_num_ports(plugin);
    if (!n || n > MaxPorts)
        return {};
    d.format = "LV2";
    d.id = "lv2:" + text(lilv_plugin_get_uri(plugin));
    d.name = text(Node(lilv_plugin_get_name(plugin), lilv_node_free).get());
    d.lv2 = plugin;
    unsigned outputs = 0, atoms = 0;
    auto input = uri(LV2_CORE__InputPort), audio = uri(LV2_CORE__AudioPort),
         control = uri(LV2_CORE__ControlPort);
    auto atom = uri(LV2_ATOM__AtomPort), optional = uri(LV2_CORE__connectionOptional);
    for (unsigned i = 0; i < n; ++i) {
        auto p = lilv_plugin_get_port_by_index(plugin, i);
        Port port;
        port.input = lilv_port_is_a(plugin, p, input.get());
        port.symbol = text(lilv_port_get_symbol(plugin, p));
        auto has = [&](const char *property) {
            return lilv_port_has_property(plugin, p, uri(property).get());
        };
        if (lilv_port_is_a(plugin, p, audio.get())) {
            port.kind = Port::Audio;
            ++(port.input ? d.channels : outputs);
        } else if (lilv_port_is_a(plugin, p, control.get())) {
            port.kind = Port::Control;
            if (port.input) {
                port.name = text(Node(lilv_port_get_name(plugin, p), lilv_node_free).get());
                port.toggle = has(LV2_CORE__toggled);
                port.integer = has(LV2_CORE__integer);
                port.logarithmic = has(LV2_PORT_PROPS__logarithmic);
                LilvNode *def = nullptr, *lo = nullptr, *hi = nullptr;
                lilv_port_get_range(plugin, p, &def, &lo, &hi);
                const float scale = has(LV2_CORE__sampleRate) ? Rate : 1;
                port.initial = number(def, 0) * scale;
                port.minimum = number(lo, std::min(0.f, port.initial / scale)) * scale;
                port.maximum = number(hi, std::max(1.f, port.initial / scale)) * scale;
                lilv_node_free(def);
                lilv_node_free(lo);
                lilv_node_free(hi);
                if (port.maximum < port.minimum)
                    return {};
                if (has(LV2_CORE__enumeration)) {
                    if (auto *points = lilv_port_get_scale_points(plugin, p)) {
                        LILV_FOREACH(scale_points, j, points) {
                            auto point = lilv_scale_points_get(points, j);
                            port.choices.append(
                                QJsonObject{{"name", text(lilv_scale_point_get_label(point))},
                                            {"value", number(lilv_scale_point_get_value(point), 0)}});
                        }
                        lilv_scale_points_free(points);
                    }
                }
            }
        } else if (lilv_port_is_a(plugin, p, atom.get())) {
            Node format(lilv_port_get(plugin, p, uri(LV2_ATOM__bufferType).get()), lilv_node_free);
            Node size(lilv_port_get(plugin, p, uri(LV2_RESIZE_PORT__minimumSize).get()), lilv_node_free);
            if (text(format.get()) == LV2_ATOM__Sequence && number(size.get(), 0) <= AtomBytes && atoms < 8) {
                port.kind = Port::Sequence;
                ++atoms;
            }
        }
        if (port.kind == Port::Unused && !lilv_port_has_property(plugin, p, optional.get()))
            return {};
        d.ports.push_back(std::move(port));
    }
    if (!d.channels || d.channels > 2 || d.channels != outputs)
        return {};
    editor(plugin, d);
    return d;
}

QStringList ladspaFiles() {
    auto paths = qEnvironmentVariable("LADSPA_PATH").split(':', Qt::SkipEmptyParts);
    if (paths.isEmpty())
        paths << QDir::homePath() + "/.ladspa" << "/usr/local/lib/ladspa" << "/usr/lib/ladspa"
              << "/usr/lib64/ladspa" << "/usr/local/lib64/ladspa";
    QStringList files;
    for (const auto &dir : std::as_const(paths))
        for (const auto &file : QDir(dir).entryInfoList({"*.so"}, QDir::Files | QDir::Readable))
            if (file.fileName() != "voice.so" && !files.contains(file.canonicalFilePath()))
                files << file.canonicalFilePath();
    return files;
}

Port parameter(ladspa::Hint hint) {
    Port p;
    const int flags = hint.flags;
    const float scale = (flags & 8) ? Rate : 1;
    p.toggle = flags & 4;
    p.logarithmic = flags & 16;
    p.integer = flags & 32;
    p.minimum = flags & 1 ? hint.lower * scale : (p.toggle ? 0 : -100);
    p.maximum = flags & 2 ? hint.upper * scale : (p.toggle ? 1 : 100);
    auto interp = [&](float t) {
        if (p.logarithmic && p.minimum > 0 && p.maximum > 0)
            return std::exp((1 - t) * std::log(p.minimum) + t * std::log(p.maximum));
        return (1 - t) * p.minimum + t * p.maximum;
    };
    switch (flags & 0x3c0) {
    case 0x40:
        p.initial = p.minimum;
        break;
    case 0x80:
        p.initial = interp(.25f);
        break;
    case 0xc0:
        p.initial = interp(.5f);
        break;
    case 0x100:
        p.initial = interp(.75f);
        break;
    case 0x140:
        p.initial = p.maximum;
        break;
    case 0x240:
        p.initial = 1;
        break;
    case 0x280:
        p.initial = 100;
        break;
    case 0x2c0:
        p.initial = 440;
        break;
    }
    if (!(flags & 2))
        p.maximum = std::max(p.initial, p.maximum);
    return p;
}

std::vector<Description> ladspaPlugins(const QString &file) {
    std::vector<Description> result;
    auto lib = std::make_shared<QLibrary>(file);
    auto get =
        reinterpret_cast<const ladspa::Descriptor *(*)(unsigned long)>(lib->resolve("ladspa_descriptor"));
    if (!get)
        return result;
    for (int index = 0; index < 4096; ++index) {
        auto *plugin = get(index);
        if (!plugin)
            break;
        if (!plugin->label || !plugin->name || !plugin->ports || !plugin->names || !plugin->hints ||
            !plugin->create || !plugin->connect || !plugin->run || !plugin->destroy ||
            plugin->count > MaxPorts)
            continue;
        Description d;
        d.library = lib;
        d.ladspa = plugin;
        d.id = "ladspa:" + QString::number(plugin->id) + ":" + QString::fromUtf8(plugin->label);
        d.format = "LADSPA";
        d.name = QString::fromUtf8(plugin->name);
        unsigned outputs = 0;
        for (unsigned i = 0; i < plugin->count; ++i) {
            const auto flags = plugin->ports[i];
            Port port;
            if (flags & ladspa::audio) {
                port.kind = Port::Audio;
                ++((flags & ladspa::input) ? d.channels : outputs);
            } else if (flags & ladspa::control) {
                port = parameter(plugin->hints[i]);
                if (!std::isfinite(port.minimum) || !std::isfinite(port.maximum) ||
                    port.maximum < port.minimum)
                    break;
                port.kind = Port::Control;
                port.name = QString::fromUtf8(plugin->names[i]);
                port.symbol = QString::number(i);
            } else
                break;
            port.input = flags & ladspa::input;
            d.ports.push_back(std::move(port));
        }
        if (d.channels && d.channels <= 2 && d.channels == outputs && d.ports.size() == plugin->count)
            result.push_back(std::move(d));
    }
    return result;
}
} // namespace

float Port::value(const QJsonObject &params) const {
    auto candidate = static_cast<float>(params[symbol].toDouble(initial));
    if (!std::isfinite(candidate))
        candidate = initial;
    if (integer || toggle)
        candidate = std::round(candidate);
    return std::clamp(candidate, minimum, maximum);
}

QJsonObject Description::json() const {
    QJsonArray list;
    for (const auto &p : ports) {
        if (p.kind == Port::Control && p.input)
            list.append(QJsonObject{{"symbol", p.symbol},
                                    {"name", p.name},
                                    {"min", p.minimum},
                                    {"max", p.maximum},
                                    {"default", p.value({})},
                                    {"toggle", p.toggle},
                                    {"integer", p.integer},
                                    {"log", p.logarithmic},
                                    {"choices", p.choices}});
    }
    return {{"id", id}, {"name", name}, {"format", format}, {"editor", !uiFile.isEmpty()}, {"params", list}};
}

Description lookup(const QString &id) {
    if (id.startsWith("lv2:")) {
        auto key = uri(id.mid(4).toUtf8().constData());
        if (key)
            return describe(lilv_plugins_get_by_uri(lilv_world_get_all_plugins(world()), key.get()));
    } else if (id.startsWith("ladspa:")) {
        for (const auto &file : ladspaFiles())
            for (const auto &effect : ladspaPlugins(file))
                if (id == effect.id)
                    return effect;
    }
    return {};
}
QJsonArray scanLadspa(const QString &path) {
    QJsonArray array;
    if (ladspaFiles().contains(path))
        for (const auto &effect : ladspaPlugins(path))
            array.append(effect.json());
    return array;
}
QJsonArray scan() {
    QJsonArray result;
    auto plugins = lilv_world_get_all_plugins(world());
    LILV_FOREACH(plugins, i, plugins) {
        auto d = describe(lilv_plugins_get(plugins, i));
        if (!d.id.isEmpty())
            result.append(d.json());
    }
    // Reading a LADSPA descriptor runs third-party native code. Isolate every
    // library so a faulty descriptor cannot terminate the picker.
    QSet<QString> seen;
    for (const auto &file : ladspaFiles()) {
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--ladspa", file});
        if (!child.waitForFinished(3000)) {
            child.kill();
            child.waitForFinished();
            continue;
        }
        if (child.exitStatus() != QProcess::NormalExit || child.exitCode())
            continue;
        for (auto entry : QJsonDocument::fromJson(child.readAllStandardOutput()).array()) {
            auto id = entry.toObject().value("id").toString();
            if (!id.isEmpty() && !seen.contains(id)) {
                result.append(entry);
                seen.insert(id);
            }
        }
    }
    return result;
}
} // namespace Effects
