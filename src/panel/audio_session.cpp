#include "audio_session.h"
#include "../voice/cue_control.h"
#include "gain.h"

#include <QRegularExpression>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>
#include <utility>

namespace {
constexpr int captureFragmentMs = 10;
constexpr int deviceRefreshInterval = 500;
constexpr int readoutInterval = 125;
constexpr int sinksQuery = 1;
constexpr int sourcesQuery = 2;
constexpr int applicationsQuery = 4;
constexpr int recordersQuery = 8;

bool participantIdValid(const QString &id) {
    static const QRegularExpression valid(R"(\A[1-9][0-9]{0,19}\z)");
    return valid.match(id).hasMatch();
}

bool flag(const pa_proplist *properties, const char *key) {
    const QByteArray value = pa_proplist_gets(properties, key);
    return value == "true" || value == "1" || value == "yes" || value == "on";
}

int alsaCard(const pa_proplist *properties) {
    for (const auto *key : {"alsa.card", "api.alsa.card", "api.alsa.pcm.card"}) {
        bool ok = false;
        const int card = QByteArray(pa_proplist_gets(properties, key)).toInt(&ok);
        if (ok && card >= 0)
            return card;
    }
    return -1;
}

bool recorder(const pa_source_output_info *stream, const QByteArray &node) {
    const auto *props = stream->proplist;
    const auto role = QByteArray(pa_proplist_gets(props, PA_PROP_MEDIA_ROLE)).toLower();
    const QByteArray category = pa_proplist_gets(props, "media.category");
    const QByteArray name = pa_proplist_gets(props, PA_PROP_MEDIA_NAME);
    return !stream->corked && !stream->mute &&
           !node.startsWith("matrix_") && !(node.startsWith("bus_") && node.endsWith("_in")) &&
           !flag(props, "node.passive") && !flag(props, "stream.monitor") &&
           role != "meter" && role != "monitor" && category.toLower() != "monitor" && name != "Peak detect";
}
} // namespace

AudioSession::AudioSession() : loop(pa_mainloop_new()) {
    for (int i = 0; i < endpointCount; ++i) {
        devices[i].index = i;
        devices[i].session = this;
    }
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &decltype(timer)::timeout, this, &AudioSession::poll);
    updateMeterInterval();
}

AudioSession::~AudioSession() {
    timer.stop();
    disconnectAudio(true);
    pa_mainloop_free(loop);
}

const AudioSession::Endpoint &AudioSession::endpoint(int index) const { return devices[index].current; }

const QList<AudioSession::Application> &AudioSession::applications() const { return currentApplications; }

bool AudioSession::isDefaultSink(int index) const {
    return !defaultSink.isEmpty() && devices[index].name == defaultSink;
}

bool AudioSession::bindEndpoint(int index, const QByteArray &name) {
    auto &device = devices[index];
    if (device.name == name)
        return false;

    closeMeter(index);
    device.name = name;
    device.current = {};
    device.reserved = false;
    device.misses = 0;
    device.lastMeterAttempt = -2000;
    device.seen = false;
    return true;
}

void AudioSession::start() {
    connectAudio();
    elapsed.start();
    lastPollTime = nextDeviceRefresh = 0;
    nextReadout = readoutInterval;
    timer.start();
}

void AudioSession::setParticipantMonitor(const QString &userId) {
    const QString requested = participantIdValid(userId) ? userId : QString{};
    if (participantId == requested)
        return;

    participantId = requested;
    nextDeviceRefresh = 0;
    updateMeterInterval();
}

void AudioSession::setParticipantMeters(const QSet<QString> &ids) {
    if (participantMeterIds == ids)
        return;
    auto requested = ids;
    requested.removeIf([](const QString &id) { return !participantIdValid(id); });
    if (participantMeterIds != requested) {
        participantMeterIds = requested;
        nextDeviceRefresh = 0;
    }
}

AudioSession::Endpoint AudioSession::participantMeter(const QString &id) const {
    const auto it = participantMonitors.find(id);
    if (metersVisible() && participantMeterIds.contains(id) && it != participantMonitors.end() &&
        it->second.current.id != noDevice)
        return it->second.current;
    return {noDevice, PA_VOLUME_MUTED, false, true, {}};
}

