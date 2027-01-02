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
    auto gain = [&](const Scores &scores) { return reduction(s, EventTracker{}.update(scores)); };
    for (int i = 0; i < Count; ++i) {
        Scores score;
        score.cue[i] = 1;
        s.selected = 0;
        CHECK(gain(score) == 1);
        s.selected = 1u << i;
        s.db[i] = -20;
        CHECK(std::abs(gain(score) - .1f) < .0001);
        s.db[i] = Settings::Mute;
        CHECK(gain(score) == 0);
        score.speech = .9f;
        CHECK(gain(score) == 1);
        s.overlap = Overlap::Slight;
        CHECK(std::abs(gain(score) - .501187f) < .0001);
        s.overlap = Overlap::Normal;
        CHECK(gain(score) == 0);
        s.overlap = Overlap::Protect;
    }
    for (auto sound : {Cough, Throat}) {
        s.selected = 1u << sound;
        s.db[sound] = Settings::Mute;
        Scores isolated;
        isolated.cue[sound] = .06f;
        EventTracker events;
        CHECK(reduction(s, events.update(isolated)) == 0);
        for (int i = 0; i < 5; ++i)
            CHECK(reduction(s, events.update({})) == 0);
        CHECK(reduction(s, events.update({})) == 1);
        CHECK(reduction(s, events.update(isolated)) == 0);
        Scores onset;
        onset.speech = .43f;
        CHECK(reduction(s, events.update(onset)) == 1);
        CHECK(reduction(s, events.update({})) == 1);
        CHECK(reduction(s, events.update(isolated)) == 0);
        Scores speech = isolated;
        speech.speech = .85f;
        s.overlap = Overlap::Normal;
        CHECK(reduction(s, events.update(speech)) == 1);
        CHECK(reduction(s, events.update({})) == 1);
        s.overlap = Overlap::Protect;
        s.selected = 0;
        CHECK(gain(isolated) == 1);
        s.selected = 1u << sound;
        isolated.cue[Laughter] = .7f;
        CHECK(gain(isolated) == 1);
        isolated.cue[Laughter] = 0;
        isolated.cue[sound] = .05f;
        CHECK(gain(isolated) == 1);
    }
    Scores mix;
    mix.cue[Cough] = mix.cue[Throat] = 1;
    s = {};
    s.enabled = true;
    CHECK(std::abs(gain(mix) - .12589f) < .0001);
    CHECK(gain({}) == 1);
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
    s.enabled = s.buffered = true;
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
                // The initial burst is louder than the tail. Both must be silent.
                if (((frame >= 14 && frame <= 18) || frame == 39) && k > 200)
                    CHECK(a == 0);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(voice.activeModel() == int(Model::Q8));
}
