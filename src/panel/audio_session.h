#pragma once
#include "peaks.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <array>
#include <pulse/pulseaudio.h>

class AudioSession : public QObject {
    Q_OBJECT

  public:
    static constexpr int endpointCount = 8;
    static constexpr int microphone = 0;
    static constexpr uint32_t noDevice = PA_INVALID_INDEX;

    struct Application {
        uint32_t index;
        uint32_t sink;
        QString name;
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

    bool bindEndpoint(int index, const QByteArray &name);
    void start();
    bool setVolume(int index, int tenthsDb);
    bool setMuted(int index, bool muted);
    void moveApplication(uint32_t application, int destination);

  signals:
    void endpointChanged(int index);
    void applicationsChanged();
    void captureDevicesChanged();
    void metersUpdated(bool updateReadout);
    void meterReset(int index);

  private:
    struct Device {
        Endpoint current;
        QByteArray name;
        QByteArray meterSource;
        pa_stream *stream = nullptr;
        pa_cvolume levels{};
        pa_channel_map channelMap{};
        Peaks::Pair meterScale{};
        bool includesVolume = false;
        bool volumeEdited = false;
        bool muteEdited = false;
        bool seen = false;
        bool active = false;
        int misses = 0;
        qint64 lastMeterAttempt = -2000;
    };

    bool ready() const;
    void connectAudio();
    void disconnectAudio(bool shutdown = false);
    void refresh();
    void complete(int query, bool ok);
    void found(const char *name, uint32_t id, const pa_cvolume &volume, const pa_channel_map &map,
               bool muted, bool includesVolume);
    void updateMeterScale(int index);
    void poll();
    void openMeter(int index);
    void closeMeter(int index, bool closing = false);
    static void release(pa_operation *operation);

    pa_mainloop *loop = nullptr;
    pa_context *context = nullptr;
    QTimer timer;
    QElapsedTimer elapsed;
    int tick = 0;
    int pendingQueries = 0;
    bool incomplete = false;
    QByteArray defaultSink;
    std::array<Device, endpointCount> devices;
    QList<Application> currentApplications;
    QList<Application> nextApplications;
    QList<uint32_t> sources, nextSources;
};
