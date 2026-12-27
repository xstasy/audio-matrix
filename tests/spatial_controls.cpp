#include "spatial_controls.h"
#include <QtTest>

class SpatialControlsTest : public QObject {
    Q_OBJECT
    QTemporaryDir dir;

    static spatial::Stage *stage(spatial::Controls &controls) {
        return static_cast<spatial::Stage *>(controls.findChild<QWidget *>("spatialStage"));
    }

  private slots:
    void initTestCase() {
        QVERIFY(dir.isValid());
        QVERIFY(qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8()));
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QVERIFY(eq::shared());
    }

    void dragAndMirror() {
        FilterSettings s;
        spatial::Controls controls(s);
        controls.select("map", 1);
        controls.findChild<QCheckBox *>("spatialEnabled")->click();
        controls.resize(1000, 310);
        controls.show();
        QVERIFY(QTest::qWaitForWindowExposed(&controls));
        auto map = stage(controls);
        auto mirror = controls.findChild<QAction *>("spatialMirror");
        QVERIFY(map && mirror && mirror->isCheckable());

        const auto from = map->point(1).toPoint();
        const auto to = from + QPoint(15, 5);
        QTest::mousePress(map, Qt::LeftButton, {}, from);
        QCOMPARE(map->selected, 1);
        QVERIFY(mirror->isChecked());
        QTest::mouseMove(map, to);
        QTest::mouseRelease(map, Qt::LeftButton, {}, to);
        const auto after = controls.currentSettings().layout;
        QVERIFY(after[1].angle > 35 && after[1].distance > 65);
        QCOMPARE(after[0].angle, -after[1].angle);
        QCOMPARE(after[0].distance, after[1].distance);
        QCOMPARE(spatial::readSettings(s, "map", 1).layout[1].angle, after[1].angle);

        mirror->trigger();
        QTest::keyClick(map, Qt::Key_Left);
        QTest::keyClick(map, Qt::Key_Down, Qt::ShiftModifier);
        const auto split = controls.currentSettings().layout;
        QCOMPARE(split[0].angle, after[0].angle);
        QCOMPARE(split[0].distance, after[0].distance);
        QCOMPARE(split[1].angle, after[1].angle - 1);
        QCOMPARE(split[1].distance, after[1].distance - 5);
        auto pos = map->point(4).toPoint();
        QContextMenuEvent menu(QContextMenuEvent::Mouse, pos, map->mapToGlobal(pos));
        QApplication::sendEvent(map, &menu);
        QCOMPARE(map->selected, 4);
        QVERIFY(map->menu->isVisible() && mirror->isChecked());
        map->menu->close();
        QTest::mouseClick(map, Qt::LeftButton, {}, map->point(1).toPoint());
        QVERIFY(!mirror->isChecked());
        mirror->trigger();
        QCOMPARE(controls.currentSettings().layout[0].angle, -split[1].angle);
        QCOMPARE(controls.currentSettings().layout[0].distance, split[1].distance);
    }

    void overallDistanceAndReset() {
        FilterSettings s;
        spatial::Controls controls(s);
        controls.select("distance", 4);
        controls.findChild<QCheckBox *>("spatialEnabled")->click();
        auto map = stage(controls);
        auto overall = controls.findChild<QSlider *>("spatialDistance");
        auto mirror = controls.findChild<QAction *>("spatialMirror");
        QVERIFY(map && overall && mirror);
        QTest::keyClick(map, Qt::Key_PageUp);
        QCOMPARE(map->selected, 7);
        QTest::keyClick(map, Qt::Key_PageDown);
        QCOMPARE(map->selected, 0);
        map->moveSpeaker(-42, 91);
        QTest::mouseClick(map, Qt::LeftButton, {}, map->point(3).toPoint());
        QVERIFY(!mirror->isEnabled());
        map->moveSpeaker(165, 38);
        QCOMPARE(controls.currentSettings().layout[3].angle, 180);
        overall->setSliderDown(true);
        overall->setValue(100);
        QCOMPARE(controls.currentSettings().layout[0].distance, 100);
        QCOMPARE(controls.currentSettings().layout[3].distance, 73);
        // Changing outputs mid-drag must flush to the previous route only.
        controls.select("different", 5);
        overall->setSliderDown(false);
        QVERIFY(!controls.currentSettings().enabled);
        controls.select("distance", 4);
        QCOMPARE(overall->value(), 100);
        overall->setValue(65);
        QCOMPARE(controls.currentSettings().layout[0].distance, 91);
        QCOMPARE(controls.currentSettings().layout[3].distance, 38);
        controls.findChild<QAction *>("spatialMatch")->trigger();
        for (auto pos : controls.currentSettings().layout)
            QCOMPARE(pos.distance, 65);
        QCOMPARE(controls.currentSettings().layout[0].angle, -42);

        controls.findChild<QSlider *>("spatialTuning")->setValue(81);
        mirror->trigger();
        controls.findChild<QPushButton *>("spatialReset")->click();
        const auto reset = controls.currentSettings();
        QVERIFY(reset.enabled && reset.speaker && reset.isLinked(0));
        QCOMPARE(reset.tuning, 50);
        QCOMPARE(reset.layout[0].angle, -35);
    }

    void fullUpmixIsOptInPerRoute() {
        FilterSettings s;
        spatial::Controls controls(s, [](int) { return true; });
        controls.show();
        auto enabled = controls.findChild<QCheckBox *>("spatialEnabled");
        auto upmix = controls.findChild<QCheckBox *>("spatialFullUpmix");
        QVERIFY(enabled && upmix);
        for (int id : {0, 3, 6, 9, 10, 11, 93}) {
            const QString key = QString("mix%1").arg(id);
            controls.select(key, id);
            QVERIFY(!upmix->isVisible());
            enabled->click();
            QVERIFY(upmix->isVisible() && !upmix->isChecked());
            auto &kernel = eq::shared()->spatialSlots[id].kernel;
            QCOMPARE(kernel.upmix, spatial::Upmix::Adaptive);
            upmix->click();
            QCOMPARE(kernel.upmix, spatial::Upmix::Full);
            QVERIFY(spatial::readSettings(s, key, id).fullUpmix);
        }
        controls.select("mix9", 9);
        QVERIFY(upmix->isChecked());
        enabled->click();
        QVERIFY(!upmix->isVisible() && !eq::shared()->spatialSlots[9].kernel.enabled);
        enabled->click();
        QVERIFY(upmix->isChecked());
        controls.findChild<QPushButton *>("spatialReset")->click();
        QVERIFY(!upmix->isChecked() && !spatial::readSettings(s, "mix9", 9).fullUpmix);
        controls.select("mix10", 10);
        QVERIFY(upmix->isChecked());
    }

    void metersAndPhysicalTests() {
        FilterSettings s;
        spatial::Controls controls(s, [](int) { return true; });
        controls.show();
        auto enabled = controls.findChild<QCheckBox *>("spatialEnabled");
        auto level = controls.findChild<QLabel *>("spatialLevel");
        auto tests = controls.findChild<QComboBox *>("spatialTest");
        auto play = controls.findChild<QPushButton *>("spatialPlay");
        QVERIFY(enabled && level && tests && play);
        QCOMPARE(tests->count(), 4);
        for (int i : {6, 7, 8}) {
            controls.select(QString("test%1").arg(i), i);
            enabled->click();
            QVERIFY(controls.currentSettings().speaker);
            QCOMPARE(play->isEnabled(), i != 8);
            QCOMPARE(tests->isEnabled(), i != 8);
        }
        // Stream meters remain active even though previews cannot be played.
        auto &meter = eq::shared()->spatialMeters[8];
        QVERIFY(meter.requested());
        float peak[8]{.5f};
        meter.publish(meter.requested(), 128, peak, 1);
        controls.updateMeters(true);
        QVERIFY(!level->text().contains("∞"));
        auto map = stage(controls);
        map->advance({.5f, 0, 0, 0, 0, .1f, 0, 0});
        QCOMPARE(map->levelText(), "-6.0 dBFS");
        QTest::mouseClick(map, Qt::LeftButton, {}, map->point(1).toPoint());
        QVERIFY(level->text().contains("∞"));
        QTest::mouseClick(map, Qt::LeftButton, {}, map->point(5).toPoint());
        QVERIFY(level->text().startsWith("RR"));
        QVERIFY(level->toolTip().contains("145°"));
        QVERIFY(level->text().contains("-20.0 dBFS"));
        for (int i = 0; i < 14; ++i)
            map->advance({});
        QVERIFY(map->levelText().contains("∞"));
        enabled->click();
        QVERIFY(!map->isVisible());
        QVERIFY(!play->isEnabled());
        meter.publish(meter.requested(), meter.requested(), nullptr, 0);
        controls.updateMeters(true);
        QVERIFY(!meter.requested());
    }

    void reactiveRings() {
        spatial::Settings state{true, true};
        spatial::Stage map(state);
        auto marker = [&](int i) {
            return map.grab(QRect(map.point(i).toPoint() - QPoint(21, 21), QSize(42, 42))).toImage();
        };
        const auto left = marker(0), right = marker(1);
        map.advance({.95f});
        QVERIFY(left != marker(0));
        QVERIFY(right == marker(1));
        for (int i = 0; i < 14; ++i)
            map.advance({});
        QVERIFY(left == marker(0));

        // Real stereo ambience can sit far below the old -60 dBFS cutoff.
        const auto rear = marker(4), side = marker(6);
        map.selected = 4;
        const auto quiet = marker(4);
        map.advance({.1f, .1f, 0, 0, .00001f, 0, .0001f, 0});
        QCOMPARE(map.levelText(), "-100.0 dBFS");
        QVERIFY(quiet != marker(4));
        QVERIFY(side != marker(6));
        map.advance({}, 600);
        QVERIFY(map.levelText().contains("∞"));
        QVERIFY(quiet == marker(4));
        map.selected = 0;
        QVERIFY(rear == marker(4));
        QVERIFY(side == marker(6));
    }

    void missingHeadphoneFilters() {
        QScopedValueRollback<MYSOFA_EASY *> unavailable(spatial::head().data, nullptr);
        FilterSettings s;
        spatial::writeSettings(s, "headphones", {true, false});
        spatial::Controls controls(s, [](int) { return true; });
        controls.select("headphones", 9);
        QVERIFY(!controls.currentSettings().speaker);
        QVERIFY(!controls.findChild<QPushButton *>("spatialPlay")->isEnabled());
        controls.findChild<QSlider *>("spatialTuning")->setValue(19);
        QVERIFY(!spatial::readSettings(s, "headphones", 9).speaker);
        QVERIFY(!eq::shared()->spatialSlots[9].kernel.enabled);
    }
};

QTEST_MAIN(SpatialControlsTest)
#include "spatial_controls.moc"
