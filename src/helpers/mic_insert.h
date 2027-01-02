#pragma once
#include <QJsonObject>
#include <memory>

struct pw_core;
namespace Matrix {
// Keep Voice Mic's public endpoint stable while EasyEffects rebuilds.
class MicInsert {
    struct Impl;
    std::unique_ptr<Impl> impl;
  public:
    explicit MicInsert(pw_core *core);
    ~MicInsert();
    static QJsonObject processed(QJsonObject voice);
    static QJsonObject output(const QJsonObject &voice);
};
} // namespace Matrix
