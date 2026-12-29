#include "effect_host.h"

#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <lv2/atom/util.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Effects {
uint32_t Urids::id(const char *text) {
    uint32_t n = 2166136261u;
    for (auto p = reinterpret_cast<const unsigned char *>(text); *p; ++p)
        n = (n ^ *p) * 16777619u;
    std::lock_guard<std::mutex> guard(lock);
    auto [it, inserted] = values.try_emplace(n, text);
    return inserted || it->second == text ? n : 0;
}

void Messages::push(unsigned port, const void *data, size_t bytes) {
    const unsigned w = write.load(std::memory_order_relaxed);
    if (bytes > AtomBytes || w - read.load(std::memory_order_acquire) >= Capacity)
        return;
    auto &packet = packets[w % Capacity];
    packet.port = port;
    packet.bytes = bytes;
    std::memcpy(packet.data, data, bytes);
    write.store(w + 1, std::memory_order_release);
}

Bridge::Bridge(const QString &uid, bool create) {
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    static const QRegularExpression valid(QStringLiteral("\\A[a-f0-9]{32}\\z"));
    if (dir.isEmpty() || !valid.match(uid).hasMatch())
        return;
    name = QFile::encodeName(dir + "/audio-matrix-effect-" + uid);
    if (create)
        ::unlink(name);
    fd = ::open(name, O_RDWR | O_CLOEXEC | O_NOFOLLOW | (create ? O_CREAT | O_EXCL : 0), 0600);
    if (fd < 0)
        return;
    owner = create;
    struct stat stat{};
    if (::fstat(fd, &stat) || !S_ISREG(stat.st_mode) || stat.st_uid != ::getuid() ||
        (create ? ::ftruncate(fd, sizeof(Feedback)) : stat.st_size != sizeof(Feedback)))
        return;
    void *addr = ::mmap(nullptr, sizeof(Feedback), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (addr == MAP_FAILED)
        return;
    data = create ? new (addr) Feedback{} : static_cast<Feedback *>(addr);
}
bool Bridge::connected() const {
    struct stat stat{};
    return data && ::fstat(fd, &stat) == 0 && stat.st_nlink != 0;
}
Bridge::~Bridge() {
    if (owner && connected())
        ::unlink(name);
    if (data)
        ::munmap(data, sizeof(Feedback));
    if (fd >= 0)
        ::close(fd);
}

namespace {
constexpr unsigned BlockSize = 4096;
struct Instance {
    const ladspa::Descriptor *ladspa = nullptr;
    void *handle = nullptr;
    LilvInstance *lv2 = nullptr;
    std::vector<float> controls;
    alignas(64) float in[2][BlockSize]{}, out[2][BlockSize]{};
    struct AtomBuffer {
        alignas(8) char data[AtomBytes];
        LV2_Atom_Sequence &sequence() { return *reinterpret_cast<LV2_Atom_Sequence *>(data); }
    };
    struct Sequence {
        unsigned port;
        bool input;
        std::unique_ptr<AtomBuffer> buffer;
    };
    std::vector<Sequence> sequences;
    bool init(const Description &d, const LV2_Feature *const *features) {
        ladspa = d.ladspa;
        if (ladspa)
            handle = ladspa->create(ladspa, Rate);
        else if (d.lv2)
            lv2 = lilv_plugin_instantiate(d.lv2, Rate, features);
        if (!handle && !lv2)
            return false;
        controls.resize(d.ports.size());
        unsigned ni = 0, no = 0;
        for (unsigned i = 0; i < d.ports.size(); ++i) {
            const auto &port = d.ports[i];
            void *ptr = nullptr;
            if (port.kind == Port::Control) {
                controls[i] = port.value({});
                ptr = &controls[i];
            } else if (port.kind == Port::Audio) {
                ptr = port.input ? in[ni++] : out[no++];
            } else if (port.kind == Port::Sequence) {
                sequences.push_back({i, port.input, std::make_unique<AtomBuffer>()});
                ptr = sequences.back().buffer->data;
            }
            if (lv2)
                lilv_instance_connect_port(lv2, i, ptr);
            else
                ladspa->connect(handle, i, static_cast<float *>(ptr));
        }
        if (lv2)
            lilv_instance_activate(lv2);
        else if (ladspa->activate)
            ladspa->activate(handle);
        return true;
    }
    ~Instance() {
        if (lv2) {
            lilv_instance_deactivate(lv2);
            lilv_instance_free(lv2);
        } else if (handle) {
            if (ladspa->deactivate)
                ladspa->deactivate(handle);
            ladspa->destroy(handle);
        }
    }

    void start(uint32_t sequenceType, uint32_t chunkType) {
        for (auto &s : sequences) {
            auto &seq = s.buffer->sequence();
            seq.body = {};
            seq.atom.type = s.input ? sequenceType : chunkType;
            seq.atom.size = s.input ? sizeof(seq.body) : AtomBytes - sizeof(LV2_Atom);
        }
    }
    void event(unsigned port, const char *data, unsigned size) {
        const auto *atom = reinterpret_cast<const LV2_Atom *>(data);
        if (atom->size != size - sizeof(LV2_Atom))
            return;
        for (auto &s : sequences) {
            if (!s.input || s.port != port)
                continue;
            auto &seq = s.buffer->sequence();
            const unsigned bytes = lv2_atom_pad_size(sizeof(LV2_Atom_Event) + atom->size);
            if (seq.atom.size + bytes > AtomBytes - sizeof(LV2_Atom))
                return;
            auto *event = lv2_atom_sequence_end(&seq.body, seq.atom.size);
            event->time.frames = 0;
            std::memcpy(&event->body, data, size);
            seq.atom.size += bytes;
        }
    }
    void publish(Messages &events, uint32_t sequenceType) {
        for (auto &s : sequences) {
            auto &seq = s.buffer->sequence();
            if (s.input || seq.atom.type != sequenceType || seq.atom.size > AtomBytes - sizeof(LV2_Atom))
                continue;
            auto *end = reinterpret_cast<const char *>(&seq.body) + seq.atom.size;
            for (auto *event = lv2_atom_sequence_begin(&seq.body);
                 end - reinterpret_cast<const char *>(event) >= ptrdiff_t(sizeof(*event));
                 event = lv2_atom_sequence_next(event)) {
                const auto *body = reinterpret_cast<const char *>(&event->body);
                if (event->body.size > end - body - sizeof(LV2_Atom))
                    break;
                events.push(s.port, body, sizeof(LV2_Atom) + event->body.size);
            }
        }
    }
};
} // namespace

struct Insert::Engine {
    Description d;
    Urids urids;
    const LV2_Feature *features[3]{&urids.mapFeature, &urids.unmapFeature, nullptr};
    const uint32_t sequence = urids.id(LV2_ATOM__Sequence), chunk = urids.id(LV2_ATOM__Chunk);
    Instance instances[2];
    std::atomic<float> parameters[MaxPorts]{};
    std::vector<unsigned> inputs, outputs;
    std::unique_ptr<Bridge> bridge;
    std::atomic<bool> bad{false};
    unsigned count = 0;
    bool init(const QString &uid) {
        if (d.id.isEmpty())
            return false;
        count = d.channels == 1 ? 2 : 1;
        for (unsigned k = 0; k < count; ++k)
            if (!instances[k].init(d, features))
                return false;
        for (unsigned i = 0; i < d.ports.size(); ++i) {
            const auto &port = d.ports[i];
            if (port.kind == Port::Control)
                (port.input ? inputs : outputs).push_back(i);
        }
        if (!d.uiFile.isEmpty())
            bridge = std::make_unique<Bridge>(uid, true);
        return true;
    }
    void process(float *left, float *right, unsigned frames) {
        Feedback *ui = bridge ? bridge->data : nullptr;
        if (ui) {
            if (ui->lease.load(std::memory_order_relaxed))
                ui->lease.fetch_sub(1, std::memory_order_relaxed);
            else
                ui = nullptr;
        }
        for (unsigned k = 0; k < count; ++k)
            instances[k].start(sequence, chunk);
        if (ui)
            ui->toDsp.drain([&](unsigned port, const char *data, unsigned size) {
                for (unsigned k = 0; k < count; ++k)
                    instances[k].event(port, data, size);
            });
        float *channels[]{left, right};
        for (unsigned k = 0; k < count; ++k) {
            auto &inst = instances[k];
            for (unsigned c = 0; c < d.channels; ++c)
                std::copy_n(channels[k + c], frames, inst.in[c]);
            for (unsigned i : inputs)
                inst.controls[i] = parameters[i].load(std::memory_order_relaxed);
            if (inst.lv2)
                lilv_instance_run(inst.lv2, frames);
            else
                d.ladspa->run(inst.handle, frames);
            for (unsigned c = 0; c < d.channels; ++c)
                for (unsigned i = 0; i < frames; ++i)
                    if (!std::isfinite(inst.out[c][i])) {
                        bad.store(true, std::memory_order_relaxed);
                        return;
                    }
        }
        for (unsigned k = 0; k < count; ++k)
            for (unsigned c = 0; c < d.channels; ++c)
                std::copy_n(instances[k].out[c], frames, channels[k + c]);
        if (ui) {
            for (unsigned i : outputs)
                ui->ports[i].store(instances[0].controls[i], std::memory_order_relaxed);
            instances[0].publish(ui->toEditor, sequence);
        }
    }
};

Insert::Insert(const QString &id, const QString &uid) : engine(std::make_unique<Engine>()) {
    engine->d = lookup(id);
    if (!engine->init(uid))
        engine.reset();
    else
        update({});
}
Insert::~Insert() = default;
bool Insert::valid() const { return engine != nullptr; }
bool Insert::failed() const { return !engine || engine->bad.load(std::memory_order_relaxed); }
void Insert::update(const QJsonObject &params) {
    if (engine)
        for (auto i : engine->inputs)
            engine->parameters[i].store(engine->d.ports[i].value(params), std::memory_order_relaxed);
}
void Insert::process(float *left, float *right, unsigned frames) noexcept {
    while (frames && !failed()) {
        const unsigned n = std::min(frames, BlockSize);
        engine->process(left, right, n);
        left += n;
        right += n;
        frames -= n;
    }
}
} // namespace Effects
