#include "audio_session.h"
#include "gain.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int pollInterval = 25;
constexpr int sinksQuery = 1;
constexpr int sourcesQuery = 2;
constexpr int applicationsQuery = 4;
} // namespace

AudioSession::AudioSession() : loop(pa_mainloop_new()) {
    connect(&timer, &QTimer::timeout, this, &AudioSession::poll);
}

AudioSession::~AudioSession() {
    timer.stop();
    disconnectAudio(true);
    pa_mainloop_free(loop);
}

const AudioSession::Endpoint &AudioSession::endpoint(int index) const { return devices[index].current; }

const QList<AudioSession::Application> &AudioSession::applications() const { return currentApplications; }

bool AudioSession::bindEndpoint(int index, const QByteArray &name) {
    auto &device = devices[index];
    if (device.name == name)
        return false;

    closeMeter(index);
    device.name = name;
    device.current.id = noDevice;
    device.current.offline = false;
    device.seen = false;
    return true;
}

void AudioSession::start() {
    connectAudio();
    elapsed.start();
    timer.start(pollInterval);
}

bool AudioSession::ready() const { return context && pa_context_get_state(context) == PA_CONTEXT_READY; }

void AudioSession::release(pa_operation *operation) {
    if (operation)
        pa_operation_unref(operation);
}

void AudioSession::connectAudio() {
    context = pa_context_new(pa_mainloop_get_api(loop), "Audio Matrix meters");
    if (context)
        pa_context_connect(context, nullptr, PA_CONTEXT_NOFLAGS, nullptr);
}

void AudioSession::disconnectAudio(bool shutdown) {
    pendingQueries = 0;
    for (int index = 0; index < endpointCount; ++index) {
        closeMeter(index, true);
        if (!shutdown) {
            devices[index].current.id = noDevice;
            devices[index].current.offline = true;
            emit endpointChanged(index);
            emit meterReset(index);
        }
    }
    if (context) {
        pa_context_disconnect(context);
        pa_context_unref(context);
        context = nullptr;
    }
}

bool AudioSession::setVolume(int index, int tenthsDb) {
    auto &device = devices[index];
    if (!ready() || device.current.id == noDevice)
        return false;

    pa_cvolume_scale(&device.levels, Gain::volume(tenthsDb, index == microphone));
    if (index == microphone)
        release(
            pa_context_set_source_volume_by_name(context, device.name, &device.levels, nullptr, nullptr));
    else
        release(pa_context_set_sink_volume_by_name(context, device.name, &device.levels, nullptr, nullptr));
    return true;
}

bool AudioSession::setMuted(int index, bool muted) {
    const auto &device = devices[index];
    if (!ready() || device.current.id == noDevice)
        return false;

    if (index == microphone)
        release(pa_context_set_source_mute_by_name(context, device.name, muted, nullptr, nullptr));
    else
        release(pa_context_set_sink_mute_by_name(context, device.name, muted, nullptr, nullptr));
    return true;
}

void AudioSession::moveApplication(uint32_t application, int destination) {
    const auto &device = devices[destination];
    if (ready() && device.current.id != noDevice)
        release(pa_context_move_sink_input_by_name(context, application, device.name, nullptr, nullptr));
}

void AudioSession::found(const char *name, uint32_t id, const pa_cvolume &levels, bool muted) {
    for (int index = 0; index < endpointCount; ++index) {
        auto &device = devices[index];
        if (device.name != name)
            continue;

        device.seen = true;
        device.misses = 0;
        device.levels = levels;
        device.current.id = id;
        device.current.offline = false;
        device.current.volume = pa_cvolume_max(&levels);
        device.current.muted = muted;
        emit endpointChanged(index);
    }
}

void AudioSession::complete(int query, bool ok) {
    incomplete |= !ok;
    pendingQueries &= ~query;
    if (pendingQueries || incomplete)
        return;

    if (sources != nextSources) {
        sources = nextSources;
        emit captureDevicesChanged();
    }
    currentApplications = nextApplications;
    for (int index = 0; index < endpointCount; ++index) {
        auto &device = devices[index];
        if (!device.seen && ++device.misses >= 3) {
            closeMeter(index);
            device.current.id = noDevice;
            device.current.offline = true;
            emit endpointChanged(index);
        }
    }
    emit applicationsChanged();
}

