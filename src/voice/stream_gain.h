#pragma once
#include "stream_control.h"
#include "ladspa_abi.h"
#include "meter_normalizer.h"

// A virtual sink and its destination share the same 7.1 layout as the
// playback buses. Stereo sources occupy only FL / FR.
namespace {
StreamControl controls[StreamControl::Capacity];
struct StreamGain {
    float *p[17]{};
    unsigned rate;
    StreamControl *current = nullptr;
    MatrixMeters::Normalizer normalizer{8, 3, 0xf0};
    explicit StreamGain(unsigned rate) : rate(rate) {}
    ~StreamGain() {
        if (current)
            --current->instances;
    }
    void run(unsigned frames) {
        if (!current) {
            current = &controls[std::clamp(int(*p[16]), 0, StreamControl::Capacity - 1)];
            ++current->instances;
        }
        const auto trim = current->trim.load(std::memory_order_relaxed);
        const bool muted = current->muted.load(std::memory_order_relaxed);
        if (current->normalized.load(std::memory_order_relaxed)) {
            normalizer.process(p, p + 8, frames, rate, current->target.load(std::memory_order_relaxed), trim,
                               muted);
            current->correction.store(normalizer.gainDB(), std::memory_order_relaxed);
            current->limited.store(normalizer.limited(), std::memory_order_relaxed);
        } else {
            const float gain = muted ? 0.f : std::pow(10.f, trim / 20.f);
            for (int c = 0; c < 8; ++c)
                for (unsigned i = 0; i < frames; ++i)
                    p[c + 8][i] = gain * p[c][i];
        }
    }
};

const ladspa::Descriptor *streamGainDescriptor() {
    using namespace ladspa;
    constexpr int in = input | audio, out = output | audio;
    static constexpr int ports[]{
        in, in, in, in, in, in, in, in, out, out, out, out, out, out, out, out, input | control};
    static constexpr const char *names[]{"FL",    "FR",    "FC",    "LFE",   "RL",    "RR",
                                         "SL",    "SR",    "outFL", "outFR", "outFC", "outLFE",
                                         "outRL", "outRR", "outSL", "outSR", "slot"};
    static constexpr Hint hints[17]{{},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {},
                                    {bounded, 0, StreamControl::Capacity - 1}};
    static const Descriptor descriptor{
        5132,
        "audio_matrix_gain",
        0,
        "Audio Matrix per-stream gain",
        "Audio Matrix",
        nullptr,
        17,
        ports,
        names,
        hints,
        nullptr,
        [](const Descriptor *, unsigned long rate) -> void * {
            return rate >= 8000 && rate <= MatrixMeters::Normalizer::MaxRate ? new StreamGain(rate) : nullptr;
        },
        [](void *handle, unsigned long port, float *ptr) {
            if (port < 17)
                static_cast<StreamGain *>(handle)->p[port] = ptr;
        },
        nullptr,
        [](void *handle, unsigned long n) { static_cast<StreamGain *>(handle)->run(n); },
        nullptr,
        nullptr,
        nullptr,
        [](void *handle) { delete static_cast<StreamGain *>(handle); }};
    return &descriptor;
}
} // namespace

extern "C" StreamControl *audio_matrix_stream_controls_v1() {
    return controls;
}
