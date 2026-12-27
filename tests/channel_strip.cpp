#include "channel_strip.h"
#include "mixer_tabs.h"
#include "gain.h"
#include "mixer_theme.h"
#include "../src/voice/speech_activity.h"
#include <QProxyStyle>
#include <QtTest>

class StripTest : public QObject {
    Q_OBJECT
  private slots:
    void mutedSpeech() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto original = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
        auto *activity = voice::speechActivity();
        original.isNull() ? qunsetenv("XDG_RUNTIME_DIR") : qputenv("XDG_RUNTIME_DIR", original);
        QVERIFY(activity);

        ChannelStrip strip("Mic", true, true);
        strip.resize(155, 720);
        strip.show();
        QCoreApplication::processEvents();
        const auto edge = [&] { return strip.grab(QRect(1, 200, 5, 40)).toImage(); };
        const auto resting = edge();
        const auto fader = strip.fader->geometry();
        float frame[480];
        std::fill_n(frame, 480, 800.f);
        const auto speak = [&] {
            for (int i = 0; i < 12; ++i)
                activity->frame(.95f, frame);
        };
        speak();
        strip.setMutedSpeechWarning(true);
        QTest::qWait(80);
        QCOMPARE(edge(), resting);
        speak();
        QTRY_VERIFY_WITH_TIMEOUT(edge() != resting, 500);
        QCOMPARE(strip.fader->geometry(), fader);
        // A stalled filter must not leave a warning on screen.
        QTRY_COMPARE_WITH_TIMEOUT(edge(), resting, 500);
        speak();
        QTRY_VERIFY_WITH_TIMEOUT(edge() != resting, 500);
        strip.setMutedSpeechWarning(false);
        QCOMPARE(edge(), resting);
        strip.setMutedSpeechWarning(true);
        speak();
        QTRY_VERIFY_WITH_TIMEOUT(edge() != resting, 500);
        strip.hide();
        strip.show();
        QCOMPARE(edge(), resting);

