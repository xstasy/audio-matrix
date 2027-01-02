#include "vocal_detector.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>

#define CHECK(x)                                                                                               \
    do {                                                                                                       \
        if (!(x)) {                                                                                            \
            std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #x);                                          \
            return 1;                                                                                          \
        }                                                                                                      \
    } while (0)
using namespace cues;
int main(int argc, char **argv) {
    CHECK(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    file.seekg(44);
    std::array<Frame, 50> input;
    for (auto &frame : input)
        for (auto &s : frame) {
            int16_t word;
            CHECK(file.read(reinterpret_cast<char *>(&word), sizeof(word)));
            s = word / 32768.f;
        }
    // Frame 35 of upstream's FP32 reference, available after two more frames.
    const Scores expected{
        {.044717, .002814, .858493, .043018, .011767, .00733, .004295, .01216, .00903, .001761}, .035515};
    for (auto model : {Model::Q8, Model::Q4}) {
        Detector detector(model), independent(model);
        CHECK(detector.ready() && independent.ready());
        Scores at35;
        auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < 50; ++i) {
            auto score = detector.predict(input[i]);
            if (i == 37)
                at35 = score;
        }
        auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin);
        std::printf("model %d: %.3f ms/frame, cough %.3f speech %.3f\n", int(model), elapsed.count() / 50,
                    at35.cue[Cough], at35.speech);
        for (int i = 0; i < Count; ++i)
            CHECK(std::abs(at35.cue[i] - expected.cue[i]) < .10);
        CHECK(std::abs(at35.speech - expected.speech) < .06);
        detector.reset();
        for (auto &frame : input) {
            auto a = detector.predict(frame), b = independent.predict(frame);
            CHECK(a.cue == b.cue && a.speech == b.speech);
        }
    }
}
