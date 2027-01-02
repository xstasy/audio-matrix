// Stereo test filter with the port layout of EasyEffects' last input stage.
// Different gains expose a missing channel or an accidental extra dry mix.
#include <pipewire/filter.h>
#include <pipewire/pipewire.h>

struct Stage {
    void *in[2]{}, *out[2]{};
    static void process(void *data, spa_io_position *position) {
        auto &s = *static_cast<Stage *>(data);
        const auto frames = position->clock.duration;
        for (int ch = 0; ch < 2; ++ch) {
            auto *input = static_cast<float *>(pw_filter_get_dsp_buffer(s.in[ch], frames));
            auto *output = static_cast<float *>(pw_filter_get_dsp_buffer(s.out[ch], frames));
            if (!output) continue;
            const float scale = ch ? 1.f : .5f;
            for (unsigned i = 0; i < frames; ++i)
                output[i] = input ? input[i] * scale : 0.f;
        }
    }
};

int main() {
    pw_init(nullptr, nullptr);
    auto *loop = pw_main_loop_new(nullptr);
    if (!loop) return 1;
    Stage stage;
    pw_filter_events events{};
    events.version = PW_VERSION_FILTER_EVENTS;
    events.process = Stage::process;
    auto *filter = pw_filter_new_simple(pw_main_loop_get_loop(loop), "Test output level",
        pw_properties_new(PW_KEY_NODE_NAME, "ee_sie_output_level", PW_KEY_MEDIA_ROLE, "DSP",
                          PW_KEY_NODE_AUTOCONNECT, "false", nullptr), &events, &stage);
    if (!filter) return 1;
    auto port = [&](pw_direction direction, const char *channel, const char *name) {
        return pw_filter_add_port(filter, direction, PW_FILTER_PORT_FLAG_MAP_BUFFERS, 1,
            pw_properties_new(PW_KEY_FORMAT_DSP, "32 bit float mono audio", PW_KEY_AUDIO_CHANNEL, channel,
                              PW_KEY_PORT_NAME, name, nullptr), nullptr, 0);
    };
    stage.in[0] = port(PW_DIRECTION_INPUT, "FL", "input_FL");
    stage.in[1] = port(PW_DIRECTION_INPUT, "FR", "input_FR");
    stage.out[0] = port(PW_DIRECTION_OUTPUT, "FL", "output_FL");
    stage.out[1] = port(PW_DIRECTION_OUTPUT, "FR", "output_FR");
    if (!stage.in[0] || !stage.in[1] || !stage.out[0] || !stage.out[1] ||
        pw_filter_connect(filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) < 0)
        return 1;
    return pw_main_loop_run(loop);
}
