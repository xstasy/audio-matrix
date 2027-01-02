#pragma once

#include "mixer_spectrum.h"
#include "peaks.h"
#include <QFrame>
#include <QImage>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <algorithm>
#include <array>

class MeterFader : public QSlider {
  public:
    explicit MeterFader(bool microphone);
    void refreshTheme();
    void showLevels(const Peaks &peaks);
    void showSpectrum(const SpectrumFrame &frame);
    bool spectrumMode() const { return spectrumEnabled; }
    QRect peakMark(int side) const;
    int railCenter(int side) const;
    int segments() const;
    QRect segment(int side, int row) const;
    QColor segmentColor(int row) const;
    QRect litRail(int side) const;
    QRect capLight() const;

  protected:
    bool event(QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;

  private:
    friend class ChannelStrip;
    void drawScale(QPainter &p) const;
    void drawTrack(QPainter &p) const;
    QRect spectrumTrack() const;
    QRect spectrumRect(int side) const;
    void drawSpectrum(QPainter &p, int side);
    bool inspectFrequency(QPoint pos);
    void drawLeds(QPainter &p) const;
    void drawCap(QPainter &p) const;
    bool onFader(QPoint pos) const;
    int center() const;
    int capWidth() const;
    static constexpr int maxCapHeight = 46;
    static constexpr int spectrumCapHeight = 38;
    int capHeight() const {
        return spectrumEnabled ? spectrumCapHeight : std::min(maxCapHeight, capWidth() + 7);
    }
    int railX(int side) const;
    int railWidth() const;
    int tickY(int value) const;
    int valueAt(int y) const;
    int meterRow(float db) const;
    int dragOffset = 0, pointerY = 0;
    QPixmap scale, litScale;
    Peaks::Pair levels{-72, -72}, peaks{-72, -72};
    bool spectrumEnabled = false;
    SpectrumFrame spectrum{};
    QImage raster;
};

class ChannelStrip : public QFrame {
  public:
    static constexpr int minimumStripWidth = 83;
    static constexpr int labelledStripWidth = 128;
    ChannelStrip(const QString &title, bool microphone, bool selectable);
    QPushButton *addMute(const QString &label, int output = -1);
    void setCompact(bool enabled, int commonWidth = 0, int playbackControls = 4);
    void setSpectrumMode(bool enabled);
    QRect controlsRect() const { return buttonPanel; }
    bool isCompact() const { return compact; }
    void refreshTheme();
    void setKeyboardSelected(bool selected);
    void setMutedSpeechWarning(bool enabled);
    void setGain(const QString &value);
    void setReadings(const Peaks &peaks);
    static QRect statusLight(const QPushButton *button);
    QPushButton *header;
    MeterFader *fader;

  protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;

  private:
    struct SpeechWarning;
    SpeechWarning *warning = nullptr;
    void drawPanel(QPainter &p) const;
    QRect readingRect(int side) const;
    void arrangeButtons();
    // Slots in the compact panel, in reading order. Disabled sends leave their slots empty.
    std::array<QPushButton *, 4> buttons{}; // A0, A1, Mute, A2
    QRect buttonPanel;
    int bankWidth = 0, controlCount = 4, bottom = 141;
    QSpacerItem *gainSpace;
    bool compact = false;
    bool keyboardSelected = false;
    QString gain = "—";
    QStringList readings{"—", "—"};
    QPixmap surface;
};
