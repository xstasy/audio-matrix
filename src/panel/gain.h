#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <pulse/channelmap.h>
#include <pulse/volume.h>

// Fader positions are tenths of a dB. The detent below −60 dB is silence.
namespace Gain {
constexpr int silence = -601;
constexpr int micTop = 25;

inline pa_volume_t volume(int position, bool microphone) {
    if (position <= silence)
        return PA_VOLUME_MUTED;
    if (position >= micTop && microphone)
        return pa_sw_volume_from_linear(1.33);
    return pa_sw_volume_from_dB(std::min(position, microphone ? micTop : 0) / 10.);
}

inline int position(pa_volume_t volume) {
    return volume == PA_VOLUME_MUTED ? silence
                                     : std::max(-600, int(std::round(10 * pa_sw_volume_to_dB(volume))));
}

// Physical sink monitors usually tap the mix before device volume. The
// virtual buses request monitor.channel-volumes, so their samples already
// include the fader. Source recordings also include their source gain.
inline std::array<float, 2> meterScale(pa_cvolume levels, const pa_channel_map &map,
                                      bool muted, bool includesVolume) {
    if (muted || pa_cvolume_max(&levels) == PA_VOLUME_MUTED)
        return {};
    // In a surround downmix a silent front channel can still have other
    // speakers sharing that rail. Trust the downmix in that case.
    if (includesVolume && levels.channels != 2)
        return {1.f, 1.f};

    pa_channel_map stereo;
    pa_channel_map_init_stereo(&stereo);
    pa_cvolume_remap(&levels, &map, &stereo);
    if (includesVolume)
        return {levels.values[0] ? 1.f : 0.f, levels.values[1] ? 1.f : 0.f};
    return {float(pa_sw_volume_to_linear(levels.values[0])),
            float(pa_sw_volume_to_linear(levels.values[1]))};
}
} // namespace Gain
