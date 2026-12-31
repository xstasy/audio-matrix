#pragma once

namespace ladspa {
// The LADSPA 1.1 ABI used for the Audio Matrix and DeepFilterNet plugins.
constexpr int input = 0x1;
constexpr int output = 0x2;
constexpr int control = 0x4;
constexpr int audio = 0x8;
constexpr int defaultMaximum = 0x140;
constexpr int defaultZero = 0x200;
constexpr int defaultOne = 0x240;
constexpr int bounded = 0x3;

struct Hint {
    int flags;
    float lower, upper;
};

struct Descriptor {
    unsigned long id;
    const char *label;
    int properties;
    const char *name, *maker, *copyright;
    unsigned long count;
    const int *ports;
    const char *const *names;
    const Hint *hints;
    void *data;
    void *(*create)(const Descriptor *, unsigned long);
    void (*connect)(void *, unsigned long, float *);
    void (*activate)(void *);
    void (*run)(void *, unsigned long);
    void (*add)(void *, unsigned long);
    void (*setGain)(void *, float);
    void (*deactivate)(void *);
    void (*destroy)(void *);
};
}
