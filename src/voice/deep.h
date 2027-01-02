#pragma once
#include "../eq.h"
#include "ladspa_abi.h"
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <dlfcn.h>
#include <memory>
#include <semaphore.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <time.h>

// Use exactly one instance per process. Two mono instances of the 0.5.6
// plugin can return permanent silence on either channel without an error.
struct DeepLibrary {
    void *library = nullptr;
    const ladspa::Descriptor *d = nullptr;
    explicit DeepLibrary(const char *file, bool stereo = false) : library(dlopen(file, RTLD_NOW | RTLD_LOCAL)) {
        if (!library)
            return;
        auto get = reinterpret_cast<const ladspa::Descriptor *(*)(unsigned long)>(
            dlsym(library, "ladspa_descriptor"));
        d = get ? get(stereo ? 1 : 0) : nullptr;
        if (!d || d->count != (stereo ? 10u : 8u) || !d->label ||
            std::string(d->label) != (stereo ? "deep_filter_stereo" : "deep_filter_mono") ||
            !d->create || !d->connect || !d->run || !d->destroy)
            d = nullptr;
    }
    DeepLibrary(const DeepLibrary &) = delete;
    ~DeepLibrary() {
        if (library)
            dlclose(library);
    }
};

struct DeepHandle {
    const ladspa::Descriptor *d;
    void *h;
    float controls[6]{100, -10, 30, 20, 1, 0};
    explicit DeepHandle(const DeepLibrary &plugin) : d(plugin.d), h(d ? d->create(d, 48000) : nullptr) {
        if (!h)
            return;
        for (int i = 0; i < 6; ++i)
            d->connect(h, d->count - 6 + i, controls + i);
        if (d->activate)
            d->activate(h);
    }
    DeepHandle(const DeepHandle &) = delete;
    ~DeepHandle() {
        if (!h)
            return;
        if (d->deactivate)
            d->deactivate(h);
        d->destroy(h);
    }
    void process(float *input, float *output, bool light = false) {
        d->connect(h, 0, input);
        d->connect(h, 1, output);
        controls[0] = light ? 12.f : 100.f;
        d->run(h, 480);
    }
    void stereo(float (&input)[2][480], float (&output)[2][480]) {
        for (int channel = 0; channel < 2; ++channel) {
            d->connect(h, channel, input[channel]);
            d->connect(h, channel + 2, output[channel]);
        }
        d->run(h, 480);
    }
};

struct DeepBlend {
    float previous = 0, correction = 0, blend = 0;
    float mix(float wet, float rn, bool valid, bool active) {
        // Briefly crossfade when switching engines. If a worker frame is
        // missing, declick the handoff without replaying the previous frame.
        if (!valid && blend > 0) {
            correction = previous - rn;
            blend = 0;
        }
        blend = std::clamp(blend + (active ? 1.f : -1.f) / 480, 0.f, 1.f);
        previous = (1 - blend) * rn + blend * wet + correction;
        correction = std::abs(correction) < 1e-8f ? 0 : correction * .96f;
        return previous;
    }
};

// Each accepted frame posts one ticket after publishing its ring slot.
// The audio callback never waits. The worker can sleep through silence
// without losing a submission between checking the ring and going to sleep.
class DeepWake {
    sem_t event;

  public:
    const bool valid = sem_init(&event, 0, 0) == 0;
    DeepWake() = default;
    DeepWake(const DeepWake &) = delete;
    ~DeepWake() {
        if (valid)
            sem_destroy(&event);
    }
    void post() noexcept {
        if (valid)
            sem_post(&event);
    }
    bool wait(int timeoutMs = -1) {
        timespec deadline{};
        if (timeoutMs >= 0) {
            clock_gettime(CLOCK_MONOTONIC, &deadline);
            deadline.tv_nsec += timeoutMs * 1000000L;
            deadline.tv_sec += deadline.tv_nsec / 1000000000L;
            deadline.tv_nsec %= 1000000000L;
        }
        int status;
        do {
            status = timeoutMs < 0 ? sem_wait(&event) : sem_clockwait(&event, CLOCK_MONOTONIC, &deadline);
        } while (status < 0 && errno == EINTR);
        return status == 0;
    }
};

struct Deep {
    eq::Bank *bank;
    int *ready;
    std::atomic<bool> stop{false}, running{false};
    std::atomic<unsigned> write{0}, done{0};
    float input[8][480]{}, output[8][480]{}, last[480]{};
    DeepBlend blend;
    std::atomic<bool> light{false};
    unsigned next = 0;
    bool valid = false;
    DeepWake wake;
    std::thread worker;
    bool failed(const char *reason) {
        std::fprintf(stderr, "DeepFilterNet initialization failed: %s\n", reason ? reason : "unknown error");
        __atomic_store_n(ready, -1, __ATOMIC_RELEASE);
        return false;
    }
    bool render(const std::string &file) {
        DeepLibrary plugin(file.c_str());
        if (!plugin.d)
            return failed(plugin.library ? "invalid mono plugin descriptor" : dlerror());
        DeepHandle engine(plugin);
        if (!engine.h)
            return failed("could not create 48 kHz engine");
        running = true;
        __atomic_store_n(ready, 1, __ATOMIC_RELEASE);
        while (wake.wait() && !stop) {
            auto i = done.load();
            engine.process(input[i % 8], output[i % 8], light.load(std::memory_order_relaxed));
            done++;
        }
        __atomic_store_n(ready, 0, __ATOMIC_RELEASE);
        return true;
    }
    void waitForPlugin(const std::string &file) {
        if (!ready)
            return;
        if (!wake.valid) {
            failed("could not initialize worker wakeup");
            return;
        }
        __atomic_store_n(ready, 0, __ATOMIC_RELEASE);
        struct stat attempted{};
        while (!stop) {
            struct stat candidate{};
            if (stat(file.c_str(), &candidate) == 0 && S_ISREG(candidate.st_mode) &&
                (candidate.st_ino != attempted.st_ino || candidate.st_dev != attempted.st_dev ||
                 candidate.st_mtim.tv_sec != attempted.st_mtim.tv_sec ||
                 candidate.st_mtim.tv_nsec != attempted.st_mtim.tv_nsec)) {
                attempted = candidate;
                if (render(file))
                    return;
            }
            wake.wait(500);
        }
    }
    explicit Deep(const char *path)
        : bank(eq::shared()),
          ready(bank ? &bank->ready : nullptr),
          worker([this, fallback = std::string(path) + "/deep.so"] {
              const auto configured = std::getenv("AUDIO_MATRIX_DEEP_PATH");
              waitForPlugin(configured && *configured ? configured : fallback);
          }) {}
    ~Deep() {
        stop = true;
        wake.post();
        worker.join();
    }
    void frame(float *block) {
        if (!running)
            return;
        auto i = write.load();
        // After an underrun, discard late frames instead of steadily increasing
        // the delay between speech and the microphone output.
        const unsigned completed = done.load();
        valid = completed == i && completed != next && completed > 10;
        if (valid)
            std::copy_n(output[(completed - 1) % 8], 480, last);
        next = completed;
        if (i - next >= 8)
            return;
        for (int j = 0; j < 480; j++)
            input[i % 8][j] = block[j] / 32768;
        write++;
        wake.post();
    }
    float mix(int j, float rn, int overrideDeep = -1) {
        const bool enabled = overrideDeep < 0 ? bank && __atomic_load_n(&bank->deep, __ATOMIC_ACQUIRE) : overrideDeep;
        return blend.mix(last[j], rn, valid, valid && enabled);
    }
};
