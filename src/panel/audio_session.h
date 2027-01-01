#pragma once
#include "meter_performance.h"
#include "mixer_spectrum.h"
#include "peaks.h"
#include "visual_audio.h"
#include "voice_links.h"
#include "../layout.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QChronoTimer>
#else
#include <QTimer>
#endif
#include <array>
#include <map>
#include <memory>
#include <pulse/pulseaudio.h>

class AudioSession : public QObject {
    Q_OBJECT

  public:
    static constexpr int endpointCount = MatrixLayout::MaxBuses + 4;
    static constexpr int microphone = 0;
    static constexpr uint32_t noDevice = PA_INVALID_INDEX;

    struct Application {
        uint32_t index;
        uint32_t sink;
        QString name, binary, title, node, serial;
        pa_channel_map channels{};
        bool muted = false;
        uint32_t pid = 0;
        QString desktopId;
        bool corked = false;
        bool explicitTarget = false;
        QString participantTarget;
        QString caption() const { return title.isEmpty() || title == name ? name : name + "  ·  " + title; }
    };

    struct Endpoint {
        uint32_t id = noDevice;
        pa_volume_t volume = PA_VOLUME_MUTED;
        bool muted = false;
        bool offline = false;
        Peaks peaks;
    };

    AudioSession();
    ~AudioSession() override;

    const Endpoint &endpoint(int index) const;
    const QList<Application> &applications() const;
    bool isDefaultSink(int index) const;
    bool voiceMicInUse() const {
        return recordingSource != noDevice && recordingSource == devices[microphone].current.id;
    }
    const QMap<QString, int> &hardwareCards() const { return cards; }

    bool bindEndpoint(int index, const QByteArray &name);
    void start();
    // Only the Mixer requests active mic levels. Nodes shares the channel
    // meters, and EQ editors need only the display clock.
    enum class MeterView { Hidden, Mixer, Nodes, Editor };
    void setMeterView(MeterView view);
    void setDisplayRefreshRate(qreal hz);
    void setSpectrumEnabled(int index, bool enabled);
    void setParticipantMonitor(const QString &userId);
    void setParticipantMeters(const QSet<QString> &ids);
    Endpoint participantMeter(const QString &id) const;
    void setVisualInputs(const QList<Viz::Input> &inputs, Viz::LevelMode mode, int bands = 512);
    Viz::Frame visualFrame();
    void watchVisualBuses(int mask);
    bool visualAvailable(int index) const;
    bool spectrumEnabled(int index) const { return bool(devices[index].spectrum); }
    qreal displayHz() const { return displayRefreshRate; }
    void setMeterPerformance(MeterPerformance performance);
    MeterPerformance meterPerformance() const { return performance; }
    double meterTargetHz() const { return performance.targetHz(displayRefreshRate); }
    void reserveOutput(int index, bool reserved);
    bool setVolume(int index, int tenthsDb);
    bool setMuted(int index, bool muted);
    bool moveApplication(uint32_t application, const QString &sink);
    void finishMoves();
    QString sinkName(uint32_t index) const { return sinkNames.value(index); }
    bool hasSink(const QString &name) const { return sinkNames.values().contains(name); }
    void setEffectTarget(const QString &name, const QString &bus);
    QString destination(uint32_t sink) const;

  signals:
    void endpointChanged(int index);
    void applicationsChanged();
    void captureDevicesChanged();
    void hardwareCardsChanged();
    void metersUpdated(bool updateReadout);
    void displayRefreshRateChanged(qreal hz);
    void spectrumUpdated(int index, const SpectrumFrame &frame);
    // Interleaved 48 kHz stereo, borrowed for direct connections only.
    void participantSamples(const QString &userId, const float *stereo, int frames);
    void meterReset(int index);
    // Only Aux (1) and Media (2). Borrowed stereo buffers, direct connections only.
    void busSamples(int bus, const float *data, int frames, Peaks::Pair scale, float gain, bool includesVolume);
    void busReset(int bus);
    void sampleSharingChanged(bool enabled);

  private:
    struct Device {
        AudioSession *session = nullptr;
        int index = -1;
        Endpoint current;
        QByteArray name;
        QByteArray meterSource;
        pa_stream *stream = nullptr;
        pa_cvolume levels{};
        pa_channel_map channelMap{};
        Peaks::Pair meterScale{};
        std::unique_ptr<MixerSpectrum> spectrum;
        bool includesVolume = false;
        bool volumeEdited = false;
        bool muteEdited = false;
        bool seen = false;
        bool active = false;
        bool activeCapture = false;
        bool reserved = false;
        int misses = 0;
        qint64 lastMeterAttempt = -2000;
    };

    struct ParticipantMonitor {
        AudioSession *session = nullptr;
        QString id;
        QByteArray source;
        pa_stream *stream = nullptr;
        uint32_t sink = noDevice;
        Endpoint current;
    };

    bool ready() const;
    void connectAudio();
    void disconnectAudio(bool shutdown = false);
    void refresh();
    void complete(int query, bool ok);
    void setRecordingSource(uint32_t source);
    void found(const char *name, uint32_t id, const pa_cvolume &volume, const pa_channel_map &map,
               bool muted, bool includesVolume);
    void updateMeterScale(int index);
    void updateMeterInterval();
    void resetMixerSpectra();
    bool wantsVoiceCapture() const;
    void updateVoiceCapture(bool wasActive);
    void poll();
    void updateParticipantMonitors();
    void openParticipantMonitor(ParticipantMonitor &tap, const QString &id, const QByteArray &source, uint32_t sink);
    void closeParticipantMonitor(ParticipantMonitor &tap, bool closing = false);
    void advanceParticipantMonitors(qint64 elapsedMs);
    void openMeter(int index);
    void closeMeter(int index, bool closing = false);
    static void release(pa_operation *operation);

    QString participantId;
    QSet<QString> participantMeterIds;
    // Entries have stable addresses for Pulse callbacks as callers come and go.
    std::map<QString, ParticipantMonitor> participantMonitors;
    pa_mainloop *loop = nullptr;
    pa_context *context = nullptr;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QChronoTimer timer;
#else
    QTimer timer;
#endif
    QElapsedTimer elapsed;
    qint64 lastPollTime = 0;
    qint64 nextDeviceRefresh = 0;
    qint64 nextReadout = 0;
    qreal displayRefreshRate = 60.;
    MeterPerformance performance;
    Viz::Audio visual;
    int watchedBuses = 0;
    int visualBus(int index) const;
    int pendingQueries = 0;
    bool incomplete = false;
    MeterView meterView = MeterView::Nodes;
    bool metersVisible() const { return meterView == MeterView::Mixer || meterView == MeterView::Nodes; }
    QByteArray defaultSink;
    QHash<uint32_t, QString> sinkNames, nextSinkNames;
    QHash<QString, QString> effectTargets;
    std::array<Device, endpointCount> devices;
    QList<Application> currentApplications;
    QList<Application> nextApplications;
    QList<uint32_t> sources, nextSources;
    uint32_t recordingSource = noDevice;
    QList<uint32_t> nextRecorders, nextVoiceInputs;
    QSet<quint64> nextRecorderSerials;
    VoiceLinks voiceLinks;
    QMap<QString, int> cards, nextCards;
    QHash<uint32_t, QPair<QString, int>> nextInputCards;
};
