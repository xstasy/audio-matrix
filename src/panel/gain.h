#pragma once

#include <algorithm>
#include <cmath>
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
} // namespace Gain
