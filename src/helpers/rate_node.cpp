#include "rate_node.h"
#include "common.h"
#include <pipewire/pipewire.h>
#include <pipewire/filter.h>
#include <cmath>
#include <cstring>

namespace Matrix::Playback {
RateNode::RateNode(const QString &name, int hz, int depth) : rate(hz), bits(depth) {
    static const auto callbacks = [] {
        pw_init(nullptr, nullptr);
        pw_filter_events events{};
        events.version = PW_VERSION_FILTER_EVENTS;
        events.process = process;
        return events;
    }();
    loop = pw_thread_loop_new("matrix-format", nullptr);
    if (!loop)
        throw Error("Could not create the playback loop.");
    const auto id = name.toUtf8();
    filter = pw_filter_new_simple(
        pw_thread_loop_get_loop(loop), id.constData(),
        pw_properties_new(PW_KEY_NODE_NAME, id.constData(), PW_KEY_MEDIA_CLASS, "Audio/Filter",
                          PW_KEY_NODE_FORCE_RATE, QByteArray::number(rate).constData(), PW_KEY_NODE_AUTOCONNECT,
                          "false", PW_KEY_NODE_VIRTUAL, "true", PW_KEY_NODE_WANT_DRIVER, "false", nullptr),
        &callbacks, this);
    auto port = [&](pw_direction direction, const char *channel) {
        return pw_filter_add_port(
            filter, direction, PW_FILTER_PORT_FLAG_MAP_BUFFERS, 1,
            pw_properties_new(
                PW_KEY_FORMAT_DSP, "32 bit float mono audio", PW_KEY_AUDIO_CHANNEL, channel, PW_KEY_PORT_NAME,
                (QByteArray(direction == PW_DIRECTION_INPUT ? "in_" : "out_") + channel).constData(), nullptr),
            nullptr, 0);
    };
    if (filter) {
        inputs[0] = port(PW_DIRECTION_INPUT, "FL");
        if (bits) {
            inputs[1] = port(PW_DIRECTION_INPUT, "FR");
            outputs[0] = port(PW_DIRECTION_OUTPUT, "FL");
            outputs[1] = port(PW_DIRECTION_OUTPUT, "FR");
        }
    }
    if (!inputs[0] || (bits && (!inputs[1] || !outputs[0] || !outputs[1])) ||
        pw_filter_connect(filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) < 0 || pw_thread_loop_start(loop) < 0) {
        close();
        throw Error("Could not connect the playback rate controller.");
    }
}
void RateNode::close() {
    pw_thread_loop_stop(loop);
    if (filter)
        pw_filter_destroy(filter);
    pw_thread_loop_destroy(loop);
}
RateNode::~RateNode() {
    close();
}

bool RateNode::fits(const float *samples, unsigned count, int precision) {
    if (!samples || precision < 2 || precision > 32)
        return false;
    const double scale = double(1ULL << (precision - 1));
    for (unsigned i = 0; i < count; ++i) {
        const double x = samples[i];
        if (!(x >= -1 && x < 1) || std::trunc(x * scale) != x * scale)
            return false;
    }
    return true;
}

void RateNode::process(void *data, spa_io_position *position) {
    auto &self = *static_cast<RateNode *>(data);
    const unsigned frames = position->clock.duration;
    const int hz = int(position->clock.rate.denom);
    self.observed.store(hz, std::memory_order_relaxed);
    if (!self.bits) {
        pw_filter_get_dsp_buffer(self.inputs[0], frames);
        return;
    }
    const float *in[2];
    float *out[2];
    bool ready = self.open.load() && !self.incompatible.load() && hz == self.rate;
    for (int k = 0; k < 2; ++k) {
        in[k] = static_cast<float *>(pw_filter_get_dsp_buffer(self.inputs[k], frames));
        out[k] = static_cast<float *>(pw_filter_get_dsp_buffer(self.outputs[k], frames));
        if (!in[k] || !out[k])
            ready = false;
    }
    if (ready && (!fits(in[0], frames, self.bits) || !fits(in[1], frames, self.bits))) {
        self.incompatible.store(true);
        ready = false;
    }
    for (int k = 0; k < 2; ++k) {
        if (!out[k])
            continue;
        if (ready)
            std::memcpy(out[k], in[k], frames * sizeof(float));
        else
            std::memset(out[k], 0, frames * sizeof(float));
    }
}
} // namespace Matrix::Playback
