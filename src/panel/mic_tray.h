#pragma once

#include <QPainter>
#include <QSystemTrayIcon>
#include <QTimer>
#include <optional>

class MicTray : public QSystemTrayIcon {
  public:
    explicit MicTray(QObject *parent = nullptr) : QSystemTrayIcon(parent) {
        restore.setSingleShot(true);
        restore.setTimerType(Qt::PreciseTimer);
        restore.setInterval(10000);
        connect(&restore, &QTimer::timeout, this, [this] { setIcon(application); });
        setIcon(application);
        setToolTip("Audio Matrix · Voice Mic unavailable");
    }

    void updateStatus(std::optional<bool> muted, bool hardware) {
        if (muted == previous && hardware == locked) return;
        locked = hardware;
        setToolTip(!muted ? "Audio Matrix · Voice Mic unavailable" :
                   hardware ? "Audio Matrix · Muted on headset" :
                   *muted ? "Audio Matrix · Voice Mic muted" : "Audio Matrix · Voice Mic unmuted");
        if (muted == previous) return;
        restore.stop();
        if (muted.value_or(false)) {
            setIcon(red);
        } else if (muted && previous.value_or(false)) {
            setIcon(green);
            restore.start();
        } else {
            setIcon(application);
        }
        previous = muted;
    }

  private:
    static QIcon microphone(bool muted) {
        QIcon icon;
        for (const int size : {16, 22, 24, 32, 48, 64, 128}) {
            QPixmap image(size, size);
            image.fill(Qt::transparent);
            QPainter pen(&image);
            pen.scale(size / 24., size / 24.);
            pen.setRenderHint(QPainter::Antialiasing);
            const QColor ink = muted ? QColor("#ff4956") : QColor("#29d876");
            pen.setPen(QPen(ink, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            pen.drawRoundedRect(QRectF(8.5, 2, 7, 12), 3.5, 3.5);
            pen.drawArc(QRectF(5, 4, 14, 14), 180 * 16, 180 * 16);
            pen.drawLine(12, 18, 12, 22);
            pen.drawLine(9, 22, 15, 22);
            if (muted) {
                pen.setCompositionMode(QPainter::CompositionMode_Clear);
                pen.setPen(QPen(Qt::transparent, 5, Qt::SolidLine, Qt::RoundCap));
                pen.drawLine(3, 3, 21, 21);
                pen.setCompositionMode(QPainter::CompositionMode_SourceOver);
                pen.setPen(QPen(ink, 2.4, Qt::SolidLine, Qt::RoundCap));
                pen.drawLine(3, 3, 21, 21);
            }
            pen.end();
            icon.addPixmap(image);
        }
        return icon;
    }

    QIcon application{":/audio-matrix.svg"}, red = microphone(true), green = microphone(false);
    QTimer restore;
    std::optional<bool> previous;
    bool locked = false;
};