void AudioSession::refresh() {
    if (!ready()) {
        if (!context || !PA_CONTEXT_IS_GOOD(pa_context_get_state(context))) {
            disconnectAudio();
            connectAudio();
        }
        return;
    }

    // Wait for all three callbacks before starting another refresh.
    if (pendingQueries)
        return;

    pendingQueries = sinksQuery | sourcesQuery | applicationsQuery;
    incomplete = false;
    nextApplications.clear();
    nextSources.clear();
    for (auto &device : devices)
        device.seen = false;

    auto track = [this](int query, pa_operation *operation) {
        if (operation)
            release(operation);
        else
            complete(query, false);
    };

    track(sinksQuery, pa_context_get_sink_info_list(
                          context,
                          [](auto *, const pa_sink_info *info, int end, void *data) {
                              auto *session = static_cast<AudioSession *>(data);
                              if (end)
                                  session->complete(sinksQuery, end > 0);
                              else
                                  session->found(info->name, info->index, info->volume, info->mute);
                          },
                          this));

    track(sourcesQuery, pa_context_get_source_info_list(
                            context,
                            [](auto *, const pa_source_info *info, int end, void *data) {
                                auto *session = static_cast<AudioSession *>(data);
                                if (!end)
                                    session->nextSources.append(info->index);
                                if (end) {
                                    session->complete(sourcesQuery, end > 0);
                                } else if (session->devices[microphone].name == info->name) {
                                    session->devices[microphone].active = info->state == PA_SOURCE_RUNNING;
                                    session->found(info->name, info->index, info->volume, info->mute);
                                }
                            },
                            this));

    track(applicationsQuery,
          pa_context_get_sink_input_info_list(
              context,
              [](auto *, const pa_sink_input_info *info, int end, void *data) {
                  auto *session = static_cast<AudioSession *>(data);
                  if (end) {
                      session->complete(applicationsQuery, end > 0);
                      return;
                  }

                  const QString node = QString::fromUtf8(pa_proplist_gets(info->proplist, "node.name"));
                  if (node.startsWith("bus_") && node.endsWith("_out"))
                      return;

                  const QString app =
                      QString::fromUtf8(pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME));
                  session->nextApplications.append({info->index, info->sink, app.isEmpty() ? node : app});
              },
              this));
}

void AudioSession::poll() {
    int result = 0;
    for (int i = 0; i < 32 && pa_mainloop_iterate(loop, 0, &result) > 0; ++i) {
    }
    if (tick++ % 20 == 0)
        refresh();

    for (int index = 0; index < endpointCount; ++index) {
        auto &device = devices[index];
        if (!ready() || (index == microphone && !device.active) || device.current.id == noDevice) {
            if (device.stream)
                closeMeter(index);
            continue;
        }

        if (device.stream &&
            (device.meterSource != device.name || !PA_STREAM_IS_GOOD(pa_stream_get_state(device.stream))))
            closeMeter(index);
        openMeter(index);
        if (!device.stream || device.meterSource == device.name)
            device.current.peaks.advance();
    }
    emit metersUpdated(tick % 5 == 0);
}

void AudioSession::openMeter(int index) {
    auto &device = devices[index];
    if (device.stream || elapsed.elapsed() - device.lastMeterAttempt < 2000)
        return;

    device.lastMeterAttempt = elapsed.elapsed();
    const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, 48000, uint8_t(index == microphone ? 1 : 2)};
    auto *properties = pa_proplist_new();
    pa_proplist_sets(properties, "node.passive", "true");
    pa_proplist_sets(properties, "node.dont-fallback", "true");
    pa_proplist_sets(properties, "node.name", "matrix_meter_" + device.name);
    pa_channel_map map;
    if (index == microphone)
        pa_channel_map_init_mono(&map);
    else
        pa_channel_map_init_stereo(&map);
    device.stream = pa_stream_new_with_proplist(context, "Matrix meter", &spec, &map, properties);
    pa_proplist_free(properties);
    if (!device.stream)
        return;

    device.meterSource = device.name;
    pa_stream_set_read_callback(
        device.stream,
        [](pa_stream *stream, size_t, void *data) {
            auto *device = static_cast<Device *>(data);
            const void *buffer = nullptr;
            size_t length = 0;
            if (pa_stream_peek(stream, &buffer, &length) < 0 || !length)
                return;
            if (buffer && device->meterSource == device->name) {
                const auto *samples = static_cast<const float *>(buffer);
                const int channels = pa_stream_get_sample_spec(stream)->channels;
                device->current.peaks.collect(samples, length / sizeof(float) / channels, channels);
            }
            pa_stream_drop(stream);
        },
        &device);

    pa_buffer_attr attributes;
    std::memset(&attributes, 255, sizeof(attributes));
    attributes.fragsize = pa_usec_to_bytes(20000, &spec);
    const QByteArray source = index == microphone ? device.name : device.name + ".monitor";
    const auto flags = pa_stream_flags_t(PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY);
    if (pa_stream_connect_record(device.stream, source, &attributes, flags) < 0)
        closeMeter(index);
}

void AudioSession::closeMeter(int index, bool closing) {
    auto &device = devices[index];
    if (device.stream) {
        const auto state = pa_stream_get_state(device.stream);
        // A pending stream has no server index yet. Retry after it leaves this state.
        if (!closing && state == PA_STREAM_CREATING)
            return;
        if (!closing && state == PA_STREAM_READY && pa_stream_disconnect(device.stream) < 0)
            return;

        pa_stream_set_read_callback(device.stream, nullptr, nullptr);
        pa_stream_unref(device.stream);
        device.stream = nullptr;
    }
    device.current.peaks = {};
    if (!closing)
        emit meterReset(index);
}
