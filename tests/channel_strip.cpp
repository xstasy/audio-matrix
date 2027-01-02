#include "channel_strip.h"
#include "mixer_tabs.h"
#include "gain.h"
#include "mixer_theme.h"
#include "../src/voice/speech_activity.h"
#include <QProxyStyle>
#include <QToolTip>
#include <QtTest>
#include <limits>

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

    void pageWidths() {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 2, 0, 0);
        auto *tabs = new MatrixTabs;
        tabs->setStyleSheet("QTabWidget::pane{border:none}");
        layout->addWidget(tabs);
        auto *mixer = new QWidget;
        mixer->setMinimumWidth(341);
        tabs->addTab(mixer, QString{});
        auto *wider = new QWidget;
        wider->setMinimumWidth(520);
        tabs->addTab(wider, QString{});
        auto *visualizer = new QWidget;
        visualizer->setMinimumWidth(380);
        tabs->addTab(visualizer, QString{});
        for (auto name : {"Game", "Chat", "Mic"}) tabs->addTab(new QWidget, name);
        auto *corner = new QWidget;
        auto *row = new QHBoxLayout(corner);
        row->setContentsMargins(0, 0, 0, 0);
        auto *more = new QPushButton;
        more->setFixedSize(36, 36);
        row->addWidget(more);
        auto *tools = new QWidget;
        tools->setFixedSize(72, 36);
        row->addWidget(tools);
        tabs->setCornerWidget(corner);
        tabs->setChannelMenu(more, 3);
        window.resize(300, 440);
        window.show();
        QTRY_COMPARE(window.width(), 341);
        QCOMPARE(mixer->width(), 341);
        tabs->setCurrentWidget(visualizer);
        QTRY_COMPARE(window.width(), 380);
        tabs->setCurrentWidget(wider);
        QTRY_COMPARE(window.width(), 520);
        tabs->setCurrentWidget(visualizer);
        tabs->setCurrentWidget(mixer);
        QTRY_COMPARE(window.width(), 341);
        window.resize(360, 440);
        tabs->setCurrentWidget(wider);
        QTRY_COMPARE(window.width(), 520);
        mixer->setMinimumWidth(425);
        tabs->setCurrentWidget(mixer);
        QTRY_COMPARE(window.width(), 425);
        // A wider toolbar, e.g. while an update is available, must also fit.
        tools->setFixedWidth(250);
        tabs->fitChannels();
        QTRY_COMPARE(window.width(), 6 * 34 + 250);
        QVERIFY(!more->isVisible());
        window.showMaximized();
        QTRY_VERIFY(window.isMaximized());
        tabs->setCurrentWidget(wider);
        tabs->setCurrentWidget(mixer);
        QVERIFY(window.isMaximized());
    }

    void tabPriority() {
        MatrixTabs tabs;
        auto *bar = static_cast<MixerTabBar *>(tabs.tabBar());
        const QIcon icon(NavigationIcons::draw(NavigationIcons::Mixer, Qt::white));
        for (int i = 0; i < 4; ++i) tabs.addTab(new QWidget, icon, QString{});
        for (auto name : {"Game", "Chat", "Media", "Aux", "Mic"}) tabs.addTab(new QWidget, icon, name);
        auto *corner = new QWidget;
        auto *row = new QHBoxLayout(corner);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(2);
        auto *more = new QPushButton;
        more->setFixedSize(36, 36);
        row->addWidget(more);
        auto *fade = new CrossfaderBar;
        fade->layout()->setSpacing(4);
        auto *battery = new QWidget;
        battery->setFixedSize(30, 28);
        fade->addIndicator(battery);
        auto *balance = new QSlider(Qt::Horizontal);
        balance->setFixedSize(110, 28);
        fade->addControl(balance);
        auto *selector = new QPushButton;
        selector->setFixedSize(30, 28);
        fade->addControl(selector);
        row->addWidget(fade);
        auto *gear = new QPushButton;
        gear->setFixedSize(36, 36);
        row->addWidget(gear);
        tabs.setCornerWidget(corner);
        tabs.setCrossfader(fade);
        tabs.setChannelMenu(more, 4);
        tabs.setCurrentIndex(7);
        tabs.show();
        balance->setValue(42);
        const int all = 9 * bar->minimumIconWidth() + 178 + 2 + 36;
        const int icons = all - 148;
        for (int w : {all, all - 1, icons, icons - 1, icons, all - 1, all, all + 1}) {
            tabs.resize(w, 400);
            for (int i = 0; i < 3; ++i) {
                QCoreApplication::processEvents();
                tabs.fitChannels();
            }
            QCOMPARE(balance->isVisible(), w >= all);
            QCOMPARE(selector->isVisible(), w >= all);
            QCOMPARE(more->isVisible(), w < icons);
            QVERIFY(battery->isVisible());
            QVERIFY(bar->compact());
            QCOMPARE(tabs.currentIndex(), 7);
            QCOMPARE(balance->value(), 42);
            for (int index = 0; index < tabs.count(); ++index) {
                if (!tabs.isTabVisible(index)) {
                    QVERIFY(w < icons && index >= 4 && index < 7);
                    continue;
                }
                QVERIFY(bar->rect().contains(bar->tabRect(index)));
                QVERIFY(bar->tabRect(index).width() >= bar->minimumIconWidth());
            }
        }
        tabs.resize(all - 1, 400);
        tabs.setNavigationVisible(3, false);
        QVERIFY(balance->isVisible());
        tabs.setNavigationVisible(3, true);
        QVERIFY(!balance->isVisible());
        battery->hide();
        tabs.fitChannels();
        QVERIFY(balance->isVisible());
        tabs.resize(icons, 400);
        QVERIFY(!fade->isVisible());
        battery->show();
        tabs.fitChannels();
        QVERIFY(battery->isVisible());
        QVERIFY(!balance->isVisible());
    }

    void conditionalNavigation() {
        MatrixTabs tabs;
        const auto mixer = tabs.addTab(new QWidget, QString{});
        const auto voices = tabs.addTab(new QWidget, QString{});
        tabs.addTab(new QWidget, "Chat");
        tabs.addTab(new QWidget, "Mic");
        auto *corner = new QWidget;
        auto *row = new QHBoxLayout(corner);
        auto *more = new QPushButton("All playback channels");
        row->addWidget(more);
        tabs.setCornerWidget(corner);
        tabs.setChannelMenu(more, 2);
        tabs.resize(700, 400);
        tabs.show();
        QCoreApplication::processEvents();
        const auto full = tabs.tabBar()->sizeHint().width();
        tabs.setCurrentIndex(voices);
        tabs.setNavigationVisible(voices, false);
        QVERIFY(!tabs.isTabVisible(voices));
        QCOMPARE(tabs.currentIndex(), mixer);
        QVERIFY(tabs.tabBar()->sizeHint().width() < full);
        tabs.setCurrentIndex(2);
        tabs.fitChannels();
        QVERIFY(!tabs.isTabVisible(voices));
        tabs.setNavigationVisible(voices, true);
        QVERIFY(tabs.isTabVisible(voices));
        QCOMPARE(tabs.currentIndex(), 2);
        QCOMPARE(tabs.tabBar()->sizeHint().width(), full);
    }

    void subtleDividers() {
        ChannelStrip strip("Mic", true, true);
        strip.addMute("Mute");
        strip.resize(150, 600);
        strip.show();
        QCoreApplication::processEvents();
        const auto image = strip.grab().toImage();
        const auto gray = [&](int y) {
            return qGray(image.pixel(QPoint(75, y) * image.devicePixelRatio()));
        };
        QVERIFY(gray(67) < 60);
        QVERIFY(gray(strip.controlsRect().top() - 6) < 60);
        QVERIFY(gray(111) > 60);
        QVERIFY(gray(strip.fader->geometry().bottom() + 1) > 60);
    }

    void headerNames() {
        const QString longName(40, 'W');
        ChannelStrip strip(longName, false, true);
        auto *header = strip.header;
        header->setIcon(NavigationIcons::draw(NavigationIcons::Mixer, Qt::white));
        strip.show();
        for (bool compact : {true, false}) {
            strip.setCompact(compact);
            strip.resize(compact ? ChannelStrip::minimumStripWidth : 150, 560);
            QCoreApplication::processEvents();
            header->setText(longName);
            const auto iconOnly = header->grab().toImage();
            QCOMPARE(header->toolTip(), longName);
            QCOMPARE(header->accessibleName(), longName);
            header->setText(QString(40, 'B'));
            QCOMPARE(header->grab().toImage(), iconOnly);
            for (auto name : {"Game", "Chat", "Media", "Aux", "Streams"}) {
                header->setText(name);
                QVERIFY(header->grab().toImage() != iconOnly);
            }
        }
    }

    void squareButtons() {
        for (bool a1 : {false, true}) for (bool a2 : {false, true}) {
            ChannelStrip bus("Game", false, true), mic("Mic", true, true);
            auto *single = mic.addMute("Mute");
            auto *mute = bus.addMute("M");
            auto *main = bus.addMute("A0", 0);
            auto *second = a1 ? bus.addMute("A1", 1) : nullptr;
            auto *stream = a2 ? bus.addMute("A2", 2) : nullptr;
            bus.show();
            mic.show();
            const int count = 2 + a1 + a2;
            for (int w : {240, 155, 140, 128, 127, 115, 114, 105, 104, 94, 88, 87, 83,
                          104, 105, 127, 128, 139, 166, 207, 300}) {
                bus.resize(w, 600);
                mic.resize(w + 1, 600);
                for (auto *strip : {&mic, &bus})
                    strip->setCompact(w < ChannelStrip::labelledStripWidth, w, count);
                QCoreApplication::processEvents();
                const auto panel = bus.controlsRect();
                QCOMPARE(single->y(), panel.y());
                QCOMPARE(single->size(), panel.size());
                QVERIFY(qAbs(panel.x() - (w - 1 - panel.right())) <= 1);
                QCOMPARE(bus.fader->geometry().bottom(), mic.fader->geometry().bottom());
                QCOMPARE(main->pos(), panel.topLeft());
                const int side = main->width();
                for (auto *key : {main, second, mute, stream}) {
                    if (!key) continue;
                    const auto before = key->geometry();
                    QCOMPARE(key->size(), QSize(side, side));
                    QVERIFY(panel.contains(before));
                    const auto light = ChannelStrip::statusLight(key);
                    QVERIFY(light.adjusted(1, 1, -1, -1).isValid()); // Wayland HDR viewport
                    key->click();
                    QCOMPARE(key->geometry(), before);
                    const auto pressed = ChannelStrip::statusLight(key);
                    QVERIFY(key->rect().contains(pressed));
                    QCOMPARE(pressed, light.translated(0, 1));
                    key->click();
                }
                if (second) QCOMPARE(second->pos(), main->pos() + QPoint(side + 1, 0));
                if (w >= 8 + count * 26 + count - 1) {
                    QVERIFY(side >= 26);
                    QCOMPARE(panel.height(), side);
                    QCOMPARE(panel.width(), count * (side + 1) - 1);
                    QVERIFY(side <= 49);
                    QCOMPARE(mute->pos(), main->pos() + QPoint((1 + a1) * (side + 1), 0));
                } else {
                    const bool raised = w < 105;
                    QCOMPARE(side, raised ? 31 : (w - 43) / 2);
                    QCOMPARE(panel.size(), QSize(2 * side + 1, 2 * side + 1));
                    QCOMPARE(bus.height() - panel.bottom() - 1, raised ? 26 : 11);
                    QCOMPARE(panel.top() - bus.fader->geometry().bottom() - 1, raised ? 52 : 60);
                    if (raised) {
                        QVERIFY(panel.bottom() < bus.height() - 22);
                        QVERIFY(panel.x() >= 10);
                    } else {
                        QVERIFY(panel.x() >= 21);
                    }
                    QCOMPARE(mute->pos(), main->pos() + QPoint(0, side + 1));
                }
                if (stream) QCOMPARE(stream->pos(), mute->pos() + QPoint(side + 1, 0));
            }
        }
    }

    void buttonFocus() {
        ChannelStrip strip("Game", false, true);
        auto *mute = strip.addMute("M");
        auto *send = strip.addMute("A0", 0);
        strip.addMute("A1", 1);
        strip.addMute("A2", 2);
        strip.show();
        QVERIFY(QTest::qWaitForWindowActive(&strip));
        for (int width : {140, 115, 83}) {
            strip.resize(width, 600);
            strip.setCompact(width < ChannelStrip::labelledStripWidth);
            QCoreApplication::processEvents();
            for (auto *button : {mute, send}) {
                strip.header->setFocus();
                const auto idle = button->grab().toImage();
                button->setFocus(Qt::TabFocusReason);
                QVERIFY(button->hasFocus());
                QCOMPARE(button->grab().toImage(), idle);
                QTest::mouseClick(button, Qt::LeftButton);
                const auto muted = button->grab().toImage();
                QVERIFY(muted != idle);
                strip.header->setFocus();
                QCOMPARE(button->grab().toImage(), muted);
                button->setFocus(Qt::TabFocusReason);
                QTest::keyClick(button, Qt::Key_Space);
                QVERIFY(!button->isChecked());
                QCOMPARE(button->grab().toImage(), idle);
            }
        }
    }

    void narrowMeters() {
        ChannelStrip strip("Game", false, true);
        strip.addMute("M");
        for (int i = 0; i < 3; ++i) strip.addMute(QString("A%1").arg(i), i);
        strip.setCompact(true);
        strip.resize(ChannelStrip::minimumStripWidth, 515);
        strip.show();
        QCoreApplication::processEvents();
        QCOMPARE(strip.header->toolTip(), "Game");
        QCOMPARE(strip.width(), ChannelStrip::minimumStripWidth);
        QCOMPARE(strip.controlsRect().size(), QSize(63, 63));
        QCOMPARE(strip.controlsRect().left(), 10);
        const auto fader = strip.fader;
        const auto left = fader->segment(0, 0);
        const auto right = fader->segment(1, 0);
        QCOMPARE(left.width(), 5);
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
            for (int width = 75; width <= 240; ++width) {
                meter.resize(width, 410);
                meter.setValue(0);
                const auto left = meter.segment(0, 0);
                const auto right = meter.segment(1, 0);
                const auto cap = meter.capLight();
                QCOMPARE(right.width(), left.width());
                QVERIFY(left.width() * 2 >= 9);
                if (width >= 86) QCOMPARE(left.width(), std::clamp(width / 9, 9, 20));
                QVERIFY(left.left() >= 25);
                QVERIFY(right.right() <= width - 5);
                const int leftGap = cap.left() - left.right() - 1;
                const int rightGap = right.left() - cap.right() - 1;
                QVERIFY(std::abs(leftGap - rightGap) <= 1);
                QVERIFY(std::min(leftGap, rightGap) >= 5);
                for (int x : {12, left.right(), right.left()})
                    QTest::mouseClick(&meter, Qt::LeftButton, {}, QPoint(x, left.center().y()));
                QCOMPARE(meter.value(), 0);
                QTest::mouseClick(&meter, Qt::LeftButton, {}, QPoint(cap.center().x(), left.center().y()));
                QCOMPARE(meter.value(), -600);
            }
        }
    }

    void spectrumRendering() {
        for (int width : {ChannelStrip::minimumStripWidth, 159, 240}) {
            ChannelStrip strip("Media", false, true);
            strip.addMute("Mute");
            strip.setCompact(width < ChannelStrip::labelledStripWidth);
            strip.resize(width, 570);
            strip.show();
            QCoreApplication::processEvents();
            auto *f = strip.fader;
            f->setValue(-120);
            Peaks peaks;
            peaks.level = {-4, -6};
            peaks.hold = {-1, -2};
            f->showLevels(peaks);
            const auto leds = f->grab().toImage();
            QVERIFY(!f->spectrumMode());
            strip.setSpectrumMode(true);
            QCOMPARE(f->value(), -120);
            QCOMPARE(f->capLight().x() + f->capLight().width() / 2, f->width() / 2);
            for (int side : {0, 1}) {
                QVERIFY(f->litRail(side).isEmpty());
                QVERIFY(f->peakMark(side).isEmpty());
            }

            const auto quiet = f->grab().toImage();
            SpectrumFrame frame{};
            // A left-only bass signal and a separate high tone on the right.
            std::fill_n(frame[0].begin(), frame[0].size() / 3, 1.f);
            std::fill_n(frame[1].rbegin(), frame[1].size() / 3, 1.f);
            f->showSpectrum(frame);
            const auto signal = f->grab().toImage();
            const auto changed = [&](int x, int y) {
                const QPoint pixel = QPoint(x, y) * signal.devicePixelRatio();
                return signal.pixelColor(pixel) != quiet.pixelColor(pixel);
            };
            // Both fills reach the outer edges. Neither crosses the fader.
            const int low = f->height() - 42, high = 52;
            QVERIFY(changed(2, low));
            QVERIFY(!changed(2, high));
            QVERIFY(changed(f->width() - 3, high));
            QVERIFY(!changed(f->width() - 3, low));
            QVERIFY(!changed(f->width() / 2, low));
            QVERIFY(!changed(f->width() / 2, high));
            // Reserved outputs suppress the spectrum. Offline strips drop the
            // previous device's frame before the fader becomes active again.
            f->setEnabled(false);
            const auto disabled = f->grab().toImage();
            strip.setGain("Offline");
            QCOMPARE(f->grab().toImage(), disabled);
            f->setEnabled(true);
            strip.setGain("-12.0 dB");
            QCOMPARE(f->grab().toImage(), quiet);

            f->showSpectrum(frame);
            strip.setSpectrumMode(false);
            QCOMPARE(f->grab().toImage(), leds);
            strip.setSpectrumMode(true);
            QCOMPARE(f->grab().toImage(), quiet);
            QCOMPARE(f->value(), -120);
        }
    }

    void spectrumTrack() {
        SpectrumFrame full{};
        for (auto &side : full) side.fill(1.f);
        for (int width : {ChannelStrip::minimumStripWidth, 105, 115, 159, 240}) {
            ChannelStrip strip("Media", false, true);
            strip.addMute("Mute");
            strip.setCompact(width < ChannelStrip::labelledStripWidth);
            strip.setSpectrumMode(true);
            strip.resize(width, 570);
            strip.show();
            QCoreApplication::processEvents();
            auto *f = strip.fader;
            f->setValue(-240);
            const auto cap = f->capLight();
            QCOMPARE(cap.width(), 20 + f->width() % 2);
            QCOMPARE(cap.left(), f->width() - cap.right() - 1);
            const auto quiet = f->grab().toImage();
            const auto quietPanel = strip.grab().toImage();
            f->showSpectrum(full);
            const auto loud = f->grab().toImage();
            f->setValue(0);
            const auto moved = f->grab().toImage();
            const auto dpr = loud.devicePixelRatio();
            const int left = qRound(cap.left() * dpr);
            const int end = qRound((cap.right() + 1) * dpr);
            const int y = qRound(cap.center().y() * dpr);
            // A full signal reaches both edges of the cap. Moving it and its
            // shadow must leave every pixel of both spectra untouched.
            // At fractional scale the grab can include a partial outer column.
            for (int x = 0; x < qFloor(f->width() * dpr); ++x) {
                const bool plot = x < left || x >= end;
                QCOMPARE(loud.pixel(x, y) != quiet.pixel(x, y), plot);
                QCOMPARE(loud.pixel(x, y) != moved.pixel(x, y), !plot);
            }
            // The square top border runs straight across both corners.
            const int top = qCeil(22 * dpr);
            for (int x = left + 1; x < end - 1; ++x)
                QCOMPARE(quiet.pixel(x, top), quiet.pixel(left + 1, top));
            // Both fills meet the divider, which closes the track at the bottom.
            const auto panel = strip.grab().toImage();
            const int divider = f->geometry().bottom() + 1;
            const int readouts = width < 105 ? 52 : strip.isCompact() ? 60 : 66;
            QCOMPARE(divider, strip.controlsRect().top() - readouts);
            const int last = qRound(divider * dpr) - 1;
            for (int x : {width / 4, 3 * width / 4}) {
                const QPoint pixel(qRound(x * dpr), last);
                QVERIFY(panel.pixel(pixel) != quietPanel.pixel(pixel));
            }
            for (int x : {f->x(), strip.width() / 2, f->geometry().right()}) {
                const QPoint pixel(qFloor((x + .5) * dpr), qFloor((divider + .5) * dpr));
                QVERIFY(qGray(panel.pixel(pixel)) > 30);
            }
            for (int x : {cap.left() - 1, cap.right() + 1}) {
                QTest::mouseClick(f, Qt::LeftButton, {}, {x, cap.center().y()});
                QCOMPARE(f->value(), 0);
                f->setValue(-240);
                QTest::mouseDClick(f, Qt::LeftButton, {}, {x, cap.center().y()});
                QCOMPARE(f->value(), -240);
                const int edge = x < cap.left() ? cap.left() : cap.right();
                QTest::mouseDClick(f, Qt::LeftButton, {}, {edge, cap.center().y()});
                QCOMPARE(f->value(), 0);
            }
        }
    }

    void spectrumRaster() {
        ChannelStrip strip("Media", false, true);
        strip.setSpectrumMode(true);
        strip.setCompact(true);
        strip.addMute("Mute");
        strip.resize(ChannelStrip::minimumStripWidth, 480);
        strip.show();
        QCoreApplication::processEvents();
        auto *f = strip.fader;
        SpectrumFrame frame{};
        const auto quiet = f->grab().toImage();
        // A single treble bin must survive downsampling to a short strip.
        frame[0][477] = 1;
        f->showSpectrum(frame);
        QVERIFY(f->grab().toImage() != quiet);
        frame[0].fill(std::numeric_limits<float>::quiet_NaN());
        frame[1].fill(-1.f);
        f->showSpectrum(frame);
        QCOMPARE(f->grab().toImage(), quiet);

        frame[0].fill(2.f);
        frame[1].fill(1.f);
        f->showSpectrum(frame);
        const auto original = f->grab().toImage();
        frame[0].fill(1.f);
        f->showSpectrum(frame);
        QCOMPARE(f->grab().toImage(), original);
        // Changing themes must recolor both sides of an existing frame,
        // even before another block of audio arrives.
        for (int i = int(std::size(MixerTheme::all())) - 1; i >= 0; --i) {
            MixerTheme::select(i);
            strip.refreshTheme();
            const auto themed = f->grab().toImage();
            const auto &theme = mixerTheme();
            QColor fills[2];
            for (int side : {0, 1}) {
                const QPoint point(side ? f->width() - 5 : 4, f->height() / 2);
                fills[side] = themed.pixelColor(point * themed.devicePixelRatio());
                if (theme.highContrast) {
                    QVERIFY(qIsGray(fills[side].rgb()));
                } else {
                    // The translucent fill picks up a little of the panel background.
                    const auto expected = side ? theme.high : theme.low;
                    QVERIFY(std::abs(fills[side].hue() - expected.hue()) <= 3);
                }
            }
            QVERIFY(fills[0] != fills[1]);
            if (!i) QCOMPARE(themed, original);
        }
        strip.resize(160, 820);
        QCoreApplication::processEvents();
        const auto large = f->grab().toImage();
        f->showSpectrum({});
        QVERIFY(f->grab().toImage() != large);
    }

    void spectrumGainAndInput() {
        ChannelStrip mic("Mic", true, true), bus("Game", false, true);
        for (auto *strip : {&mic, &bus}) {
            strip->addMute("Mute");
            strip->setCompact(true);
            strip->resize(ChannelStrip::minimumStripWidth, 535);
            strip->show();
            QCoreApplication::processEvents();
            const auto peakGeometry = strip->fader->geometry();
            strip->setSpectrumMode(true);
            QCoreApplication::processEvents();
            auto *f = strip->fader;
            const auto gainRow = [&] { return strip->grab({0, 69, strip->width(), 24}).toImage(); };
            strip->setGain("0.0 dB");
            const auto unity = gainRow();
            strip->setGain("-60.0 dB");
            QVERIFY(gainRow() != unity);
            strip->setGain("−∞ dB");
            QVERIFY(gainRow() != unity);
            strip->setGain("0.0 dB");
            QCOMPARE(gainRow(), unity);

            const QPoint bass(5, f->height() - 1), treble(f->width() - 5, 22);
            const auto inspect = [&](QPoint point) {
                QHelpEvent help(QEvent::ToolTip, point, f->mapToGlobal(point));
                QCoreApplication::sendEvent(f, &help);
                return QToolTip::text();
            };
            QCOMPARE(inspect(bass), "20 Hz");
            QCOMPARE(inspect(treble), "20.00 kHz");
            QToolTip::hideText();
            QTest::mouseClick(f, Qt::LeftButton, {}, bass);
            QCOMPARE(f->value(), 0);
            QTest::mousePress(f, Qt::LeftButton, {}, f->capLight().center());
            QTest::mouseMove(f, {bass.x(), f->height() - 2});
            QTest::mouseRelease(f, Qt::LeftButton, {}, {bass.x(), f->height() - 2});
            QCOMPARE(f->value(), Gain::silence);
            QTest::mouseDClick(f, Qt::LeftButton, {}, treble);
            QCOMPARE(f->value(), Gain::silence);
            QTest::mouseDClick(f, Qt::LeftButton, {}, f->capLight().center());
            QCOMPARE(f->value(), 0);
            QTest::keyClick(f, Qt::Key_End);
            QCOMPARE(f->value(), strip == &mic ? 25 : 0);
            strip->setSpectrumMode(false);
            QCoreApplication::processEvents();
            QCOMPARE(f->geometry(), peakGeometry);
            strip->setSpectrumMode(true);
        }
        QCoreApplication::processEvents();
        // Mic's dedicated peak-mode gain row is collapsed.
        QCOMPARE(mic.fader->geometry(), bus.fader->geometry());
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