void AudioSession::updateParticipantMonitors() {
    // The EQ and the Nodes meter for a caller share one private pre-DSP tap.
    QSet<QString> requested;
    if (metersVisible())
        requested = participantMeterIds;
    if (!participantId.isEmpty())
        requested.insert(participantId);

    // Confirm both the requested target and the actual link. A standalone
    // Fluxer stream can have exactly the same node name on a shared bus.
    static const QRegularExpression privateSink(R"(\Amatrix_participant_[0-9a-f]{32}\z)");
    for (const auto &id : std::as_const(requested)) {
        const auto node = "fluxer-user-" + id;
        const auto match = [&](const Application &app) {
            return app.node == node && privateSink.match(app.participantTarget).hasMatch() &&
                   app.participantTarget == sinkName(app.sink);
        };
        auto app = std::find_if(currentApplications.cbegin(), currentApplications.cend(), match);
        auto &tap = participantMonitors[id];
        if (app == currentApplications.cend() ||
            std::any_of(currentApplications.cbegin(), currentApplications.cend(), [&](const Application &other) {
                return other.sink == app->sink &&
                       (other.node != node || other.participantTarget != app->participantTarget);
            })) {
            closeParticipantMonitor(tap);
            continue;
        }
        const auto source = app->participantTarget.toLatin1() + ".monitor";
        if (tap.stream && tap.source == source && tap.sink == app->sink &&
            PA_STREAM_IS_GOOD(pa_stream_get_state(tap.stream)))
            continue;

        closeParticipantMonitor(tap);
        if (!tap.stream && ready())
            openParticipantMonitor(tap, id, source, app->sink);
    }
}

void AudioSession::openParticipantMonitor(ParticipantMonitor &tap, const QString &id,
                                          const QByteArray &source, uint32_t sink) {
    const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, 48000, 2};
    pa_channel_map map;
    auto *properties = pa_proplist_new();
    pa_proplist_sets(properties, "node.name", "matrix_meter_participant");
    pa_proplist_sets(properties, "node.passive", "true");
    pa_proplist_sets(properties, "node.dont-fallback", "true");
    pa_proplist_sets(properties, "node.dont-reconnect", "true");
    tap.stream = pa_stream_new_with_proplist(context, "Participant meter", &spec,
                                              pa_channel_map_init_stereo(&map), properties);
    pa_proplist_free(properties);
    if (!tap.stream)
        return;

    tap.session = this;
    tap.id = id;
    tap.source = source;
    tap.sink = sink;
    pa_stream_set_read_callback(
        tap.stream,
        [](pa_stream *stream, size_t, void *data) {
            auto &tap = *static_cast<ParticipantMonitor *>(data);
            auto &session = *tap.session;
            const void *buffer = nullptr;
            size_t length = 0;
            if (pa_stream_peek(stream, &buffer, &length) < 0 || !length)
                return;
            if (buffer && tap.source == pa_stream_get_device_name(stream)) {
                const auto *samples = static_cast<const float *>(buffer);
                const int frames = int(length / (2 * sizeof(float)));
                if (session.metersVisible() && session.participantMeterIds.contains(tap.id)) {
                    tap.current.id = tap.sink;
                    tap.current.volume = PA_VOLUME_NORM;
                    tap.current.peaks.collect(samples, frames, 2);
                }
                if (tap.id == session.participantId)
                    emit session.participantSamples(tap.id, samples, frames);
            }
            pa_stream_drop(stream);
        },
        &tap);

    pa_buffer_attr attributes;
    std::memset(&attributes, 255, sizeof(attributes));
    attributes.fragsize = pa_usec_to_bytes(captureFragmentMs * PA_USEC_PER_MSEC, &spec);
    const auto flags = pa_stream_flags_t(PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY);
    if (pa_stream_connect_record(tap.stream, source, &attributes, flags) < 0)
        closeParticipantMonitor(tap);
}

