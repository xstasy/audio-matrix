#include "../src/panel/spatial_controls.h"
#include <cassert>
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    assert(spatial::head().data);
    FilterSettings settings;
    spatial::Controls controls(settings);
    controls.select("bus_game_maxwell_in", 0);
    auto toggle = controls.findChild<QCheckBox *>();
    if (!toggle->isChecked())
        toggle->click();
    controls.select("bus_game_spdif_in", 1);
    assert(!toggle->isChecked());
    controls.select("bus_game_maxwell_in", 0);
    assert(toggle->isChecked());
    for (bool speaker : {false, true}) {
        spatial::Slot slot{};
        slot.seq = 2;
        slot.kernel = spatial::makeKernel({true, speaker, 65, spatial::defaults(40, 50)});
        for (int source = 0; source < 8; source++) {
            spatial::Renderer probe;
            probe.begin(slot);
            double power = 0;
            for (int frame = 0; frame < 1600; frame++) {
                float input[8]{}, l = 0, r = 0;
                input[source] = frame == 500;
                probe.process(input, l, r);
                power += l * l + r * r;
            }
            assert(power > 0 && std::isfinite(power));
        }
        double center[2]{};
        for (int distance : {0, 50, 100}) {
            spatial::Renderer room;
            slot.kernel = spatial::makeKernel({true, speaker, 50, spatial::defaults(35, distance)});
            room.begin(slot);
            double early = 0, late = 0;
            for (int i = 0; i < 24000; i++) {
                float x = i == 600 ? .1f : 0;
                float in[8] = {x, x}, l, r;
                room.process(in, l, r);
                (i < 1050 ? early : late) += l * l + r * r;
            }
            printf("Distance %d: direct %.6f, reflected %.6f\n", distance, early, late);
            if (distance == 0)
                assert(late == 0);
            if (distance == 100)
                assert(late > early * .05 && early < .01);
        }
        double power[2]{};
        for (int endpoint = 0; endpoint < 2; endpoint++) {
            spatial::Renderer stereo, mono;
            slot.kernel = spatial::makeKernel({true, speaker, endpoint * 100, spatial::defaults(35, 100)});
            stereo.begin(slot);
            mono.begin(slot);
            for (int i = 0; i < 12000; i++) {
                float x = .15f * std::sin(i * 2 * M_PI * 1000 / 48000);
                float input[8] = {x, x}, l, r;
                mono.process(input, l, r);
                if (i > 500)
                    center[endpoint] += l * l + r * r;
                input[1] = -x;
                stereo.process(input, l, r);
                if (i > 3000)
                    power[endpoint] += l * l + r * r;
            }
        }
        assert(std::abs(center[1] / center[0] - 1) < .001);
        double change = 10 * log10(power[1] / power[0]);
        printf("%s: 1 kHz side change %.2f dB, center unchanged\n", speaker ? "speakers" : "headphones",
               change);
        assert(change > 2);
        double wide[2]{};
        for (int endpoint = 0; endpoint < 2; endpoint++) {
            spatial::Renderer test;
            slot.kernel = spatial::makeKernel({true, speaker, endpoint * 100, spatial::defaults(35, 100)});
            test.begin(slot);
            for (int i = 0; i < 16000; i++) {
                float x = i == 600 ? .1f : 0;
                float in[8] = {x, -x}, l, r;
                test.process(in, l, r);
                wide[endpoint] += l * l + r * r;
            }
        }
        printf("Broadband side change %.2f dB\n", 10 * log10(wide[1] / wide[0]));
        assert(wide[1] > 1.8 * wide[0]);
        spatial::Renderer renderer;

        renderer.begin(slot);
        float energy[2]{};
        for (int i = 0; i < 1800; i++) {
            float l = i == 500, r = 0;
            float in[8] = {l, r};
            renderer.process(in, l, r);
            energy[0] += l * l;
            energy[1] += r * r;
        }
        printf("%s impulse energy %f %f\n", speaker ? "speakers" : "headphones", energy[0], energy[1]);
        assert(energy[0] > 0 && energy[1] > 0 && energy[0] != energy[1]);
        slot.seq = 4;
        slot.kernel = {};
        renderer.begin(slot);
        for (int i = 0; i < 500; i++) {
            float l = .1f, r = -.5f;
            float in[8] = {l, r};
            renderer.process(in, l, r);
            if (i > 480)
                assert(l == .1f && r == -.5f);
        }
    }
}
