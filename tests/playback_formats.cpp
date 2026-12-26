#ifdef NDEBUG
#undef NDEBUG
#endif
#include "formats.h"
#include "rate_node.h"
#include "../src/eq.h"
#include <cassert>
#include <limits>

using namespace Matrix::Playback;
int main() {
    const auto modes = usbFormats(R"(
Playback:
    Interface 1
    Altset 1
    Format: S16_LE
    Channels: 2
    Rates: 48000, 96000
    Bits: 16
    Altset 2
    Format: S24_3LE
    Channels: 2
    Rates: 48000, 96000
    Bits: 24
    Altset 3
    Format: S32_LE
    Channels: 8
    Rates: 192000
Capture:
    Altset 1
    Format: S16_LE
    Channels: 2
    Rates: 44100
)",
                                  2);
    assert(modes.size() == 2 && modes[48000].bits == 24 && modes[96000].name == "S24LE");
    assert(selectRate(modes, 44100) == 48000 && selectRate(modes, 48000) == 48000);
    assert(selectRate(modes, 88200) == 96000 && selectRate(modes, 192000) == 96000);
    assert(!selectRate({}, 44100) && !selectRate(modes, 0));
    assert(!hardware("closed").valid());
    assert(hardware("format: S24_3LE\nrate: 96000 (96000/1)").bits == 24);
    assert(hardware("format: S24_LE\nrate: 44100 (44100/1)").name == "S24_32LE");
    assert(hardware("format: S16_LE\nrate: 48000 (48000/1)").rate == 48000);
    const QJsonArray preferred{QJsonObject{{"mediaSubtype", "raw"},
                                          {"format", QJsonObject{{"default", "S24LE"}, {"alt1", "S16LE"}}},
                                          {"rate", QJsonObject{{"default", 48000}, {"max", 96000}}}}};
    assert(!needsPcmOverride(modes[48000], {}, preferred, 44100));
    assert(needsPcmOverride(modes[96000], {}, preferred, 48000));
    assert(needsPcmOverride(modes[48000], {48000, 16, "S16LE"}, preferred, 48000));
    assert(!needsPcmOverride(modes[48000], {48000, 24, "S24LE"}, {}, 48000));
    assert(!needsPcmOverride({44100, 16, "S16LE"}, {48000, 16, "S16LE"}, {}, 44100));
    assert(needsPcmOverride(modes[48000], {}, {}, 48000));
    assert(!needsPcmOverride({48000, 16, "S16LE"}, {},
                             {QJsonObject{{"mediaSubtype", "raw"}, {"format", "S16LE"}, {"rate", 48000}}}, 48000));
    Demand mixed;
    assert(mixed.update(48000, 0) == 48000);
    assert(mixed.update(96000, 250) == 96000);
    assert(mixed.update(48000, 6000) == 96000);
    assert(mixed.update(0, 7500) == 96000);
    assert(mixed.update(0, 8000) == 0);
    assert(mixed.update(44100, 8100) == 44100);
    const float samples[] = {-1.f, 0.f, 1.f / 8388608, 1 - 1.f / 8388608};
    assert(RateNode::fits(samples, 4, 24));
    assert(!RateNode::fits(samples, 4, 16));
    for (float value : {1.f, -1.1f, 1.f / 16777216, std::numeric_limits<float>::quiet_NaN()})
        assert(!RateNode::fits(&value, 1, 24));
    for (int hz : {44100, 48000, 88200, 96000, 176400, 192000}) {
        eq::Filter bell({12000, 6, 1, eq::Peak}, hz);
        assert(std::abs(bell.response(12000) - 6) < 1.e-5);
        spatial::Renderer renderer(hz);
        spatial::Kernel kernel{};
        kernel.enabled = true;
        kernel.fir[0][0][64] = 1;
        renderer.prepare(renderer.current, kernel);
        float center = 0, gain = 0;
        for (int i = 0; i < renderer.length; i++) {
            center += i * renderer.current.fir[0][0][i];
            gain += renderer.current.fir[0][0][i];
        }
        assert(std::abs(gain - 1) < 1.e-6 && std::abs(center - hz / 750.) < 1.e-4);
    }
}