void AudioSession::closeParticipantMonitor(ParticipantMonitor &tap, bool closing) {
    if (!tap.stream)
        return;
    tap.current = {};
    tap.source.clear();
    pa_stream_set_read_callback(tap.stream, nullptr, nullptr);
    const auto state = pa_stream_get_state(tap.stream);
    // Suppress callbacks immediately. Pulse can only disconnect a stream
    // once the server has assigned its index, so poll retries during setup.
    if (!closing && (state == PA_STREAM_CREATING ||
                     (state == PA_STREAM_READY && pa_stream_disconnect(tap.stream) < 0)))
        return;
    pa_stream_unref(tap.stream);
    tap.stream = nullptr;
}

void AudioSession::advanceParticipantMonitors(qint64 elapsedMs) {
    for (auto it = participantMonitors.begin(); it != participantMonitors.end();) {
        auto &tap = it->second;
        const bool meter = metersVisible() && participantMeterIds.contains(it->first);
        if (tap.stream && ((!meter && it->first != participantId) || tap.source.isEmpty() ||
                           !PA_STREAM_IS_GOOD(pa_stream_get_state(tap.stream))))
            closeParticipantMonitor(tap);
        if (!tap.stream) {
            it = participantMonitors.erase(it);
            continue;
        }
        if (meter)
            tap.current.peaks.advance({1.f, 1.f}, elapsedMs);
        else
            tap.current = {};
        ++it;
    }
}

void AudioSession::setDisplayRefreshRate(qreal hz) {
    hz = MeterPerformance::displayRate(hz);
    if (hz == displayRefreshRate) return;
    displayRefreshRate = hz;
    updateMeterInterval();
    emit displayRefreshRateChanged(hz);
}

void AudioSession::setSpectrumEnabled(int index, bool enabled) {
    if (enabled == spectrumEnabled(index)) return;
    auto &spectrum = devices[index].spectrum;
    if (enabled) {
        spectrum = std::make_unique<MixerSpectrum>();
    } else {
        spectrum.reset();
        emit spectrumUpdated(index, {});
    }
}

bool AudioSession::visualAvailable(int index) const {
    if (index < 0 || index >= endpointCount) return false;
    const auto &device = devices[index];
    return !device.reserved && device.current.id != noDevice && !device.current.offline &&
           (index != microphone || device.name == "voice_out");
}

bool AudioSession::wantsVoiceCapture() const {
    const auto &mic = devices[microphone];
    const bool mixer = meterView == MeterView::Mixer && visualAvailable(microphone) && !mic.current.muted;
    return (mixer || visual.selected(microphone)) && mic.name == "voice_out";
}

void AudioSession::updateVoiceCapture(bool wasActive) {
    // The Mixer and visualizer share a single processed capture.
    if (wasActive == wantsVoiceCapture()) return;
    if (devices[microphone].stream) closeMeter(microphone);
    devices[microphone].lastMeterAttempt = -2000;
}

void AudioSession::setVisualInputs(const QList<Viz::Input> &inputs, Viz::LevelMode mode, int bands) {
    auto valid = inputs;
    valid.removeIf([](Viz::Input source) { return source.index < 0 || source.index >= endpointCount; });
    const bool wasActive = wantsVoiceCapture();
    visual.select(valid, mode, bands);
    updateVoiceCapture(wasActive);
    updateMeterInterval();
}

Viz::Frame AudioSession::visualFrame() {
    return elapsed.isValid() ? visual.frame(elapsed.elapsed()) : Viz::Frame{};
}

void AudioSession::setMeterView(MeterView view) {
    if (view == meterView) return;
    const bool hadChannels = metersVisible();
    const bool wasActive = wantsVoiceCapture();
    meterView = view;
    updateVoiceCapture(wasActive);
    if (hadChannels != metersVisible())
        nextDeviceRefresh = 0;
    updateMeterInterval();
    if (hadChannels && !metersVisible())
        resetMixerSpectra();
}

void AudioSession::setMeterPerformance(MeterPerformance next) {
    const bool changeDetail = performance.extraBass() != next.extraBass();
    performance = next;
    updateMeterInterval();
    // The rate can stay the same (Medium to High on a 60 Hz display)
    // while the previous bass resolution is no longer appropriate.
    if (changeDetail)
        resetMixerSpectra();
}

