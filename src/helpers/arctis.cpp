#include "arctis.h"

namespace Arctis {
namespace {
using P = Protocol;

// Wire layouts and operational PIDs from Linux-Arctis-Manager 3.0.0-rc1,
// daemon/device-configs. RX, bootloader, charging case, and wired-only
// products have no corresponding headset status request.
struct Family {
    Model model;
    int products[9];
};
constexpr Family families[] = {
    {{"Arctis 1 Wireless", 3, -1, true, true, false, P::One}, {0x12b3, 0x12b6, 0x12d0, 0x12d2}},
    {{"Arctis 7", 5, -1, true, true, false, P::Seven}, {0x1260, 0x12ad}},
    {{"Arctis 7+", 3, 3, true, false, false, P::Steps}, {0x220e, 0x2236}},
    {{"Arctis 7P+", 3, 3, true, false, false, P::Steps}, {0x2212}},
    {{"Arctis 7X+", 3, 3, true, false, false, P::Steps}, {0x2216}},
    {{"Arctis 9", 2, -1, false, true, false, P::Nine}, {0x12c2}},
    {{"Arctis Pro Wireless", 0, -1, true, false, false, P::Pro}, {0x1290}},
    {{"Arctis Nova 3 Wireless", 3, 5, true, true, false, P::Nova3}, {0x2269, 0x226d}},
    {{"Arctis Nova 4", 3, 5, true, false, false, P::Steps}, {0x12f2, 0x12f6}},
    {{"Arctis Nova 5 Wireless", 3, 5, true, false, false, P::Percent}, {0x2232, 0x2253, 0x2264}},
    {{"Arctis Nova 7", 3, 5, true, false, false, P::Steps}, {0x2202, 0x227a, 0x223a, 0x2206, 0x2258}},
    {{"Arctis Nova 7P", 3, 5, true, false, false, P::Steps}, {0x220a}},
    {{"Arctis Nova 7 Gen 2", 3, 5, true, true, false, P::Gen2},
     {0x227e, 0x229e, 0x2298, 0x22a1, 0x22a5, 0x22ad, 0x22a7, 0x22ab, 0x22a9}},
    {{"Arctis Nova Pro Wireless", 4, 4, true, true, false, P::NovaPro}, {0x12e0, 0x12e5, 0x225d}},
    {{"Arctis Nova Elite", 3, 3, true, true, false, P::Elite}, {0x2244, 0x2270, 0x2272}},
    {{"Arctis Nova Pro Omni", 3, 3, true, true, false, P::Elite}, {0x2290}},
    {{"Arctis GameBuds", 3, 5, true, true, true, P::Buds}, {0x230a, 0x2317}},
};

bool station(P p) { return p == P::NovaPro || p == P::Elite; }

int reportId(P p) {
    if (p == P::One || p == P::Seven || p == P::NovaPro) return 6;
    return p == P::Elite ? 1 : 0;
}

// hidraw needs an ID byte on writes even when reads have no report ID.
QByteArray request(P p, int command) {
    int size = station(p) ? 64 : 65;
    if (p == P::One || p == P::Seven) size = 31;
    if (p == P::Pro) size = 33;
    QByteArray data(size, 0);
    data[0] = char(reportId(p));
    data[1] = char(command);
    if (p == P::Pro) data[2] = char(0xaa);
    return data;
}

// Return the command and its payload. Numbered interfaces must match the ID.
QByteArrayView message(P p, const QByteArray &packet) {
    if (packet.isEmpty()) return {};
    const int id = reportId(p);
    if (quint8(packet[0]) == id) return QByteArrayView(packet).sliced(1);
    return id == 0 ? QByteArrayView(packet) : QByteArrayView{};
}

std::optional<int> percent(P p, int raw) {
    if (raw < 0) return {};
    switch (p) {
    case P::Steps:
    case P::Pro:
        if (raw <= 4) return raw * 25;
        break;
    case P::NovaPro:
        if (raw <= 8) return raw * 100 / 8;
        break;
    default:
        if (raw <= 100 && (p != P::Gen2 || raw > 0)) return raw;
    }
    return {};
}

void stationLevels(Status &s, P scale, int headset, int dock) {
    s.level = percent(scale, headset);
    // There is no separate slot-presence flag. Zero cannot distinguish
    // an empty slot from a flat spare. Never publish the spare alone.
    s.dock = s.level && dock > 0 ? percent(scale, dock) : std::nullopt;
}

std::optional<bool> charging(P p, int raw) {
    if (station(p)) {
        if (raw == 2 || raw == 4 || raw == 8) return raw == 2;
    } else if (raw >= 1 && raw <= 3) {
        return raw == 1;
    }
    return {};
}

std::optional<bool> mic(int value) {
    if (value == 0 || value == 1) return value == 1;
    return {};
}

bool radio(Status &s, P p, int value) {
    if (station(p)) {
        if (value != 1 && value != 2 && value != 4 && value != 8) return false;
    } else if (p == P::One || p == P::Seven) {
        if (value != 1 && value != 3) return false;
    } else if (p == P::Nine) {
        if (value != 0 && value != 1) return false;
    } else if (value < 0 || value > 3) {
        return false;
    }
    const bool online = value == (station(p) ? 8 : p == P::Nine ? 1 : 3);
    if (!online || s.connected != true) s = {};
    s.connected = online;
    return true;
}

bool buds(Status &s, int left, int right) {
    if (left < 0 || left > 3 || right < 0 || right > 3) return false;
    s.leftConnected = left == 3;
    s.rightConnected = right == 3;
    if (left != 3) s.left.reset();
    if (right != 3) s.right.reset();
    s.connected = left == 3 || right == 3;
    if (s.connected == false) s.muted.reset();
    return true;
}

void budLevels(Status &s, int left, int right) {
    s.left = s.leftConnected == true ? percent(P::Buds, left) : std::nullopt;
    s.right = s.rightConnected == true ? percent(P::Buds, right) : std::nullopt;
}

} // namespace

const Model *model(int vid, int pid) {
    if (vid != 0x1038 || pid <= 0) return nullptr;
    for (const auto &family : families)
        for (int id : family.products)
            if (id == pid) return &family.model;
    return nullptr;
}

QList<QByteArray> queries(const Model &m, bool battery, bool mute) {
    battery &= m.battery;
    mute &= m.mute;
    if (!battery && !mute) return {};
    const P p = m.protocol;
    switch (p) {
    case P::One: return {request(p, 0x12)};
    case P::Seven: {
        QList<QByteArray> result{request(p, 0x14)};
        if (battery) result.append(request(p, 0x18));
        if (mute) result.append(request(p, 0x30));
        return result;
    }
    case P::Nine: return {request(p, 0x20)};
    case P::Pro: return {request(p, 0x40)};
    case P::Nova3:
        if (mute) return {request(p, 0xb0), request(p, 0x52)};
        break;
    default: break;
    }
    return {request(p, 0xb0)};
}

bool reply(const Model &m, const QByteArray &query, const QByteArray &packet, Status &s) {
    const P p = m.protocol;
    if (!queries(m).contains(query)) return false;

    // These two families don't echo a command, so require the full report.
    if (p == P::Pro) {
        if (packet.size() != 32) return false;
        const auto level = percent(p, quint8(packet[0]));
        if (!level) return false;
        s.level = level;
        return true;
    }
    if (p == P::Nine) {
        // The battery fields are ADC readings without a documented scale.
        const int start = packet.size() == 65 && packet[0] == 0 ? 1 : 0;
        if (packet.size() != 64 + start || !radio(s, p, quint8(packet[start + 1]))) return false;
        if (s.connected == true) s.muted = mic(quint8(packet[start + 5]));
        return true;
    }

    const auto msg = message(p, packet);
    if (msg.size() < 2 || msg[0] != query[1]) return false;
    const auto byte = [&](int i) { return quint8(msg[i]); };
    if (p == P::One) {
        if (msg.size() < 4 || !radio(s, p, byte(1))) return false;
        if (s.connected == true) {
            s.level = percent(p, byte(2));
            s.muted = mic(byte(3));
        }
    } else if (p == P::Seven) {
        if (byte(0) == 0x14) return radio(s, p, byte(1));
        if (s.connected != true) return true;
        if (byte(0) == 0x18) s.level = percent(p, byte(1));
        else s.muted = mic(byte(1));
    } else if (p == P::Buds) {
        if (msg.size() < 7 || !buds(s, byte(3), byte(4))) return false;
        budLevels(s, byte(5), byte(6));
        // GameBuds report their mic only in a separate 0xbb notification.
    } else if (station(p)) {
        if (msg.size() < 15 || !radio(s, p, byte(13))) return false;
        if (s.connected == true) {
            stationLevels(s, p, byte(5), byte(6));
            s.muted = mic(byte(8));
            s.charging = charging(p, byte(14));
        }
    } else if (byte(0) == 0x52) {
        if (msg.size() < 3) return false;
        if (s.connected == true) s.muted = mic(byte(2));
    } else {
        const int level = (p == P::Percent || p == P::Nova3) ? 3 : 2;
        if (msg.size() <= level + 1 || (p == P::Gen2 && msg.size() < 10)) return false;
        if (!radio(s, p, byte(1))) return false;
        if (s.connected == true) {
            s.level = percent(p, byte(level));
            s.charging = charging(p, byte(level + 1));
            if (p == P::Gen2) s.muted = mic(byte(9));
        }
    }
    return true;
}

bool event(const Model &m, const QByteArray &packet, Status &s) {
    if (m.eventInterface < 0) return false;
    const P p = m.protocol;
    const auto msg = message(p, packet);
    if (msg.size() < 2) return false;
    const auto byte = [&](int i) { return quint8(msg[i]); };
    const int command = byte(0);
    if (command == 0xb5 && p == P::Buds)
        return msg.size() >= 5 && buds(s, byte(3), byte(4));
    if (command == 0xb5 && station(p))
        return msg.size() >= 4 && radio(s, p, byte(3));
    if (command == 0xb9 && !station(p) && !m.buds)
        return radio(s, p, byte(1));
    if (s.connected != true) return false;

    if (command == 0xb7) {
        if (m.buds) {
            if (msg.size() < 3) return false;
            budLevels(s, byte(1), byte(2));
        } else if (station(p)) {
            if (msg.size() < 4) return false;
            stationLevels(s, p, byte(1), byte(2));
            s.charging = charging(p, byte(3));
        } else {
            s.level = percent(p, byte(1));
        }
    } else if (command == 0xbb && (p == P::Elite || m.buds)) {
        s.muted = mic(byte(1));
    } else if (command == 0x52 && (p == P::Gen2 || p == P::Nova3)) {
        if (msg.size() < 3) return false;
        s.muted = mic(byte(2));
    } else if (command == 0xbb && !station(p)) {
        s.charging = charging(p, byte(1));
    } else {
        return false;
    }
    return true;
}

bool lamStatus(const Model &m, const QJsonObject &status, Status &s) {
    // GetStatus is a complete snapshot. Its battery roles are already in
    // percent, while the switch field is specific to each protocol.
    s = {};
    QJsonObject fields, roles;
    for (const auto &category : status) {
        const auto entries = category.toObject();
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            const auto entry = it.value().toObject();
            const auto value = entry["value"];
            const auto role = entry["role"].toString();
            if (fields.contains(it.key()) || (!role.isEmpty() && roles.contains(role))) return false;
            fields.insert(it.key(), value);
            if (!role.isEmpty()) roles.insert(role, value);
        }
    }

