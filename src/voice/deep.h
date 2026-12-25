#pragma once
#include "../eq.h"
#include <atomic>
#include <cstdio>
#include <dlfcn.h>
#include <thread>
// LADSPA 1.1 descriptor for the bundled mono plugin.
struct Descriptor {
    unsigned long id;
    const char *label;
    int properties;
    const char *name, *maker, *copyright;
    unsigned long count;
    const int *ports;
    const char **names;
    const void *hints;
    void *data;
    void *(*create)(const Descriptor *, unsigned long);
    void (*connect)(void *, unsigned long, float *);
    void (*activate)(void *);
    void (*run)(void *, unsigned long);
    void (*add)(), (*setGain)();
    void (*deactivate)(void *);
    void (*destroy)(void *);
};
struct Deep {
    eq::Bank *bank = eq::shared();
    std::atomic<bool> stop{false}, running{false};
    std::atomic<unsigned> write{0}, done{0};
    float input[8][480]{}, output[8][480]{}, last[480]{}, blend = 0;
    std::atomic<bool> light{false};
    unsigned next = 0;
    bool valid = false;
    std::thread worker;
    void failed(const char *reason) {
        std::fprintf(stderr, "DeepFilterNet initialization failed: %s\n", reason ? reason : "unknown error");
        __atomic_store_n(&bank->ready, -1, __ATOMIC_RELEASE);
    }
    Deep(const char *path)
        : worker([this, file = std::string(path) + "/deep.so"] {
              if (!bank)
                  return;
              __atomic_store_n(&bank->ready, 0, __ATOMIC_RELEASE);
              auto lib = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
              if (!lib)
                  return failed(dlerror());
              auto get = (const Descriptor *(*)(unsigned long))dlsym(lib, "ladspa_descriptor");
              auto d = get ? get(0) : nullptr;
              if (!d || d->count != 8 || std::string(d->label) != "deep_filter_mono")
                  return failed("invalid mono plugin descriptor");
              auto h = d->create(d, 48000);
              if (!h)
                  return failed("could not create 48 kHz engine");
              float controls[] = {100, -10, 30, 20, 1, 0};
              for (int i = 0; i < 6; i++)
                  d->connect(h, i + 2, controls + i);
              if (d->activate)
                  d->activate(h);
              running = true;
              __atomic_store_n(&bank->ready, 1, __ATOMIC_RELEASE);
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
              __atomic_store_n(&bank->ready, 0, __ATOMIC_RELEASE);
          }) {}
    ~Deep() {
        stop = true;
        worker.join();
    }
    void frame(float *block) {
        if (!running)
            return;
        auto i = write.load();
        if (done > next) {
            std::copy_n(output[next++ % 8], 480, last);
            valid = next > 10;
        } else
            valid = false;
        if (i - next >= 8)
            return;
        for (int j = 0; j < 480; j++)
            input[i % 8][j] = block[j] / 32768;
        write++;
    }
    float mix(int j, float rn) {
        bool active = valid && bank && __atomic_load_n(&bank->deep, __ATOMIC_ACQUIRE);
        blend = std::clamp(blend + (active ? 1.f : -1.f) / 2400, 0.f, 1.f);
        // The engines have different latencies. Fade through zero instead of
        // summing two copies of speech or replaying a stale worker frame.
        if (!valid && blend > .5f)
            blend = .5f;
        return blend > .5f ? last[j] * (2 * blend - 1) : rn * (1 - 2 * blend);
    }
};