void AudioSession::resetMixerSpectra() {
    for (int i = 0; i < endpointCount; ++i)
        if (auto &spectrum = devices[i].spectrum) {
            spectrum->reset();
            emit spectrumUpdated(i, spectrum->frame());
        }
}

int AudioSession::visualBus(int index) const {
    if (index == microphone) return 0;
    const auto &name = devices[index].name;
    return name == "bus_aux" ? 1 : name == "bus_media" ? 2 : 0;
}

void AudioSession::watchVisualBuses(int mask) {
    watchedBuses = mask;
    updateMeterInterval();
}

void AudioSession::updateMeterInterval() {
    using namespace std::chrono;
    // A detached visual may be the only visible window.
    const bool idle = visual.empty() && participantId.isEmpty() && !watchedBuses;
    const auto intervalSeconds = meterView != MeterView::Hidden ? 1. / meterTargetHz() : (idle ? .05 : .01);
    const duration<double> period(watchedBuses ? std::min(.01, intervalSeconds) : intervalSeconds);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    const auto interval = std::max(nanoseconds{1}, round<nanoseconds>(period));
#else
    const auto interval = std::max(milliseconds{1}, round<milliseconds>(period)).count();
#endif
    if (timer.interval() != interval)
        timer.setInterval(interval);
}

bool AudioSession::ready() const { return context && pa_context_get_state(context) == PA_CONTEXT_READY; }

void AudioSession::release(pa_operation *operation) {
    if (operation)
        pa_operation_unref(operation);
}

void AudioSession::connectAudio() {
    context = pa_context_new(pa_mainloop_get_api(loop), "Audio Matrix meters");
    if (!context) return;
    pa_context_set_state_callback(context, [](pa_context *ctx, void *data) {
        if (pa_context_get_state(ctx) != PA_CONTEXT_READY) return;
        pa_context_set_subscribe_callback(ctx, [](pa_context *, pa_subscription_event_type_t,
                                                  uint32_t, void *user) {
            auto *session = static_cast<AudioSession *>(user);
            session->nextDeviceRefresh = 0;
        }, data);
        release(pa_context_subscribe(ctx, pa_subscription_mask_t(PA_SUBSCRIPTION_MASK_SINK_INPUT |
                PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE |
                PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT), nullptr, nullptr));
    }, this);
    pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr);
}

void AudioSession::disconnectAudio(bool shutdown) {
    for (auto &[id, tap] : participantMonitors)
        closeParticipantMonitor(tap, true);
    participantMonitors.clear();
    pendingQueries = 0;
    defaultSink.clear();
    recordingSource = noDevice;
    voiceLinks.setRecorders({});
    if (!cards.isEmpty()) {
        cards.clear();
        if (!shutdown)
            emit hardwareCardsChanged();
    }
    for (int index = 0; index < endpointCount; ++index) {
        closeMeter(index, true);
        if (!shutdown) {
            devices[index].current.id = noDevice;
            devices[index].current.offline = true;
            emit endpointChanged(index);
            emit meterReset(index);
        }
    }
    if (!shutdown && !currentApplications.isEmpty()) {
        currentApplications.clear();
        sinkNames.clear();
        emit applicationsChanged();
    }
    if (context) {
        pa_context_set_state_callback(context, nullptr, nullptr);
        pa_context_disconnect(context);
        pa_context_unref(context);
        context = nullptr;
    }
}

void AudioSession::reserveOutput(int index, bool reserved) {
    auto &device = devices[index];
    if (device.reserved == reserved) return;
    device.reserved = reserved;
    if (reserved && device.stream) closeMeter(index);
}

bool AudioSession::setVolume(int index, int tenthsDb) {
    if (devices[index].reserved) return false;
    auto &device = devices[index];
    if (!ready() || device.current.id == noDevice)
        return false;

    auto levels = device.levels;
    pa_cvolume_scale(&levels, Gain::volume(tenthsDb, index == microphone));
    auto op = index == microphone
                  ? pa_context_set_source_volume_by_name(context, device.name, &levels, nullptr, nullptr)
                  : pa_context_set_sink_volume_by_name(context, device.name, &levels, nullptr, nullptr);
    if (!op)
        return false;
    release(op);
    device.levels = levels;
    device.current.volume = pa_cvolume_max(&levels);
    device.volumeEdited = true;
    updateMeterScale(index);
    return true;
}

