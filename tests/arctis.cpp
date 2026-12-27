// Pure packet and daemon fixtures. No HID devices or session bus required.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/helpers/arctis.h"
#include <QJsonDocument>
#include <cassert>

using namespace Arctis;

namespace {
const Model &device(int pid) {
    const auto *m = model(0x1038, pid);
    assert(m);
    return *m;
}

void mapping() {
    assert(!model(0x3329, 0x227e));
    for (int other : {0, 0x12b4, 0x1261, 0x12c0, 0x2217, 0x2203, 0x227f, 0x12cb, 0x230c, 0x231a, 0xffff})
        assert(!model(0x1038, other));

    struct Fixture {
        QList<int> ids;
        int command, events, size;
        const char *request;
        bool battery, mute;
    };
    const Fixture cases[] = {
        {{0x12b3, 0x12b6, 0x12d0, 0x12d2}, 3, -1, 31, "0612", true, true},
        {{0x1260, 0x12ad}, 5, -1, 31, "0614", true, true},
        {{0x220e, 0x2236, 0x2212, 0x2216}, 3, 3, 65, "00b0", true, false},
        {{0x12c2}, 2, -1, 65, "0020", false, true},
        {{0x1290}, 0, -1, 33, "0040aa", true, false},
        {{0x2269, 0x226d, 0x230a, 0x2317}, 3, 5, 65, "00b0", true, true},
        {{0x12f2, 0x12f6, 0x2232, 0x2253, 0x2264, 0x2202, 0x227a, 0x223a, 0x2206, 0x2258, 0x220a},
         3, 5, 65, "00b0", true, false},
        {{0x227e, 0x229e, 0x2298, 0x22a1, 0x22a5, 0x22ad, 0x22a7, 0x22ab, 0x22a9},
         3, 5, 65, "00b0", true, true},
        {{0x12e0, 0x12e5, 0x225d}, 4, 4, 64, "06b0", true, true},
        {{0x2244, 0x2270, 0x2272, 0x2290}, 3, 3, 64, "01b0", true, true},
    };
    int count = 0;
    for (const auto &test : cases) {
        for (int pid : test.ids) {
            const auto &m = device(pid);
            assert(m.commandInterface == test.command && m.eventInterface == test.events);
            assert(m.mute == test.mute && m.battery == test.battery);
            assert(m.buds == (pid == 0x230a || pid == 0x2317));
            assert(queries(m).first() == QByteArray::fromHex(test.request).leftJustified(test.size, 0));
            assert(queries(m, false, false).isEmpty());
            assert(queries(m, true, false).isEmpty() == !test.battery);
            assert(queries(m, false, true).isEmpty() == !test.mute);
            ++count;
        }
    }
    for (int pid = 1; pid <= 0xffff; ++pid)
        if (model(0x1038, pid)) --count;
    assert(count == 0);
}

Status snapshot(int pid, const char *hex) {
    Status s;
    const auto &m = device(pid);
    const auto query = queries(m).first();
    const auto packet = QByteArray::fromHex(hex);
    assert(!reply(m, query, {}, s));
    assert(!reply(m, {}, packet, s));
    assert(!reply(m, query, packet.left(2), s));
    assert(reply(m, query, packet, s));
    return s;
}

void legacy() {
    auto s = snapshot(0x12b6, "0612032001");
    assert(s.connected == true && s.level == 32 && s.muted == true);
    s = snapshot(0x12b6, "0612010000");
    assert(s.connected == false && !s.level && !s.muted);
    s = snapshot(0x12b6, "061203ffff");
    assert(s.connected == true && !s.level && !s.muted);

    const auto &seven = device(0x12ad);
    const auto q = queries(seven);
    assert(q.size() == 3 && q[1][1] == 0x18 && q[2][1] == 0x30);
    assert(queries(seven, true, false) == q.mid(0, 2));
    assert(queries(seven, false, true) == QList<QByteArray>({q[0], q[2]}));
    s = {};
    assert(reply(seven, q[2], QByteArray::fromHex("063000"), s) && !s.muted);
    assert(reply(seven, q[0], QByteArray::fromHex("061403"), s));
    assert(!reply(seven, q[2], QByteArray::fromHex("061850"), s));
    assert(reply(seven, q[1], QByteArray::fromHex("061850"), s) && s.level == 80);
    assert(reply(seven, q[2], QByteArray::fromHex("063001"), s) && s.muted == true);
    assert(reply(seven, q[0], QByteArray::fromHex("061401"), s) && !s.muted && !s.level);
    assert(!event(seven, QByteArray::fromHex("063000"), s));

    const auto &nine = device(0x12c2);
    const auto table = QByteArray::fromHex("01010ba80001").leftJustified(64, 0);
    assert(reply(nine, queries(nine).first(), table, s) && s.muted == true && !s.level);
    assert(reply(nine, queries(nine).first(), QByteArray(1, 0) + table, s) && s.muted == true);
    assert(!reply(nine, queries(nine).first(), table.left(63), s));
    const auto &pro = device(0x1290);
    for (int i = 0; i <= 4; ++i) {
        s = {};
        QByteArray battery(32, 0);
        battery[0] = char(i);
        assert(reply(pro, queries(pro).first(), battery, s));
        assert(s.level == i * 25 && !s.dock && !s.muted && !s.connected);
    }
}

void nova() {
    for (int pid : {0x220e, 0x2212, 0x2216, 0x12f6, 0x220a, 0x2202}) {
        const auto &m = device(pid);
        auto s = snapshot(pid, "b0030203");
        assert(s.connected == true && s.level == 50 && s.charging == false);
        assert(event(m, QByteArray::fromHex("00b703"), s) && s.level == 75);
        assert(event(m, QByteArray::fromHex("bb01"), s) && s.charging == true && !s.muted);
        assert(event(m, QByteArray::fromHex("b705"), s) && !s.level);
        assert(event(m, QByteArray::fromHex("b902"), s) && s.connected == false && !s.charging);
        assert(!event(m, QByteArray::fromHex("b703"), s) && !s.level);
    }
    auto s = snapshot(0x2232, "b0030063036432");
    assert(s.level == 99 && s.charging == false && !s.muted);
    assert(!event(device(0x2232), QByteArray::fromHex("ae01"), s)); // LED brightness
    const auto &nova3 = device(0x226d);
    s = snapshot(0x226d, "00b003005b010000");
    assert(s.level == 91 && s.charging == true && !s.muted);
    const auto q = queries(nova3, false, true);
    assert(q.size() == 2 && q[1][1] == 0x52);
    assert(reply(nova3, q[1], QByteArray::fromHex("00520001"), s) && s.muted == true);
    assert(event(nova3, QByteArray::fromHex("520100"), s) && s.muted == false);

    const auto &gen2 = device(0x22a1);
    s = snapshot(0x22a1, "b0036403636400000100");
    assert(s.level == 100 && s.muted == false);
    assert(event(gen2, QByteArray::fromHex("520001"), s) && s.muted == true);
    assert(!event(gen2, QByteArray::fromHex("5200"), s) && s.muted == true);
    assert(event(gen2, QByteArray::fromHex("5200ff"), s) && !s.muted);
    assert(event(gen2, QByteArray::fromHex("b700"), s) && !s.level);
    assert(event(gen2, QByteArray::fromHex("b902"), s));
    assert(!event(gen2, QByteArray::fromHex("520000"), s) && !s.muted);
}

void stations() {
    for (int pid : {0x12e0, 0x12e5, 0x225d}) {
        const auto &pro = device(pid);
        auto s = snapshot(pid, "06b0 00000100 07080101 00010001 0802");
        assert(s.connected == true && s.level == 87 && s.dock == 100 && s.muted == true && s.charging == true);
        assert(!event(pro, QByteArray::fromHex("06bb00"), s));
        assert(event(pro, QByteArray::fromHex("06b7010304"), s));
        assert(s.level == 12 && s.dock == 37 && s.charging == false);
        assert(event(pro, QByteArray::fromHex("06b7010004"), s) && s.level == 12 && !s.dock);
        assert(event(pro, QByteArray::fromHex("06b7010904"), s) && s.level == 12 && !s.dock);
        assert(event(pro, QByteArray::fromHex("06b7ff0804"), s) && !s.level && !s.dock);
        assert(event(pro, QByteArray::fromHex("06b7000104"), s) && s.level == 0 && s.dock == 12);
        assert(event(pro, QByteArray::fromHex("06b5000004"), s) && !s.level && !s.dock && !s.muted);
        assert(!event(pro, QByteArray::fromHex("06b7010804"), s) && !s.dock);
        assert(event(pro, QByteArray::fromHex("06b5000008"), s) && !s.level && !s.dock);
    }
    for (int pid : {0x2244, 0x2270, 0x2272, 0x2290}) {
        const auto &elite = device(pid);
        auto s = snapshot(pid, "01b0 00000100 1f640100 00010001 0808");
        assert(s.level == 31 && s.dock == 100 && s.charging == false && s.muted == false);
        assert(!reply(elite, queries(elite).first(), QByteArray::fromHex("01bb01"), s));
        assert(event(elite, QByteArray::fromHex("01bb01"), s) && s.muted == true && s.dock == 100);
        assert(!event(elite, QByteArray::fromHex("06bb00"), s) && s.muted == true);
        const auto poll = [&](const char *hex) {
            return reply(elite, queries(elite).first(), QByteArray::fromHex(hex), s);
        };
        assert(poll("01b0 00000100 1f000100 00010001 0808") && s.level == 31 && !s.dock);
        assert(event(elite, QByteArray::fromHex("01b72a6502"), s) && s.level == 42 && !s.dock);
        assert(event(elite, QByteArray::fromHex("01b72a4902"), s));
        assert(s.level == 42 && s.dock == 73 && s.charging == true);
        assert(event(elite, QByteArray::fromHex("01b72aff02"), s) && s.level == 42 && !s.dock);
        assert(event(elite, QByteArray::fromHex("01b5000004"), s) && !s.level && !s.dock && !s.muted);
        assert(poll("01b0 00000100 1f640100 00010001 0808") && s.dock == 100);
        assert(poll("01b0 00000100 1f640100 00010001 0408") && !s.level && !s.dock && !s.muted);
    }
}

void gameBuds() {
    const auto &m = device(0x2317);
    auto s = snapshot(0x2317, "b001010303482d");
    assert(s.connected == true && s.left == 72 && s.right == 45 && !s.level && !s.muted);
    assert(event(m, QByteArray::fromHex("bb01"), s) && s.muted == true);
    assert(reply(m, queries(m).first(), QByteArray::fromHex("b001010303482d"), s) && s.muted == true);
    assert(event(m, QByteArray::fromHex("b500000302"), s) && s.left == 72 && !s.right);
    assert(event(m, QByteArray::fromHex("b70064"), s) && s.left == 0 && !s.right);
    assert(event(m, QByteArray::fromHex("b500000202"), s) && s.connected == false && !s.muted);
    assert(!event(m, QByteArray::fromHex("bb00"), s));
    assert(event(m, QByteArray::fromHex("b500000203"), s) && !s.muted);
    assert(event(m, QByteArray::fromHex("b75010"), s) && !s.left && s.right == 16);
}

void manager() {
    auto json = [](const char *text) { return QJsonDocument::fromJson(text).object(); };
    Status s;
    struct Switch {
        int pid;
        const char *radio, *online, *mute;
    };
    const Switch switches[] = {
        {0x12b3, "connection_status", "CONNECTED", "mic_mute_status"},
        {0x1260, "connection", "CONNECTED", "mic_muted"},
        {0x12c2, "rf_status", "CONNECTED", "mic_mute"},
        {0x2269, "radio_connection_status", "PAIRED_CONNECTED", "mic_mute_state"},
        {0x227e, "radio_connection_status", "PAIRED_CONNECTED", "mic_mute"},
        {0x2244, "radio_connection_status", "PAIRED_CONNECTED", "mic_muted"},
    };
    for (const auto &test : switches) {
        const auto &m = device(test.pid);
        QJsonObject fields{{test.radio, QJsonObject{{"value", test.online}}},
                           {test.mute, QJsonObject{{"value", 0}}}};
        assert(lamStatus(m, {{"headset", fields}}, s));
        assert(s.connected == true && s.muted == false);
        fields[test.radio] = QJsonObject{{"value", "UNKNOWN"}};
        assert(!lamStatus(m, {{"headset", fields}}, s) && !s.muted);
    }
    // Manager values have already gone through the 25% step conversion.
    assert(lamStatus(device(0x220e), json(R"({"headset":{
        "connection_status":{"value":"PAIRED_CONNECTED"},"mic_muted":{"value":0},
        "battery_level":{"role":"battery_headset","value":75}}})"), s));
    assert(s.level == 75 && !s.muted);
    assert(lamStatus(device(0x1290), json(R"({"headset":{
        "charger_batt_level":{"role":"battery_dock","value":100},
        "battery_level":{"role":"battery_headset","value":0}}})"), s));
    assert(s.level == 0 && !s.dock && !s.muted);
    assert(lamStatus(device(0x2232), json(R"({"headset":{
        "radio_connection_status":{"value":"PAIRED_CONNECTED"},"muted_mic_brightness":{"value":0},
        "battery_status":{"role":"battery_headset","value":19}}})"), s));
    assert(s.level == 19 && !s.muted);
    const auto &pro = device(0x12e0);
    assert(lamStatus(pro, json(R"({
        "wireless":{"radio_connection_status":{"value":"PAIRED_CONNECTED"}},
        "headset":{"headset_batt_level":{"role":"battery_headset","value":87},
                   "charger_batt_level":{"role":"battery_dock","value":100},
                   "headset_batt_status":{"value":"CHARGING"},"home_screen_mic_mute":{"value":0}},
        "mic":{"mic_muted":{"value":1}}})"), s));
    assert(s.level == 87 && s.dock == 100 && s.muted == true && s.charging == true);
    assert(lamStatus(pro, json(R"({"wireless":{"radio_connection_status":{"value":"PAIRED_NOT_CONNECTED"}},
                          "headset":{"headset_batt_level":{"role":"battery_headset","value":87},
                                     "charger_batt_level":{"role":"battery_dock","value":100}},
                          "mic":{"mic_muted":{"value":0}}})"), s));
    assert(s.connected == false && !s.level && !s.dock && !s.muted);
    assert(!lamStatus(pro, json(R"({"headset":{"charger_batt_level":{"role":"battery_dock","value":90}},
                          "mic":{"mic_muted":{"value":0}}})"), s));
    assert(!s.muted && !s.level && !s.dock);
    for (int pid : {0x12e5, 0x2244, 0x2290}) {
        const auto &m = device(pid);
        QJsonObject fields{{"radio_connection_status", QJsonObject{{"value", "PAIRED_CONNECTED"}}},
                           {"headset_batt_level", QJsonObject{{"role", "battery_headset"}, {"value", 87}}}};
        const auto read = [&] { return lamStatus(m, {{"headset", fields}}, s); };
        const auto slot = [&](QJsonValue value) {
            fields["charger_batt_level"] = QJsonObject{{"role", "battery_dock"}, {"value", value}};
            return read();
        };
        assert(slot(62) && s.level == 87 && s.dock == 62);
        assert(slot(0) && s.level == 87 && !s.dock);
        assert(slot(101) && s.level == 87 && !s.dock);
        assert(slot("62") && s.level == 87 && !s.dock);
        assert(slot(100) && s.dock == 100);
        fields.remove("charger_batt_level");
        assert(read() && s.level == 87 && !s.dock);
        fields.remove("headset_batt_level");
        assert(!slot(100) && !s.level && !s.dock);
    }
    assert(lamStatus(device(0x230a), json(R"({"headset":{
        "left_connect_status":{"value":3},"right_connect_status":{"value":3},
        "left_battery_level":{"role":"battery_left","value":72},
        "right_battery_level":{"role":"battery_right","value":45},"mic_mute":{"value":0}},
        "case":{"battery_level":{"role":"battery_case","value":80}}})"), s));
    assert(s.left == 72 && s.right == 45 && !s.level && s.muted == false);
    assert(!lamStatus(device(0x12c2), json(R"({"headset":{
        "rf_status":{"value":"CONNECTED"},"mic_mute":{"value":2}}})"), s));
    assert(!s.muted);
    assert(!lamStatus(pro, {}, s));
}
} // namespace

int main() {
    mapping();
    legacy();
    nova();
    stations();
    gameBuds();
    manager();
}
