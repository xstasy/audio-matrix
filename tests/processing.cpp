#include "../src/voice/voice_plugin.cpp"
#include <cassert>
#include <cstdio>
int main(int argc, char **argv) {
    assert(argc == 2);
    auto bank = eq::shared();
    assert(bank);
    eq::Curve c;
    c.count = 1;
    c.b[0] = {1000, 6, 1, 0};
    for (int i = 0; i < 13; i++) {
        eq::publish(i, c);
        eq::Processor proc;
        proc.begin(i);
        double energy = 0;
        for (int j = 0; j < 4800; j++, proc.pos++) {
            auto x = proc.process(sin(j * M_PI / 24));
            if (j >= 2400)
                energy += x * x;
        }
        proc.end();
        assert(fabs(10 * log10(energy / 1200) - 6) < .01);
        c.bypass = 1;
        eq::publish(i, c);
        proc.begin(i);
        assert(proc.process(.5) == .5);
        c.bypass = 0;
    }
    Voice voice(argv[1]);
    float in[480]{}, out[480]{}, ctrl[] = {1, 0, -40, 0, -18, 3, 1, -1};
    voice.p[0] = in;
    voice.p[1] = out;
    for (int i = 0; i < 8; i++)
        voice.p[2 + i] = ctrl + i;
    for (int i = 0; i < 300 && !voice.deep.running; i++)
        usleep(10000);
    printf("ready %d\n", bank->ready);
    fflush(stdout);
    assert(voice.deep.running);
    for (int j = 0; j < 160; j++) {
        bank->deep = j >= 30 && j < 130;
        for (int k = 0; k < 480; k++)
            in[k] = .25 * sin((480 * j + k) * M_PI / 100);
        ctrl[0] = j >= 60 && j < 110 ? .5f : 1.f;
        voice.run(480);
        if (j == 100 && voice.deep.blend == 1) {
            assert(voice.deep.light);
            assert(voice.deep.mix(0, .75f) == voice.deep.last[0]);
        }
        usleep(10000);
        for (auto x : out)
            assert(std::isfinite(x) && fabs(x) < .892);
        if (j == 100) {
            printf("mix %f\n", voice.deep.blend);
            assert(voice.deep.blend > .95);
        }
    }
    assert(voice.deep.blend == 0);
    voice.deep.valid = true;
    voice.deep.last[0] = 1;
    bank->deep = 1;
    for (int i = 0; i < 2500; ++i) {
        float sample = voice.deep.mix(0, 0);
        assert(sample == voice.deep.blend);
    }
    voice.deep.valid = false;
    assert(voice.deep.mix(0, 0) == 1); // continuity at a missed frame
    for (int i = 0; i < 480; ++i)
        voice.deep.mix(0, 0);
    assert(voice.deep.mix(0, 0) == 0);
}
