#pragma once

#include "effect_catalog.h"

#include <atomic>
#include <array>
#include <map>
#include <mutex>
#include <lv2/atom/atom.h>
#include <lv2/urid/urid.h>

namespace Effects {
// DSP and native editors live in different processes. Assign a repeatable
// integer for each URI, even if the two sides register them in different order.
class Urids {
    std::map<uint32_t, QByteArray> values;
    std::mutex lock;
    LV2_URID_Map map{this,
                     [](void *self, const char *value) { return static_cast<Urids *>(self)->id(value); }};
    LV2_URID_Unmap unmap{this, [](void *self, uint32_t id) -> const char * {
                             auto &table = *static_cast<Urids *>(self);
                             std::lock_guard<std::mutex> guard(table.lock);
                             auto it = table.values.find(id);
                             return it == table.values.end() ? nullptr : it->second.constData();
                         }};

public:
    LV2_Feature mapFeature{LV2_URID__map, &map}, unmapFeature{LV2_URID__unmap, &unmap};
    uint32_t id(const char *text);
};

// Private per-insert feedback. The editor reads meters and Atom events, and
// sends only Atom events here. Scalar edits always go through the saved profile.
struct Messages {
    struct Packet {
        uint32_t port, bytes;
        alignas(8) char data[AtomBytes];
    };
    static constexpr unsigned Capacity = 4;
    Packet packets[Capacity];
    std::atomic<unsigned> read{0}, write{0};
    void push(unsigned port, const void *data, size_t bytes);
    template <class Consumer> void drain(Consumer consume) {
        auto r = read.load(std::memory_order_relaxed);
        const unsigned end = write.load(std::memory_order_acquire);
        for (unsigned i = 0; r != end && i < Capacity; ++r, ++i) {
            const auto &packet = packets[r % Capacity];
            if (packet.bytes <= AtomBytes && packet.bytes >= sizeof(LV2_Atom))
                consume(packet.port, packet.data, packet.bytes);
        }
        read.store(r, std::memory_order_release);
    }
};
struct Feedback {
    std::atomic<float> ports[MaxPorts]{};
    Messages toDsp, toEditor;
    std::atomic<unsigned> lease{0};
};
static_assert(std::atomic<float>::is_always_lock_free && std::atomic<unsigned>::is_always_lock_free);

class Bridge {
    QByteArray name;
    bool owner = false;
    int fd = -1;

public:
    Feedback *data = nullptr;
    Bridge(const QString &uid, bool create);
    Bridge(const Bridge &) = delete;
    ~Bridge();
    bool connected() const;
};

class Insert {
    struct Engine;
    std::unique_ptr<Engine> engine;

public:
    Insert(const QString &id, const QString &uid);
    ~Insert();
    bool valid() const;
    bool failed() const;
    void update(const QJsonObject &params);
    void process(float *left, float *right, unsigned frames) noexcept;
};
} // namespace Effects
