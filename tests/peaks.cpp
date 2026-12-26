#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/panel/gain.h"
#include "../src/panel/peaks.h"
#include <cassert>

static void faders() {
    pa_channel_map stereo;
    pa_channel_map_init_stereo(&stereo);
    pa_cvolume levels;
    pa_cvolume_set(&levels, 2, PA_VOLUME_NORM);
    const float input[] = {.4f, -.2f};
    Peaks physical, other;
    physical.collect(input, 1, 2);
    other.collect(input, 1, 2);
    physical.advance(Gain::meterScale(levels, stereo, false, false));
    other.advance();
    assert(physical.level == other.level);

    // Hardware output volume is absent from the monitor. Use independent
    // channel gains, including when the device exposes a reversed map.
    levels.values[0] = Gain::volume(-60, false);
    levels.values[1] = Gain::volume(-120, false);
    const auto gain = Gain::meterScale(levels, stereo, false, false);
    std::swap(stereo.map[0], stereo.map[1]);
    auto reversed = Gain::meterScale(levels, stereo, false, false);
    assert(reversed[0] == gain[1] && reversed[1] == gain[0]);
    pa_channel_map_init_stereo(&stereo);
    for (int i = 0; i < 6; ++i) {
        physical.collect(input, 1, 2);
        physical.advance(gain);
    }
    assert(std::abs(physical.level[0] - other.level[0] + 6) < .01);
    assert(std::abs(physical.level[1] - other.level[1] + 12) < .01);

    // A virtual bus supplies these attenuated samples itself.
    const float post[] = {input[0] * gain[0], input[1] * gain[1]};
    Peaks bus;
    bus.collect(post, 1, 2);
    bus.advance(Gain::meterScale(levels, stereo, false, true));
    assert(physical.level == bus.level);

    for (bool mute : {true, false}) {
        if (!mute)
            pa_cvolume_scale(&levels, Gain::volume(Gain::silence, false));
        for (bool postFader : {false, true}) {
            physical = other;
            physical.collect(input, 1, 2);
            physical.advance(Gain::meterScale(levels, stereo, mute, postFader));
            assert(physical.level == Peaks{}.level && physical.hold == Peaks{}.hold);
            assert(physical.incoming == Peaks{}.incoming && physical.holdRemainingMs == Peaks{}.holdRemainingMs);
        }
    }
    pa_cvolume_scale(&levels, PA_VOLUME_NORM);
    physical.collect(input, 1, 2);
    physical.advance(Gain::meterScale(levels, stereo, false, false));
    assert(physical.level == other.level);

    levels.values[0] = PA_VOLUME_MUTED;
    for (bool postFader : {false, true}) {
        physical = other;
        physical.collect(input, 1, 2);
        physical.advance(Gain::meterScale(levels, stereo, false, postFader));
        assert(physical.level[0] == -72 && physical.hold[0] == -72);
        assert(physical.level[1] == other.level[1] && physical.hold[1] == other.hold[1]);
    }
}

int main() {
    faders();
    Peaks p;
    float left[] = {0, 0, -1, 0};
    float right[] = {0, .5f, 0, -.25f};
    p.collect(left, 2, 2);
    p.advance();
    assert(p.level[0] == 0 && p.level[1] < -60);
    p = {};
    p.collect(right, 2, 2);
    p.advance();
    assert(p.level[0] < -60 && std::abs(p.level[1] + 6.0206f) < .001);
    p.collect(left, 2, 2);
    p.advance();
    assert(p.hold[0] == 0 && p.hold[1] < -6 && p.hold[1] > -7);
    for (int i = 0; i < 75; i++)
        p.advance();
    assert(p.hold[0] < -60 && p.hold[1] < -60);
    p.collect(left, 4, 1);
    p.advance();
    assert(p.level[0] == 0 && p.level[1] == 0);

    Peaks fast = p, slow = p;
    for (int i = 0; i < 50; ++i)
        fast.advance({1.f, 1.f}, 10);
    for (int i = 0; i < 20; ++i)
        slow.advance();
    assert(std::abs(fast.level[0] - slow.level[0]) < .001f);
    assert(fast.hold[0] == 0 && slow.hold[0] == 0);
    for (int i = 0; i < 10; ++i)
        fast.advance({1.f, 1.f}, 10);
    for (int i = 0; i < 4; ++i)
        slow.advance();
    assert(std::abs(fast.hold[0] + 3.f) < .001f);
    assert(std::abs(fast.hold[0] - slow.hold[0]) < .001f);
}