        struct StillStyle : QProxyStyle {
            int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                          QStyleHintReturn *result) const override {
                return hint == SH_Widget_Animation_Duration ? 0
                    : QProxyStyle::styleHint(hint, option, widget, result);
            }
        };
        auto *style = new StillStyle;
        style->setParent(&strip);
        strip.setStyle(style);
        strip.setMutedSpeechWarning(true);
        speak();
        QTRY_VERIFY_WITH_TIMEOUT(edge() != resting, 500);
        const auto still = edge();
        for (int i = 0; i < 4; ++i) {
            speak();
            QTest::qWait(65);
            QCOMPARE(edge(), still);
        }
        strip.setMutedSpeechWarning(false);
        QCOMPARE(edge(), resting);
    }

    void responsiveTabs() {
        MatrixTabs tabs;
        auto *bar = static_cast<MixerTabBar *>(tabs.tabBar());
        const QIcon icon(NavigationIcons::draw(NavigationIcons::Mixer, Qt::white));
        for (int i = 0; i < 3; ++i) tabs.addTab(new QWidget, icon, QString{});
        for (QString title : {"Game", "Chat", "Music & video", "Aux", "Mic"}) {
            const int index = tabs.addTab(new QWidget, icon, QString(title).replace("&", "&&"));
            tabs.setTabToolTip(index, title);
        }
        auto *corner = new QWidget;
        auto *row = new QHBoxLayout(corner);
        row->setContentsMargins(0, 0, 0, 0);
        auto *more = new QPushButton("More");
        more->setFixedSize(36, 36);
        row->addWidget(more);
        row->addSpacing(220);
        tabs.setCornerWidget(corner);
        tabs.setChannelMenu(more, 3);
        tabs.setCurrentIndex(5);
        tabs.resize(640, 400);
        tabs.show();
        QCoreApplication::processEvents();
        QVERIFY(bar->compact());
        QVERIFY(!bar->usesScrollButtons());
        QVERIFY(!more->isVisible());
        QCOMPARE(bar->iconSize(), QSize(24, 24));
        QCOMPARE(tabs.tabToolTip(5), "Music & video");
        const int compactWidth = bar->tabRect(5).width();
        tabs.resize(1100, 400);
        QCoreApplication::processEvents();
        QVERIFY(!bar->compact());
        QVERIFY(bar->tabRect(5).width() > compactWidth);
        QCOMPARE(tabs.currentIndex(), 5);
        for (int i = 0; i < 12; ++i)
            tabs.insertTab(tabs.count() - 1, new QWidget, icon, QString("Additional %1").arg(i));
        tabs.setCurrentIndex(tabs.count() - 2);
        tabs.resize(640, 400);
        QCoreApplication::processEvents();
        QVERIFY(more->isVisible());
        QCOMPARE(tabs.currentIndex(), tabs.count() - 2);
        QVERIFY(tabs.isTabVisible(tabs.currentIndex()));
        QVERIFY(tabs.isTabVisible(tabs.count() - 1));
        for (const int width : {640, 895, 935, 920, 825, 650, 1250}) {
            tabs.resize(width, 400);
            QCoreApplication::processEvents();
            for (int i = 0; i < tabs.count(); ++i) {
                if (!tabs.isTabVisible(i)) continue;
                QVERIFY(bar->rect().contains(bar->tabRect(i)));
                QVERIFY(bar->tabRect(i).width() >= bar->minimumIconWidth());
            }
            QCOMPARE(tabs.currentIndex(), tabs.count() - 2);
        }
        QVERIFY(!more->isVisible());
        for (int i = 0; i < tabs.count(); ++i) QVERIFY(tabs.isTabVisible(i));
    }

    void narrowMeters() {
        ChannelStrip strip("Game", false, true);
        for (const auto *name : {"M", "A0", "A1", "A2"}) strip.addMute(name);
        strip.setCompact(true);
        strip.resize(ChannelStrip::minimumStripWidth, 515);
        strip.show();
        QCoreApplication::processEvents();
        QCOMPARE(strip.header->toolTip(), "Game");
        QCOMPARE(strip.width(), ChannelStrip::minimumStripWidth);
        for (auto *button : strip.findChildren<QPushButton *>()) QVERIFY(button->width() >= 20);
        const auto fader = strip.fader;
        const auto left = fader->segment(0, 0);
        const auto right = fader->segment(1, 0);
        QVERIFY(left.width() < 12);
        QVERIFY(left.right() < fader->capLight().left());
        QVERIFY(right.left() > fader->capLight().right());
        QTest::mouseClick(fader, Qt::LeftButton, {}, left.center());
        QCOMPARE(fader->value(), 0);
        QTest::mouseClick(fader, Qt::LeftButton, {}, QPoint(fader->capLight().center().x(), left.center().y()));
        QCOMPARE(fader->value(), -600);
        strip.setCompact(false);
        strip.resize(160, 600);
        QCoreApplication::processEvents();
        QVERIFY(fader->segment(0, 0).width() > left.width());
        QCOMPARE(fader->value(), -600);
    }

    void centeredBetweenMeters() {
        for (bool mic : {false, true}) {
            MeterFader meter(mic);
            for (int width : {86, 87, 94, 111, 112, 137, 150, 240}) {
                meter.resize(width, 410);
                meter.setValue(0);
                const auto left = meter.segment(0, 0);
                const auto right = meter.segment(1, 0);
                const auto cap = meter.capLight();
                QVERIFY(left.left() >= 25);
                QVERIFY(right.right() <= width - 5);
                const int leftGap = cap.left() - left.right() - 1;
                const int rightGap = right.left() - cap.right() - 1;
                QVERIFY(std::abs(leftGap - rightGap) <= 1);
                QVERIFY(std::min(leftGap, rightGap) >= 5);
                QTest::mouseClick(&meter, Qt::LeftButton, {}, QPoint(12, left.center().y()));
                QCOMPARE(meter.value(), 0);
                QTest::mouseClick(&meter, Qt::LeftButton, {}, QPoint(cap.center().x(), left.center().y()));
                QCOMPARE(meter.value(), -600);
            }
        }
    }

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

    void microphoneGainKeepsItsSize() {
        ChannelStrip strip("Microphone", true, true);
        strip.show();
        for (int width : {132, 144, 155, 180}) {
            strip.resize(width, 720);
            QCoreApplication::processEvents();
            // The right-aligned dB suffix should not move or shrink.
            auto suffix = [&](const QString &text) {
                strip.setGain(text);
                return strip.grab(QRect(strip.width() - 29, 73, 16, 35)).toImage();
            };
            const auto reference = suffix("0.0 dB");
            QVERIFY(reference != suffix(""));
            for (const auto *text : {"-0.1 dB", "+0.1 dB", "+2.5 dB", "-60.0 dB", "−∞ dB"})
                QCOMPARE(suffix(text), reference);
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
            auto top = QPoint(f->capLight().center().x(), 32);
            QTest::mousePress(f, Qt::LeftButton, {}, top);
            QCOMPARE(f->value(), f->maximum());
            const QPoint bottom(top.x(), f->height() - 3);
            QTest::mouseMove(f, bottom);
            QTest::mouseRelease(f, Qt::LeftButton, {}, bottom);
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

    void offDetent() {
        MeterFader f(false);
        f.resize(135, 525);
        f.show();
        QCoreApplication::processEvents();
        f.setValue(Gain::silence);
        const auto off = f.capLight().center();
        f.setValue(-600);
        const auto quiet = f.capLight().center();
        QVERIFY(Gain::volume(f.value(), false) > PA_VOLUME_MUTED);
        QTest::mouseClick(&f, Qt::LeftButton, {}, off);
        QCOMPARE(f.value(), Gain::silence);
        QTest::mouseDClick(&f, Qt::LeftButton, {}, QPoint(off.x(), 10));
        QCOMPARE(f.value(), Gain::silence);
        QTest::mouseDClick(&f, Qt::LeftButton, {}, off);
        QCOMPARE(f.value(), 0);
        QSignalSpy reset(&f, &QSlider::valueChanged);
        QTest::mouseDClick(&f, Qt::LeftButton, {}, f.capLight().center());
        QCOMPARE(reset.size(), 1);
        QCOMPARE(reset.first().first().toInt(), 0);
        QTest::mousePress(&f, Qt::LeftButton, {}, f.capLight().center());
        QTest::mouseMove(&f, quiet);
        QCOMPARE(f.value(), -600);
        // The compositor may coalesce a final pointer move into the release.
        QTest::mouseRelease(&f, Qt::LeftButton, {}, off);
        QCOMPARE(Gain::volume(f.value(), false), PA_VOLUME_MUTED);
    }

    void meterScale() {
        for (bool mic : {false, true}) {
            MeterFader f(mic);
            for (int h : {245, 525, 805}) {
                f.resize(140, h);
                Peaks data;
                int tick = 0;
                for (int db : {0, -6, -12, -18, -24, -30, -36, -48, -60}) {
                    f.setValue(db * 10);
                    const int row = (f.segments() - 1) * (8 - tick++) / 8;
                    const auto led = f.segment(0, row);
                    QCOMPARE(led.center().y(), f.capLight().top() + 2);
                    QCOMPARE(f.segmentColor(row), mixerTheme().meter(db));
                    data.level = data.hold = {float(db), 3.f};
                    f.showLevels(data);
                    if (db == -60) {
                        QVERIFY(f.litRail(0).isEmpty());
                        QVERIFY(f.peakMark(0).isEmpty());
                    } else {
                        QCOMPARE(f.litRail(0).top(), led.top());
                        QCOMPARE(f.peakMark(0).center(), led.center());
                    }
                    // Clip above-range readings at 0 dBFS, including on the mic.
                    const auto full = f.segment(1, f.segments() - 1);
                    QCOMPARE(f.litRail(1).top(), full.top());
                    QCOMPARE(f.peakMark(1).center(), full.center());
                }
            }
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
        for (int index = int(std::size(MixerTheme::all())) - 1; index >= 0; --index) {
            // Switch while quiet, then reveal previously hidden LEDs on both sides.
            Peaks quiet;
            quiet.level = {-36, -36};
            f->showLevels(quiet);
            MixerTheme::select(index);
            strip.refreshTheme();
            QCOMPARE(&mixerTheme(), &MixerTheme::all()[index]);
            QCOMPARE(f->segmentColor(0), mixerTheme().low);
            QCOMPARE(f->segmentColor(f->segments() - 1), mixerTheme().hot);
            const auto quietImage = f->grab().toImage();
            Peaks loud;
            loud.level = {0, 0};
            f->showLevels(loud);
            const auto loudImage = f->grab().toImage();
            const int minus30 = (f->segments() - 1) * 3 / 8;
            const auto colorAtMinus30 = f->segmentColor(minus30);
            for (int side : {0, 1}) {
                const auto pixel = f->segment(side, minus30).center() * loudImage.devicePixelRatio();
                QVERIFY(quietImage.pixelColor(pixel) != colorAtMinus30);
                QCOMPARE(loudImage.pixelColor(pixel), colorAtMinus30);
            }
            f->showLevels(data);
            QCOMPARE(strip.grab().toImage() == original, index == 0);
            QCOMPARE(f->value(), -60);
        }
        data.level = {-72, -72};
        f->showLevels(data);
        QVERIFY(f->litRail(0).isEmpty());
        QVERIFY(!f->peakMark(0).isEmpty());
    }

    void carbonDarkMeterRamp() {
        const auto &themes = MixerTheme::all();
        const auto carbon = std::find_if(std::begin(themes), std::end(themes), [](const MixerTheme &theme) {
            return QLatin1String(theme.name) == "Carbon Dark";
        });
        QVERIFY(carbon != std::end(themes));
        auto previous = carbon->window.control;
        for (int db = -60; db <= -10; ++db) {
            const auto color = carbon->meter(db);
            QCOMPARE(color.red(), color.green());
            QCOMPARE(color.green(), color.blue());
            QVERIFY(color.red() > previous.red());
            previous = color;
        }
        QVERIFY(previous.red() < 180);
        QCOMPARE(carbon->meter(-3), carbon->high);
        QCOMPARE(carbon->meter(0), carbon->hot);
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