    const P p = m.protocol;
    if (m.buds) {
        if (!buds(s, fields["left_connect_status"].toInt(-1), fields["right_connect_status"].toInt(-1)))
            return false;
        budLevels(s, roles["battery_left"].toInt(-1), roles["battery_right"].toInt(-1));
    } else if (p != P::Pro) {
        const char *key = "radio_connection_status";
        switch (p) {
        case P::One: key = "connection_status"; break;
        case P::Seven: key = "connection"; break;
        case P::Nine: key = "rf_status"; break;
        case P::Steps:
            // The 7+ uses a different field name from the Nova family.
            if (fields.contains("connection_status")) {
                if (fields.contains(key)) return false;
                key = "connection_status";
            }
            break;
        default: break;
        }
        const auto state = fields[key].toString();
        if (p == P::One || p == P::Seven || p == P::Nine) {
            if (state != "CONNECTED" && state != "DISCONNECTED") return false;
            s.connected = state == "CONNECTED";
        } else {
            if (state != "PAIRED_CONNECTED" && state != "PAIRED_NOT_CONNECTED" &&
                state != "NOT_PAIRED_SEARCHING" && state != "NOT_PAIRED_NOT_SEARCHING") return false;
            s.connected = state == "PAIRED_CONNECTED";
        }
    }
    if (s.connected == false) return true;
    if (m.battery && !m.buds) {
        const int level = roles["battery_headset"].toInt(-1);
        if (station(p)) stationLevels(s, P::Percent, level, roles["battery_dock"].toInt(-1));
        else s.level = percent(P::Percent, level);
        const auto charge = fields[p == P::NovaPro && fields.contains("headset_batt_status")
                                       ? "headset_batt_status" : "charging_status"].toString();
        if (charge == "CHARGING" || charge == "PLUGGED_IN_CHARGING") s.charging = true;
        if (charge == "CHARGED" || charge == "PLUGGED_IN_NOT_CHARGING" || charge == "DISCHARGING")
            s.charging = false;
    }
    if (m.mute) {
        switch (p) {
        case P::One: s.muted = mic(fields["mic_mute_status"].toInt(-1)); break;
        case P::Nova3: s.muted = mic(fields["mic_mute_state"].toInt(-1)); break;
        case P::Nine:
        case P::Gen2:
        case P::Buds: s.muted = mic(fields["mic_mute"].toInt(-1)); break;
        case P::Seven:
        case P::NovaPro:
        case P::Elite: s.muted = mic(fields["mic_muted"].toInt(-1)); break;
        default: break;
        }
    }
    return s.level || s.left || s.right || s.muted;
}

} // namespace Arctis
