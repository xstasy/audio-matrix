#include "channel_strip.h"
#include "gain.h"
#include "mixer_theme.h"
#include <QtTest>

class StripTest : public QObject {
    Q_OBJECT
  private slots:
    void gainLimits() {
        for (bool microphone : {false, true}) {
            QCOMPARE(Gain::volume(Gain::silence, microphone), PA_VOLUME_MUTED);
            QCOMPARE(Gain::position(PA_VOLUME_MUTED), Gain::silence);
            QCOMPARE(Gain::volume(0, microphone), PA_VOLUME_NORM);
            auto max = Gain::volume(250, microphone);
            QVERIFY(std::abs(pa_sw_volume_to_linear(max) - (microphone ? 1.33 : 1.0)) < .0001);
            QCOMPARE(Gain::position(max), microphone ? 25 : 0);
            for (int step = Gain::silence; step <= (microphone ? 25 : 0); ++step)
                QCOMPARE(Gain::position(Gain::volume(step, microphone)), step);
        }
    }

    void inputAndReset() {
        for (bool mic : {false, true}) {
            ChannelStrip strip(mic ? "Microphone" : "Game", mic, true);
            auto button = strip.addMute("Mute");
            strip.resize(155, 720);
            strip.show();
            QCoreApplication::processEvents();
            auto f = strip.fader;
            QTest::keyClick(f, Qt::Key_End);
            QCOMPARE(f->value(), mic ? 25 : 0);
            QTest::keyClick(f, Qt::Key_Home);
            QCOMPARE(f->value(), Gain::silence);
            auto top = QPoint(f->width() / 2 + 8, 32);
            QTest::mousePress(f, Qt::LeftButton, {}, top);
            QCOMPARE(f->value(), f->maximum());
            QTest::mouseMove(f, QPoint(top.x(), f->height() - 3));
            QTest::mouseRelease(f, Qt::LeftButton);
            QCOMPARE(f->value(), Gain::silence);
            QTest::mouseClick(f, Qt::LeftButton, {}, QPoint(f->railCenter(0), 100));
            QCOMPARE(f->value(), Gain::silence);
            QTest::mouseDClick(f, Qt::LeftButton);
            QCOMPARE(f->value(), 0);
            QTest::keyClick(f, Qt::Key_Down);
            QCOMPARE(f->value(), -1);
            auto led = ChannelStrip::statusLight(button);
            QTest::keyClick(button, Qt::Key_Space);
            QVERIFY(button->isChecked());
            QVERIFY(ChannelStrip::statusLight(button).y() > led.y());
            QCOMPARE(f->value(), -1);
        }
    }

    void themeAndRailGeometry() {
        ChannelStrip strip("Media", false, true);
        strip.addMute("M");
        strip.resize(155, 740);
        strip.show();
        QCoreApplication::processEvents();
        auto f = strip.fader;
        Peaks data;
        data.level = {-2, -47};
        data.hold = {0, -20};
        f->showLevels(data);
        QVERIFY(f->litRail(0).height() > f->litRail(1).height());
        QCOMPARE(f->litRail(0).bottom(), f->litRail(1).bottom());
        QCOMPARE(f->litRail(0).center().x(), f->segment(0, 0).center().x());
        const auto cap = f->capLight();
        f->setValue(-60);
        QVERIFY(f->capLight().top() > cap.top());
        auto original = strip.grab().toImage();
        for (int index : {1, 2, 3, 0}) {
            MixerTheme::select(index);
            strip.refreshTheme();
            QCOMPARE(f->segmentColor(0), mixerTheme().low);
            QCOMPARE(f->segmentColor(f->segments() - 1), mixerTheme().hot);
            QCOMPARE(strip.grab().toImage() == original, index == 0);
            QCOMPARE(f->value(), -60);
        }
        data.level = {-72, -72};
        f->showLevels(data);
        QVERIFY(f->litRail(0).isEmpty());
        QVERIFY(!f->peakMark(0).isEmpty());
    }

    void peakMarkers() {
        ChannelStrip strip("Game", false, true);
        strip.addMute("M");
        strip.show();
        auto f = strip.fader;
        Peaks data;
        data.level = {-6, -20};
        data.hold = {0, -12};
        for (auto size : {QSize(132, 611), QSize(156, 740), QSize(245, 910)}) {
            strip.resize(size);
            QCoreApplication::processEvents();
            f->showLevels(data);
            strip.setReadings(data);
            QVERIFY(!strip.grab().isNull());
            QVERIFY(f->peakMark(0).top() < f->peakMark(1).top());
            for (int side : {0, 1}) {
                QVERIFY(f->rect().contains(f->peakMark(side)));
                QVERIFY(std::abs(f->peakMark(side).center().x() - f->railCenter(side)) <= 1);
            }
            f->showLevels({});
            QVERIFY(f->peakMark(0).isEmpty());
            QVERIFY(f->peakMark(1).isEmpty());
        }
    }
};
QTEST_MAIN(StripTest)
#include "channel_strip.moc"
