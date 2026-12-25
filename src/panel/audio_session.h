#pragma once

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
        int volume = 0;
        bool muted = false;
        bool offline = false;
        float peak = -72.f;
        float peakHold = -72.f;
    };

    AudioSession();
    ~AudioSession() override;

    const Endpoint &endpoint(int index) const;
    const QList<Application> &applications() const;

    bool bindEndpoint(int index, const QByteArray &name);
    void start();
    bool setVolume(int index, int percent);
    bool setMuted(int index, bool muted);
    void moveApplication(uint32_t application, int destination);

  signals:
    void endpointChanged(int index);
    void applicationsChanged();
    void metersUpdated(bool updateReadout);
    void meterReset(int index);

  private:
    struct Device {
        Endpoint current;
        QByteArray name;
        QByteArray meterSource;
        pa_stream *stream = nullptr;
        pa_cvolume levels{};
        bool seen = false;
        bool active = false;
        int misses = 0;
        float incomingPeak = 0.f;
        int peakHoldTicks = 0;
        qint64 lastMeterAttempt = -2000;
    };

    bool ready() const;
    void connectAudio();
    void disconnectAudio(bool shutdown = false);
    void refresh();
    void complete(int query, bool ok);
    void found(const char *name, uint32_t id, const pa_cvolume &volume, bool muted);
    void poll();
    void openMeter(int index);
    void closeMeter(int index, bool closing = false);
    void updateMeter(Device &device);
    static void release(pa_operation *operation);

    pa_mainloop *loop = nullptr;
    pa_context *context = nullptr;
    QTimer timer;
    QElapsedTimer elapsed;
    int tick = 0;
    int pendingQueries = 0;
    bool incomplete = false;
    std::array<Device, endpointCount> devices;
    QList<Application> currentApplications;
    QList<Application> nextApplications;
};
