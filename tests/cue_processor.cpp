#include "cue_processor.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#define CHECK(x)                                                                                               \
    do {                                                                                                       \
        if (!(x)) {                                                                                            \
            fprintf(stderr, "Failed at %d: %s\n", __LINE__, #x);                                               \
            return 1;                                                                                          \
        }                                                                                                      \
    } while (0)
using namespace cues;
int main(int argc, char **argv) {
    CHECK(argc == 2);
    Settings s;
    s.enabled = true;
    for (int i = 0; i < Count; ++i) {
        Scores score;
        score.cue[i] = 1;
        s.selected = 0;
        CHECK(reduction(s, score) == 1);
        s.selected = 1u << i;
        s.db[i] = -20;
        CHECK(std::abs(reduction(s, score) - .1f) < .0001);
        s.db[i] = Settings::Mute;
        CHECK(reduction(s, score) == 0);
        score.speech = .9f;
        CHECK(reduction(s, score) == 1);
        s.overlap = Overlap::Slight;
        CHECK(std::abs(reduction(s, score) - .501187f) < .0001);
        s.overlap = Overlap::Normal;
        CHECK(reduction(s, score) == 0);
        s.overlap = Overlap::Protect;
    }
    Scores mix;
    mix.cue[Cough] = mix.cue[Throat] = 1;
    s = {};
    s.enabled = true;
    CHECK(std::abs(reduction(s, mix) - .12589f) < .0001);
    CHECK(reduction(s, {}) == 1);
    Processor p;
    s.selected = 0;
    for (auto bg : {Filter::Off, Filter::Rnnoise, Filter::Deep}) {
        s.background = bg;
        for (bool buffered : {false, true}) {
            s.buffered = buffered;
            unsigned delay = buffered ? 48 * s.extraMs() : 0;
            for (int pass = 0; pass < 2; ++pass) {
                p.begin(s, true);
                for (unsigned j = 0; j < 5000; ++j) {
                    float l = pass ? 0.f : 1.f, r = -l;
                    p.feed(l);
                    p.render(l, &r);
                    CHECK(l == float(!pass && j >= delay) && r == -l);
                }
            }
        }
    }
    s.enabled = false;
    p.begin(s);
    float l = .75;
    p.render(l);
    CHECK(l == .75f);
    // Exercise real asynchronous inference and alignment using the reference cough.
    Processor voice;
    std::ifstream input(argv[1], std::ios::binary);
    input.seekg(44);
    s.enabled = true;
    s.background = Filter::Off;
    s.selected = 1 << Cough;
    s.db[Cough] = Settings::Mute;
    for (int frame = 0; frame < 52; ++frame) {
        voice.begin(s);
        for (int k = 0; k < 320; ++k) {
            int16_t sample = 0;
            if (frame < 50)
                CHECK(input.read(reinterpret_cast<char *>(&sample), 2));
            for (int i = 0; i < 3; ++i) {
                voice.feed(sample / 32768.f);
                float a = 1, b = .5;
                voice.render(a, &b);
                CHECK(a == b * 2);
                if (frame == 39 && k > 200)
                    CHECK(a == 0);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(voice.activeModel() == int(Model::Q8));
}
