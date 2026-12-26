#pragma once

#include <QMap>
#include <QStringList>
#include <array>
#include <deque>
#include <limits>
#include <memory>

namespace MatrixMeters {
constexpr float Missing = std::numeric_limits<float>::quiet_NaN();
constexpr qint64 HourMs = 3600000;
constexpr int MaxChannels = 32;

enum class EventKind { InterSample, SampleOver, FullScaleRun };
struct Event {
    qint64 at;
    QString channel;
    float peak;
    EventKind kind;
};
struct Reading {
    qint64 at = 0;
    float momentary = Missing, shortTerm = Missing, integrated = Missing, range = Missing;
    float truePeak = Missing, samplePeak = Missing, correlation = Missing;
    bool gap = true;
};
struct History {
    Reading current;
    std::deque<Reading> readings;
    std::deque<Event> events;
    void add(const Reading &point, const QList<Event> &overloads = {});
    void expire(qint64 now);
};

// Feeds must use the same interleaved channel order as the channel labels.
// The analyzer is owned by a worker. It is never called by the audio thread.
class Analyzer {
  public:
    Analyzer(unsigned rate, const QStringList &channels);
    ~Analyzer();
    void feed(const float *samples, size_t frames, qint64 at, History &history);

  private:
    struct State;
    std::unique_ptr<State> state;
};

struct Target {
    QString endpoint;
    int output = -1, slot = -1;
    bool reserved = false;
    bool operator==(const Target &o) const {
        return endpoint == o.endpoint && output == o.output && slot == o.slot && reserved == o.reserved;
    }
};
using Targets = QMap<QString, Target>;
struct Snapshot {
    unsigned rate = 0;
    QStringList channels;
    QString status;
    double latencyMs = -1;
    Reading reading;
    size_t events = 0;
};
struct TestTone {
    qint64 startNs = 0;
    QStringList keys;
};
constexpr int TestCount = 5, TestPeriodMs = 1500;
struct Engine {
    Engine();
    ~Engine();
    void monitor(const Targets &targets);
    QMap<QString, Snapshot> snapshot() const;
    History history(const QString &key) const;
    void reset(const QString &key);
    void test(const TestTone &tone);

  private:
    struct Worker;
    std::unique_ptr<Worker> worker;
};
double suggestedDelay(double measuredMs, double otherMs);
qint64 monotonicNs();
} // namespace MatrixMeters
