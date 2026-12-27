#pragma once

#include <QByteArray>
#include <QList>
#include <optional>

namespace Maxwell {
enum class Query { Mute, Battery, ReceiverVersion };

inline std::optional<bool> wireless(int vendor, int product) {
    if (vendor != 0x3329) return {};
    switch (product) {
    case 0x4b18: case 0x4b19: case 0x4b28: case 0x4b29: case 0x4ba8: case 0x4ba9:
        return true;
    case 0x4b1a: case 0x4b1e: case 0x4b2a: case 0x4b2e:
        return false;
    default: return {};
    }
}

// The battery report contains no reliable charging flag. A direct USB
// interface is evidence of power, even when playback is on the receiver.
// Receivers can have all-zero serials, so require an unambiguous model pair.
inline bool usbPowered(int product, const QList<int> &attached) {
    const auto usbProduct = [](int receiver) {
        switch (receiver) {
        case 0x4b18: return 0x4b1e;
        case 0x4b19: return 0x4b1a;
        case 0x4b28: case 0x4ba8: return 0x4b2e;
        case 0x4b29: case 0x4ba9: return 0x4b2a;
        default: return 0;
        }
    };
    const auto cable = usbProduct(product);
    if (!cable) return wireless(0x3329, product) == false;
    if (attached.count(cable) != 1 || !attached.contains(product)) return false;
    int receivers = 0;
    for (const auto id : attached)
        if (usbProduct(id) == cable) ++receivers;
    return receivers == 1;
}

// Firmware version is a local read on the receiver, even when its radio
// cannot reach the headset. Battery and mute use the routed address.
inline QByteArray request(Query query, bool dongle) {
    const auto frame = QByteArray::fromHex(query == Query::Mute ? "055a040001092200" :
                                           query == Query::Battery ? "055a0300d60c00" : "055a0300071c00");
    QByteArray report(62, 0);
    report[0] = 6;
    report[1] = char(frame.size());
    report[2] = dongle && query != Query::ReceiverVersion ? char(0x80) : 0;
    report.replace(3, frame.size(), frame);
    return report;
}

inline std::optional<int> parseFrame(Query query, QByteArrayView frame) {
    if (query == Query::Mute) {
        if (frame.size() != 10 || !frame.startsWith(QByteArray::fromHex("055b060001092200"))) return {};
        const int value = quint8(frame[9]);
        if (value == 0 || value == 255) return value == 0;
    } else if (query == Query::Battery) {
        // Ignore the synchronous ACK. The level arrives in a later notification.
        if (frame.size() == 9 && frame.startsWith(QByteArray::fromHex("055d0500d60c00")) && quint8(frame[8]) <= 100)
            return quint8(frame[8]);
    }
    return {};
}

// A HID chunk can split a RACE frame or carry several (e.g. ACK + level).
// Each query gets a fresh assembly buffer, never shared across transactions.
class Response {
  public:
    explicit Response(Query query) : query(query) {}
    std::optional<int> feed(const QByteArray &report) {
        if (report.size() < 3 || report[0] != 7) return {};
        const int count = quint8(report[1]);
        if (count > 59 || count > report.size() - 3) {
            buffer.clear();
            return {};
        }
        buffer.append(report.constData() + 3, count);
        while (buffer.size() >= 4) {
            const int size = 4 + quint8(buffer[2]) + 256 * quint8(buffer[3]);
            if (buffer[0] != 5 || size < 6 || size > 512) {
                buffer.clear();
                break;
            }
            if (buffer.size() < size) break;
            const auto result = parseFrame(query, QByteArrayView(buffer).first(size));
            buffer.remove(0, size);
            if (result) return result;
        }
        return {};
    }
  private:
    Query query;
    QByteArray buffer;
};
} // namespace Maxwell
