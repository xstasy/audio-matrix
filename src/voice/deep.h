#pragma once
#include "../eq.h"
#include "ladspa_abi.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstdio>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
struct Deep {
    // Caller denoisers have private readiness and never drive Voice Mic.
    eq::Bank *bank;
    int privateReady = 0;
    int *ready;
    std::atomic<bool> stop{false}, running{false};
    std::atomic<unsigned> write{0}, done{0};
    float input[8][480]{}, output[8][480]{}, last[480]{}, blend = 0;
    float previous = 0, correction = 0;
    std::atomic<bool> light{false};
    unsigned next = 0;
    bool valid = false;
    std::mutex waitMutex;
    std::condition_variable wake;
    std::thread worker;
    bool failed(const char *reason) {
        std::fprintf(stderr, "DeepFilterNet initialization failed: %s\n", reason ? reason : "unknown error");
        __atomic_store_n(ready, -1, __ATOMIC_RELEASE);
        return false;
    }
    bool render(const std::string &file) {
        // DeepFilterNet 0.5.6 shares both a descriptor table and a model
        // cache. Two caller channels can race on their first create() even
        // after descriptor lookup. Serialize setup on the loader threads,
        // then run each channel's private handle independently.
        struct CloseLibrary { void operator()(void *handle) const { dlclose(handle); } };
        struct Plugin {
            std::mutex mutex;
            std::unique_ptr<void, CloseLibrary> library;
            const ladspa::Descriptor *descriptor = nullptr;
        };
        static Plugin callerPlugin;
        Plugin microphonePlugin;
        auto &plugin = ready == &privateReady ? callerPlugin : microphonePlugin;
        const ladspa::Descriptor *d;
        void *h;
        float controls[] = {100, -10, 30, 20, 1, 0};
        {
            std::lock_guard<std::mutex> guard(plugin.mutex);
            if (stop.load())
                return true;
            d = plugin.descriptor;
            if (!d) {
                decltype(plugin.library) lib(dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL));
                if (!lib)
                    return failed(dlerror());
                auto get = reinterpret_cast<const ladspa::Descriptor *(*)(unsigned long)>(
                    dlsym(lib.get(), "ladspa_descriptor"));
                d = get ? get(0) : nullptr;
                if (!d || d->count != 8 || !d->label || std::string(d->label) != "deep_filter_mono" ||
                    !d->create || !d->connect || !d->run || !d->destroy)
                    return failed("invalid mono plugin descriptor");
                plugin.library = std::move(lib);
                plugin.descriptor = d;
            }
            h = d->create(d, 48000);
            if (!h)
                return failed("could not create 48 kHz engine");
            for (int i = 0; i < 6; i++)
                d->connect(h, i + 2, controls + i);
            if (d->activate)
                d->activate(h);
        }
        running = true;
        __atomic_store_n(ready, 1, __ATOMIC_RELEASE);
        while (!stop) {
            auto i = done.load();
            if (i == write) {
                usleep(500);
                continue;
            }
            d->connect(h, 0, input[i % 8]);
            d->connect(h, 1, output[i % 8]);
            controls[0] = light.load(std::memory_order_relaxed) ? 12.f : 100.f;
            d->run(h, 480);
            done++;
        }
        if (d->deactivate)
            d->deactivate(h);
        d->destroy(h);
        __atomic_store_n(ready, 0, __ATOMIC_RELEASE);
        return true;
    }
    void waitForPlugin(const std::string &file) {
        if (!ready)
            return;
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
            std::unique_lock<std::mutex> lock(waitMutex);
            wake.wait_for(lock, std::chrono::milliseconds(500), [this] { return stop.load(); });
        }
    }
    explicit Deep(const char *path, bool caller = false)
        : bank(caller ? nullptr : eq::shared()),
          ready(caller ? &privateReady : bank ? &bank->ready : nullptr),
          worker([this, fallback = std::string(path) + "/deep.so"] {
              const auto configured = std::getenv("AUDIO_MATRIX_DEEP_PATH");
              waitForPlugin(configured && *configured ? configured : fallback);
          }) {}
    ~Deep() {
        {
            std::lock_guard<std::mutex> lock(waitMutex);
            stop = true;
        }
        wake.notify_one();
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
    }
    float mix(int j, float rn) {
        bool active = valid && (!bank || __atomic_load_n(&bank->deep, __ATOMIC_ACQUIRE));
        // Briefly crossfade when switching engines. If a worker frame is
        // missing, declick the handoff without replaying the previous frame.
        if (!valid && blend > 0) {
            correction = previous - rn;
            blend = 0;
        }
        blend = std::clamp(blend + (active ? 1.f : -1.f) / 480, 0.f, 1.f);
        previous = (1 - blend) * rn + blend * last[j] + correction;
        correction = std::abs(correction) < 1e-8f ? 0 : correction * .96f;
        return previous;
    }
};
