#pragma once
#include "deep.h"

// Only this ring crosses the real-time boundary. The two channels share
// deadlines so a late frame cannot put one ear on a different denoiser.
struct ParticipantDeep {
    ParticipantDeep();
    ~ParticipantDeep();
    static int serve();
    void frame(const float *left, const float *right);
    bool usingDeep() const { return blend[0].blend > .5f; }
    float mix(int channel, int pos, float rn) {
        return blend[channel].mix(last.audio[channel][pos], rn, valid, valid);
    }
    std::atomic<bool> running{false};

private:
    struct Block { float audio[2][480]; };
    Block input[8]{}, output[8]{}, last{};
    DeepBlend blend[2];
    std::atomic<unsigned> write{0}, done{0};
    unsigned next = 0, warm = 0;
    bool valid = false;
    std::atomic<bool> stop{false}, fresh{false};
    DeepWake wake;
    std::thread worker;
    void supervise();
    void session();
};
