#pragma once
#include <QString>
#include <memory>

class StreamEffect {
    struct Host;
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    StreamEffect();
    ~StreamEffect();
    StreamEffect(const StreamEffect &) = delete;
    StreamEffect &operator=(const StreamEffect &) = delete;
    bool open(const QString &busEndpoint, const QString &caption, bool normalize, float target, float trim,
              quint64 ownerSerial);
    QString sink() const;
    QString target() const;
    void transferredTo(const QString &busEndpoint);
    bool alive() const;
    bool ready() const;
    void adjust(float trim, bool muted);
    float correction() const;
    bool limited() const;
};