bool AudioSession::setMuted(int index, bool muted) {
    auto &device = devices[index];
    if (!ready() || device.current.id == noDevice)
        return false;

    auto op = index == microphone
                  ? pa_context_set_source_mute_by_name(context, device.name, muted, nullptr, nullptr)
                  : pa_context_set_sink_mute_by_name(context, device.name, muted, nullptr, nullptr);
    if (!op)
        return false;
    release(op);
    device.current.muted = muted;
    if (index == microphone)
        if (auto c = cues::control()) c->notify(muted);
    device.muteEdited = true;
    updateMeterScale(index);
    return true;
}

// On controller exit keep the effect sinks alive until the server has
// processed the moves back to ordinary buses. Bound the wait on server loss.
void AudioSession::finishMoves() {
    if (!ready()) return;
    auto *op = pa_context_drain(context, [](pa_context *, void *) {}, nullptr);
    if (!op) return;
    QElapsedTimer timeout;
    timeout.start();
    while (ready() && pa_operation_get_state(op) == PA_OPERATION_RUNNING && timeout.elapsed() < 500) {
        int result = 0;
        const int count = pa_mainloop_iterate(loop, 0, &result);
        if (count < 0) break;
        if (!count) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    release(op);
}

bool AudioSession::moveApplication(uint32_t application, const QString &sink) {
    if (!ready() || sink.isEmpty() || !hasSink(sink)) return false;
    auto *op = pa_context_move_sink_input_by_name(context, application, sink.toUtf8(), nullptr, nullptr);
    if (!op) return false;
    release(op);
    nextDeviceRefresh = elapsed.elapsed() + 75;
    return true;
}

void AudioSession::setEffectTarget(const QString &name, const QString &bus) {
    if (bus.isEmpty()) effectTargets.remove(name);
    else effectTargets.insert(name,bus);
}
QString AudioSession::destination(uint32_t sink) const {
    const auto name = sinkName(sink);
    return effectTargets.value(name, name);
}

void AudioSession::updateMeterScale(int index) {
    auto &device = devices[index];
    const auto scale = Gain::meterScale(device.levels, device.channelMap, device.current.muted,
                                        device.includesVolume);
    if (device.meterScale == scale)
        return;
    device.meterScale = scale;
    if (scale == Peaks::Pair{}) {
        visual.clear(index);
        if (const int bus = watchedBuses & visualBus(index)) emit busReset(bus);
        device.current.peaks = {};
        if (device.spectrum) device.spectrum->reset();
        emit meterReset(index);
    }
}

void AudioSession::found(const char *name, uint32_t id, const pa_cvolume &levels,
                         const pa_channel_map &map, bool muted, bool includesVolume) {
    for (int index = 0; index < endpointCount; ++index) {
        auto &device = devices[index];
        if (device.name.isEmpty() || device.name != name)
            continue;

        device.seen = true;
        device.misses = 0;
        // An older query can finish after a drag or a mute click. Preserve
        // the local edit until a fresh query can confirm the server state.
        const bool replaced = device.current.id != id;
        if (replaced && device.current.id != noDevice)
            closeMeter(index);
        if (replaced) device.lastMeterAttempt = -2000;
        if (replaced || !device.volumeEdited) {
            device.levels = levels;
            device.channelMap = map;
            device.current.volume = pa_cvolume_max(&levels);
        }
        if (replaced || !device.muteEdited)
            device.current.muted = muted;
        if (index == microphone)
            if (auto c = cues::control()) c->notify(device.current.muted, replaced);
        device.current.id = id;
        device.current.offline = false;
        device.includesVolume = includesVolume;
        updateMeterScale(index);
        emit endpointChanged(index);
    }
}

void AudioSession::setRecordingSource(uint32_t source) {
    if (source == recordingSource) return;
    recordingSource = source;
    emit endpointChanged(microphone);
}

void AudioSession::complete(int query, bool ok) {
    if (!ok && query == recordersQuery) {
        nextRecorders.clear();
        nextRecorderSerials.clear();
        nextVoiceInputs.clear();
    } else
        incomplete |= !ok;
    pendingQueries &= ~query;
    if (pendingQueries)
        return;

    // A meter can keep the source running and PipeWire's Pulse bridge can
    // report IDLE on a muted source even as recordings receive silence.
    // Use the actual uncorked streams plus fresh VAD frames from the graph.
    const auto &mic = devices[microphone];
    const bool online = !incomplete && mic.seen && mic.name == "voice_out" && mic.current.id != noDevice;
    const bool direct = online && nextRecorders.contains(mic.current.id);
    // A DSP chain can leave the Pulse source unset or point it at a filter.
    // Pulse can also report IDLE to this connection during an active call.
    // Check indirect recorders only when the meter or mute warning needs them.
    if (online && !direct && (mic.current.muted || !mic.active) && metersVisible())
        voiceLinks.setRecorders(nextRecorderSerials);
    else
        voiceLinks.setRecorders({});
    if (!voiceLinks.active()) setRecordingSource(direct ? mic.current.id : noDevice);

    // Associate a headset microphone only with the observed input feeding
    // voice_in. Its configured target can be stale after moves or unplug.
    if (incomplete)
        nextCards.clear();
    else if (nextVoiceInputs.size() == 1) {
        auto input = nextInputCards.constFind(nextVoiceInputs.first());
        if (input != nextInputCards.cend())
            nextCards.insert(input->first, input->second);
    }
    if (cards != nextCards) {
        cards = nextCards;
        emit hardwareCardsChanged();
    }
    if (incomplete) {
        for (auto &[id, tap] : participantMonitors)
            closeParticipantMonitor(tap);
        return;
    }

    if (sources != nextSources) {
        sources = nextSources;
        emit captureDevicesChanged();
    }
    sinkNames = nextSinkNames;
    currentApplications = nextApplications;
    updateParticipantMonitors();
    for (int index = 0; index < endpointCount; ++index) {
        auto &device = devices[index];
        if (!device.name.isEmpty() && !device.seen && ++device.misses == 3) {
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

    // Wait for a complete snapshot before starting another refresh.
    if (pendingQueries)
        return;

    pendingQueries = sinksQuery | sourcesQuery | applicationsQuery | recordersQuery;
    incomplete = false;
    nextApplications.clear();
    nextSinkNames.clear();
    nextSources.clear();
    nextRecorders.clear();
    nextRecorderSerials.clear();
    nextVoiceInputs.clear();
    nextCards.clear();
    nextInputCards.clear();
    for (auto &device : devices) {
        device.seen = false;
        device.volumeEdited = device.muteEdited = false;
    }

    auto track = [this](int query, pa_operation *operation) {
        if (operation)
            release(operation);
        else
            complete(query, false);
    };

    release(pa_context_get_server_info(
        context,
        [](auto *, const pa_server_info *info, void *data) {
            auto *session = static_cast<AudioSession *>(data);
            if (info)
                session->defaultSink = info->default_sink_name;
        },
        this));

    track(sinksQuery, pa_context_get_sink_info_list(
                          context,
                          [](auto *, const pa_sink_info *info, int end, void *data) {
                              auto *session = static_cast<AudioSession *>(data);
                              if (end)
                                  session->complete(sinksQuery, end > 0);
                              else {
                                  const auto name = QString::fromUtf8(info->name);
                                  session->nextSinkNames.insert(info->index, name);
                                  if (name.startsWith("alsa_output.")) {
                                      const int card = alsaCard(info->proplist);
                                      if (card >= 0)
                                          session->nextCards.insert(name, card);
                                  }
                                  session->found(info->name, info->index, info->volume, info->channel_map,
                                                 info->mute, flag(info->proplist, "monitor.channel-volumes"));
                              }
                          },
                          this));

    track(sourcesQuery, pa_context_get_source_info_list(
                            context,
                            [](auto *, const pa_source_info *info, int end, void *data) {
                                auto *session = static_cast<AudioSession *>(data);
                                if (end) {
                                    session->complete(sourcesQuery, end > 0);
                                    return;
                                }
                                session->nextSources.append(info->index);
                                const auto name = QString::fromUtf8(info->name);
                                if (name.startsWith("alsa_input.") && info->monitor_of_sink == noDevice) {
                                    const int card = alsaCard(info->proplist);
                                    if (card >= 0)
                                        session->nextInputCards.insert(info->index, {name, card});
                                }
                                if (session->devices[microphone].name == info->name) {
                                    session->devices[microphone].active = info->state == PA_SOURCE_RUNNING;
                                    session->found(info->name, info->index, info->volume,
                                                   info->channel_map, info->mute, true);
                                }
                            },
                            this));

    track(recordersQuery, pa_context_get_source_output_info_list(
                              context,
                              [](pa_context *ctx, const pa_source_output_info *info, int end, void *data) {
                                  auto *session = static_cast<AudioSession *>(data);
                                  if (end) {
                                      session->complete(recordersQuery, end > 0);
                                      return;
                                  }
                                  const QByteArray node = pa_proplist_gets(info->proplist, "node.name");
                                  if (node == "voice_in")
                                      session->nextVoiceInputs.append(info->source);
                                  else if (info->client != pa_context_get_index(ctx) && recorder(info, node)) {
                                      if (info->source != PA_INVALID_INDEX)
                                          session->nextRecorders.append(info->source);
                                      const QByteArray serial = pa_proplist_gets(info->proplist, "object.serial");
                                      if (auto id = serial.toULongLong()) session->nextRecorderSerials.insert(id);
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
                  if (node.startsWith("matrix_") ||
                      (node.startsWith("bus_") && node.endsWith("_out")))
                      return;

                  const QString app =
                      QString::fromUtf8(pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME));
                  auto prop = [info](const char *key) {
                      return QString::fromUtf8(pa_proplist_gets(info->proplist, key));
                  };
                  auto title = prop(PA_PROP_MEDIA_NAME);
                  if (title.isEmpty()) title = QString::fromUtf8(info->name);
                  auto serial = prop("object.serial");
                  if (serial.isEmpty()) serial = QString::number(info->client) + '-' + QString::number(info->index);
                  const bool managed = flag(info->proplist, "fluxer.managed") &&
                                       node == "fluxer-user-" + prop("fluxer.user.id");
                  session->nextApplications.append({info->index, info->sink, app.isEmpty() ? node : app,
                      prop(PA_PROP_APPLICATION_PROCESS_BINARY), title, node, serial, info->channel_map,
                      bool(info->mute) || pa_cvolume_is_muted(&info->volume),
                      prop(PA_PROP_APPLICATION_PROCESS_ID).toUInt(), prop(PA_PROP_APPLICATION_ID),
                      bool(info->corked), !prop("target.object").isEmpty() || !prop("node.target").isEmpty(),
                      managed ? prop("target.object") : QString{}});
              },
              this));
}

void AudioSession::poll() {
    int result = 0;
    for (int i = 0; i < 32 && pa_mainloop_iterate(loop, 0, &result) > 0; ++i) {
    }
    if (voiceLinks.active()) {
        const auto &mic = devices[microphone];
        if (!metersVisible() || (!mic.current.muted && mic.active) || mic.current.id == noDevice)
            voiceLinks.setRecorders({});
        setRecordingSource(voiceLinks.poll() ? mic.current.id : noDevice);
    }
    const auto now = elapsed.elapsed();
    const auto elapsedMs = now - lastPollTime;
    lastPollTime = now;
    if (now >= nextDeviceRefresh) {
        refresh();
        nextDeviceRefresh = now + deviceRefreshInterval;
    }

    for (int index = 0; index < endpointCount; ++index) {
        auto &device = devices[index];
        const bool capture = index == microphone && wantsVoiceCapture();
        // Mute changes can switch a live stream between passive and active
        // without changing views. Never delay that transition as a failed open.
        if (device.activeCapture != capture)
            device.lastMeterAttempt = -2000;
        const bool meter = metersVisible() && (index != microphone || device.active || voiceMicInUse());
        const bool watching = index == microphone ? capture : visual.selected(index) || (watchedBuses & visualBus(index));
        if ((!meter && !watching) || device.reserved || !ready() || device.current.id == noDevice) {
            if (device.stream) {
                // Reopening a deliberately hidden meter should not wait for
                // the two-second retry interval used for failed connections.
                if (!meter && !watching && pa_stream_get_state(device.stream) == PA_STREAM_READY)
                    device.lastMeterAttempt = -2000;
                closeMeter(index);
            }
            continue;
        }

        if (device.stream &&
            (device.meterSource != device.name || device.activeCapture != capture ||
             !PA_STREAM_IS_GOOD(pa_stream_get_state(device.stream))))
            closeMeter(index);
        openMeter(index);
        if (!device.stream || device.meterSource == device.name) {
            device.current.peaks.advance(device.meterScale, elapsedMs);
            if (metersVisible() && device.spectrum &&
                device.spectrum->advance(device.meterScale, elapsedMs, performance.extraBass()))
                emit spectrumUpdated(index, device.spectrum->frame());
        }
    }
    advanceParticipantMonitors(elapsedMs);
    const bool updateReadout = now >= nextReadout;
    if (updateReadout)
        nextReadout = now - now % readoutInterval + readoutInterval;
    if (meterView != MeterView::Hidden) emit metersUpdated(updateReadout);
}

void AudioSession::openMeter(int index) {
    auto &device = devices[index];
    if (device.stream || elapsed.elapsed() - device.lastMeterAttempt < 2000)
        return;

    device.lastMeterAttempt = elapsed.elapsed();
    const pa_sample_spec spec{PA_SAMPLE_FLOAT32NE, 48000, uint8_t(index == microphone ? 1 : 2)};
    auto *properties = pa_proplist_new();
    device.activeCapture = index == microphone && wantsVoiceCapture();
    pa_proplist_sets(properties, "node.passive", device.activeCapture ? "false" : "true");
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
            if (device->meterSource == device->name && !device->reserved) {
                const auto *samples = static_cast<const float *>(buffer);
                const int channels = pa_stream_get_sample_spec(stream)->channels;
                const auto frames = length / sizeof(float) / channels;
                auto &session = *device->session;
                if (samples) {
                    device->current.peaks.collect(samples, frames, channels);
                    // A socket client or detached visual can keep this stream
                    // running while the Mixer is hidden.
                    if (session.metersVisible() && device->spectrum && device->meterScale != Peaks::Pair{})
                        device->spectrum->collect(samples, frames, channels);
                }
                const int bus = session.watchedBuses & session.visualBus(device->index);
                if (bus && channels == 2 && session.visualAvailable(device->index) &&
                    device->meterScale != Peaks::Pair{} && !device->current.muted) {
                    emit session.busSamples(bus, samples, int(frames), device->meterScale,
                                            float(pa_sw_volume_to_linear(device->current.volume)),
                                            device->includesVolume);
                }
                if (session.visual.selected(device->index) && session.visualAvailable(device->index) &&
                    (device->index != microphone || device->activeCapture)) {
                    session.visual.collect(device->index, samples, frames, channels, device->meterScale,
                                           float(pa_sw_volume_to_linear(device->current.volume)),
                                           session.elapsed.elapsed(), device->includesVolume);
                }
            }
            pa_stream_drop(stream);
        },
        &device);

    pa_buffer_attr attributes;
    std::memset(&attributes, 255, sizeof(attributes));
    attributes.fragsize = pa_usec_to_bytes(captureFragmentMs * PA_USEC_PER_MSEC, &spec);
    const QByteArray source = index == microphone ? device.name : device.name + ".monitor";
    const auto flags = pa_stream_flags_t(PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY);
    if (pa_stream_connect_record(device.stream, source, &attributes, flags) < 0)
        closeMeter(index);
}

void AudioSession::closeMeter(int index, bool closing) {
    auto &device = devices[index];
    visual.clear(index);
    if (const int bus = watchedBuses & visualBus(index)) emit busReset(bus);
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
    if (device.spectrum) device.spectrum->reset();
    if (!closing)
        emit meterReset(index);
}
