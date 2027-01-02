#include "cue_processor.h"
#include "onnx_bundle.h"
#include <future>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <semaphore.h>
#include <thread>

namespace cues {
namespace {
constexpr unsigned Block = 960, Slots = 8;
using Clock = std::chrono::steady_clock;
struct Chunk {
    unsigned generation;
    uint64_t frame;
    Model model;
    float audio[Block];
};
struct Decision {
    unsigned generation = 0;
    uint64_t frame = 0;
    Detection detection;
};

// Causal, windowed low-pass filter before 3:1 decimation. The 15 sample
// group delay is less than a millisecond. State never crosses a stream reset.
struct Downsample {
    float taps[31], history[30]{};
    Downsample() {
        constexpr double pi = 3.141592653589793;
        double sum = 0;
        for (int i = -15; i <= 15; ++i) {
            double w = .54 + .46 * std::cos(pi * i / 15);
            sum += taps[i + 15] = float(w * (i ? std::sin(.30 * pi * i) / (pi * i) : .30));
        }
        for (float &v : taps)
            v /= sum;
    }
    Frame convert(const Chunk &c) {
        float data[Block + 30];
        std::copy_n(history, 30, data);
        std::copy_n(c.audio, Block, data + 30);
        std::copy_n(data + Block, 30, history);
        Frame result{};
        for (unsigned i = 0; i < result.size(); ++i)
            for (int k = 0; k < 31; ++k)
                result[i] += taps[k] * data[i * 3 + k];
        return result;
    }
};
} // namespace
Detection EventTracker::update(const Scores &scores) {
    constexpr float thresholds[] = {.40f, .35f, .30f, .35f, .45f, .58f, .35f, .45f, .40f, .40f};
    Detection result{0, scores.speech >= .5f};
    for (int i = 0; i < Count; ++i)
        if (scores.cue[i] >= thresholds[i])
            result.sounds |= 1u << i;

    // Use Vocal Cues' 0.06 threshold for isolated coughs and throat clearing.
    // Ignore weak secondary labels when another sound dominates. Stop carrying
    // a previous detection as soon as speech looks likely, before the usual
    // overlap rules take over at 0.5.
    if (result.speech) {
        cough = throat = 0;
        return result;
    }
    const float strongest = *std::max_element(scores.cue.begin(), scores.cue.end());
    auto track = [&](Class sound, unsigned &remaining) {
        const unsigned bit = 1u << sound;
        if ((result.sounds & bit) || (scores.cue[sound] >= .06f && strongest < .55f))
            remaining = 6; // Current frame plus up to 100 ms of brief gaps.
        else if (scores.speech >= .40f)
            remaining = 0;
        if (remaining) {
            result.sounds |= bit;
            --remaining;
        }
    };
    track(Cough, cough);
    track(Throat, throat);
    return result;
}
float reduction(const Settings &s, Detection detection) {
    int db = 0;
    for (int i = 0; i < Count; ++i)
        if (s.selected & detection.sounds & (1u << i))
            db = std::min(db, s.db[i]);
    if (!db || !s.enabled)
        return 1;
    if (detection.speech) {
        if (s.overlap == Overlap::Protect)
            return 1;
        if (s.overlap == Overlap::Slight)
            return std::pow(10.f, std::max(-6.f, db * .5f) / 20.f);
    }
    return db <= Settings::Mute ? 0 : std::pow(10.f, db / 20.f);
}

struct Processor::Impl {
    // Single producer/consumer queues. Late jobs are dropped, never waited on.
    Chunk queue[Slots]{}, staging{};
    Decision results[Slots]{}, history[Slots]{}, latest{};
    std::atomic<unsigned> written{0}, consumed{0}, sent{0}, received{0};
    std::atomic<int> active{-1};
    std::atomic<bool> stop{false};
    sem_t wake;
    const bool valid = sem_init(&wake, 0, 0) == 0;
    std::thread worker;
    Settings settings;
    unsigned generation = 1, fill = 0, delay = 0, prior = 0;
    uint64_t frame = 0, position = 0;
    float ring[80 * 48][2]{}, gain = 1, target = 1;
    Clock::time_point last{};
    Impl() {
        if (valid)
            worker = std::thread([this] { run(); });
        else
            active = -2;
    }
    ~Impl() {
        if (valid) {
            stop = true;
            sem_post(&wake);
            worker.join();
            sem_destroy(&wake);
        }
    }
    void run() {
        std::unique_ptr<Detector> detector;
        Downsample filter;
        EventTracker events;
        std::future<std::unique_ptr<Detector>> loading;
        int requested = -1, pending = -1, running = -1;
        ino_t attempted = 0;
        auto probe = Clock::time_point{};
        unsigned epoch = 0;
        uint64_t next = 0;
        unsigned warm = 0;
        auto activate = [&](Model model, std::unique_ptr<Detector> next) {
            if (!next || !next->ready()) {
                active = running < 0 ? -2 : running | LoadFailed;
                return;
            }
            detector = std::move(next);
            running = int(model);
            active = running;
            warm = 0;
            events = {};
        };
        while (!stop) {
            if (sem_wait(&wake))
                continue;
            if (stop)
                break;
            unsigned read = consumed.load();
            const auto &chunk = queue[read % Slots];
            if (requested != int(chunk.model)) {
                requested = int(chunk.model);
                attempted = 0;
                probe = {};
                active = running;
                if (requested != running && !optional(chunk.model))
                    activate(chunk.model, std::make_unique<Detector>(chunk.model));
                if (!detector && chunk.model != Model::Q8)
                    activate(Model::Q8, std::make_unique<Detector>(Model::Q8));
            }
            // Warm a new session separately while still scoring the current voice.
            // Atomic installation changes the directory inode, including on retry.
            if (loading.valid() && loading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                auto candidate = loading.get();
                if (pending == requested)
                    activate(chunk.model, std::move(candidate));
            }
            if (optional(chunk.model) && running != requested && !loading.valid() && Clock::now() >= probe) {
                probe = Clock::now() + std::chrono::milliseconds(500);
                auto revision = bundle::revision();
                if (revision && revision != attempted) {
                    attempted = revision;
                    pending = requested;
                    loading = std::async(std::launch::async,
                                         [model = chunk.model] { return std::make_unique<Detector>(model); });
                }
            }
            if (detector) {
                if (epoch != chunk.generation || next != chunk.frame) {
                    detector->reset();
                    filter = {};
                    warm = 0;
                    events = {};
                }
                epoch = chunk.generation;
                next = chunk.frame + 1;
                Scores scores = detector->predict(filter.convert(chunk));
                if (!detector->ready()) {
                    detector.reset();
                    running = -1;
                    activate(Model::Q8, std::make_unique<Detector>(Model::Q8));
                    if (detector)
                        active = running | LoadFailed;
                }
                if (warm < 2)
                    ++warm;
                else {
                    const auto detection = events.update(scores);
                    const unsigned out = sent.load();
                    if (out - received.load() < Slots) {
                        results[out % Slots] = {epoch, chunk.frame - 2, detection};
                        sent.store(out + 1);
                    }
                }
            }
            consumed.store(read + 1);
        }
    }
    void collect() {
        unsigned read = received.load();
        const unsigned end = sent.load();
        for (; read != end; ++read) {
            const auto &d = results[read % Slots];
            if (d.generation == generation)
                history[d.frame % Slots] = latest = d;
        }
        received.store(read);
    }
    void update() {
        collect();
        target = 1;
        if (delay) {
            if (position < delay + prior)
                return;
            auto wanted = (position - delay - prior) / Block;
            auto &d = history[wanted % Slots];
            if (d.generation == generation && d.frame == wanted)
                target = reduction(settings, d.detection);
        } else if (latest.generation == generation && position >= (latest.frame + 3) * Block &&
                   position < (latest.frame + 4) * Block)
            target = reduction(settings, latest.detection);
    }
};

Processor::Processor() : impl(std::make_unique<Impl>()) {}
Processor::~Processor() = default;
int Processor::activeModel() const noexcept {
    return impl->active.load();
}
void Processor::begin(const Settings &s, bool reset, unsigned existingMs) noexcept {
    auto &p = *impl;
    auto now = Clock::now();
    unsigned extra = s.buffered ? 48 * s.extraMs() : 0;
    if (reset || now - p.last > std::chrono::milliseconds(100) || p.settings.enabled != s.enabled ||
        extra != p.delay) {
        ++p.generation;
        p.frame = p.position = p.fill = 0;
        p.gain = p.target = 1;
    }
    p.last = now;
    p.settings = s;
    p.delay = extra;
    p.prior = existingMs * 48;
    if (s.enabled)
        p.update();
}
void Processor::feed(float x) noexcept {
    auto &p = *impl;
    if (!p.settings.enabled)
        return;
    p.staging.audio[p.fill++] = std::isfinite(x) ? std::clamp(x, -1.f, 1.f) : 0.f;
    if (p.fill == Block) {
        const unsigned index = p.written.load();
        if (p.valid && index - p.consumed.load() < Slots) {
            p.staging.generation = p.generation;
            p.staging.frame = p.frame;
            p.staging.model = p.settings.model;
            p.queue[index % Slots] = p.staging;
            p.written.store(index + 1);
            sem_post(&p.wake);
        }
        ++p.frame;
        p.fill = 0;
    }
}
void Processor::render(float &l, float *r) noexcept {
    auto &p = *impl;
    if (!p.settings.enabled)
        return;
    if (p.position % 120 == 0)
        p.update();
    if (p.delay) {
        auto &slot = p.ring[p.position % p.delay];
        const float left = l, right = r ? *r : 0;
        l = p.position < p.delay ? 0 : slot[0];
        if (r)
            *r = p.position < p.delay ? 0 : slot[1];
        slot[0] = left;
        slot[1] = right;
    }
    // Ramp to silence in 2 ms and back in 5 ms. Hit exact zero for Mute.
    p.gain += std::clamp(p.target - p.gain, -1.f / 96, 1.f / 240);
    l *= p.gain;
    if (r)
        *r *= p.gain;
    ++p.position;
}
} // namespace cues
