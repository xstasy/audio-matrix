#pragma once
#include <QJsonObject>
#include <QStringList>
#include <memory>

// A single caller at 48 kHz. configure() and warnings() belong to the control
// thread. Stop the one audio callback before destroying this object. The caller
// owns the final level and mute, even if a plugin is unavailable.
class ParticipantDsp {
public:
    ParticipantDsp();
    ~ParticipantDsp();
    bool configure(const QJsonObject &profile);
    void process(float *left, float *right, unsigned frames, bool audible = true) noexcept;
    void resetCues() noexcept;
    int cueModel() const;
    QStringList warnings() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
