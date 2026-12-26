#pragma once
#include "../eq.h"
#include <QSettings>
namespace MatrixMeters {
// PipeWire names include the profile (e.g. Headphones vs S/PDIF on one card).
inline QString delayKey(int output, const QString &device) {
    return output == 2 ? QStringLiteral("stream") : "devices/" + QString::fromLatin1(device.toUtf8().toHex());
}
inline unsigned savedDelay(int output, const QString &device) {
    if (device.isEmpty())
        return 0;
    QSettings settings("LocalAudio", "OutputDelay");
    return std::min(settings.value(delayKey(output, device), 0).toUInt(), eq::MaxDelayUs);
}
inline void restoreDelay(int output, const QString &device) {
    eq::setDelayUs(output, savedDelay(output, device));
}
inline bool saveDelay(int output, const QString &device, unsigned us) {
    if (device.isEmpty() || us > eq::MaxDelayUs || output < 0 || output >= eq::Outputs)
        return false;
    QSettings settings("LocalAudio", "OutputDelay");
    settings.setValue(delayKey(output, device), us);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;
    eq::setDelayUs(output, us);
    return true;
}
} // namespace MatrixMeters
