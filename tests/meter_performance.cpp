#include "meter_performance_control.h"
#include <QFormLayout>
#include <QtTest>
#include <limits>

class MeterPerformanceTest : public QObject {
    Q_OBJECT
    using Profile = MeterPerformance;

  private slots:
    void targetsAndDetail() {
        QCOMPARE(Profile{}.level, Profile::High);
        QCOMPARE(Profile{}.targetHz(59.94), 59.94);
        QCOMPARE(Profile{}.targetHz(std::numeric_limits<double>::quiet_NaN()), 60.);
        QCOMPARE(Profile{Profile::VeryHigh}.targetHz(0), 120.);
        QCOMPARE(Profile{Profile::VeryHigh}.targetHz(540), 1000.);
        const double targets[] = {30., 60., 144., 288., 1000.};
        for (int i = 0; i < 5; ++i) {
            Profile profile{Profile::Level(i)};
            QCOMPARE(profile.targetHz(144), targets[i]);
            QCOMPARE(profile.extraBass(), i >= Profile::High);
            profile.displayOverrideHz = 165;
            QCOMPARE(profile.targetHz(144), 165.);
            QCOMPARE(profile.extraBass(), i >= Profile::High);
        }
    }

    void settings() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings prefs(dir.filePath("Display.ini"), QSettings::IniFormat);
        QCOMPARE(Profile::load(prefs).level, Profile::High);
        for (int hz : {0, 30, 60, 120, 144, 165, 240, 480, 540, 720, 1000}) {
            prefs.clear();
            prefs.setValue("meterRefreshHz", hz);
            const auto old = Profile::load(prefs);
            QCOMPARE(old.targetHz(90), hz ? double(hz) : 90.);
            QCOMPARE(old.extraBass(), hz == 0 || hz == 1000);
            old.save(prefs);
            QCOMPARE(Profile::load(prefs).targetHz(180), hz ? double(hz) : 180.);
        }
        for (auto level : {Profile::Low, Profile::Medium, Profile::High, Profile::VeryHigh, Profile::Ultra}) {
            Profile{level}.save(prefs);
            QCOMPARE(Profile::load(prefs).level, level);
            QCOMPARE(Profile::load(prefs).fixedHz, 0);
            QVERIFY(!prefs.contains("meterRefreshHz"));
        }
    }

    void displayOverride() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings prefs(dir.filePath("Display.ini"), QSettings::IniFormat);
        for (int hz : {-1, 0, 29, 1001}) {
            prefs.setValue("displayOverrideHz", hz);
            QCOMPARE(Profile::load(prefs).displayOverrideHz, 0);
        }
        QCheckBox spectrum;
        MeterPerformanceControl control(Profile::load(prefs), 59.94, &spectrum);
        auto toggle = control.findChild<QCheckBox *>("displayOverride");
        auto rate = control.findChild<QSpinBox *>("displayOverrideHz");
        auto slider = control.findChild<QSlider *>("meterPerformance");
        auto value = control.findChild<QLabel *>("meterPerformanceValue");
        auto detail = control.findChild<QLabel *>("meterPerformanceDescription");
        QVERIFY(toggle && rate && slider && value && detail);
        QVERIFY(!toggle->isChecked() && !rate->isEnabled());
        QCOMPARE(rate->minimum(), 30);
        QCOMPARE(rate->maximum(), 1000);
        QCOMPARE(rate->value(), 60);
        toggle->click();
        QVERIFY(rate->isEnabled());
        for (int hz : {30, 137, 1000}) {
            rate->setValue(hz);
            control.performance().save(prefs);
            const auto restored = Profile::load(prefs);
            QCOMPARE(restored.targetHz(75), double(hz));
            QVERIFY(restored.extraBass());
        }
        control.setDisplayRefreshRate(144);
        QCOMPARE(rate->value(), 1000);
        slider->setValue(Profile::VeryHigh);
        QVERIFY(value->text().contains("1,000 Hz"));
        rate->setValue(137);
        QVERIFY(detail->text().contains("off"));
        spectrum.setChecked(true);
        for (int i = Profile::Low; i <= Profile::Ultra; ++i) {
            slider->setValue(i);
            control.performance().save(prefs);
            const auto restored = Profile::load(prefs);
            QCOMPARE(int(restored.level), i);
            QCOMPARE(restored.targetHz(180), 137.);
            QCOMPARE(restored.extraBass(), i >= Profile::High);
            QVERIFY(value->text().endsWith("137 Hz"));
            QVERIFY(detail->text().contains("override"));
            QCOMPARE(detail->text().contains("below 200 Hz"), i >= Profile::High);
            QCOMPARE(detail->text().contains("parametric EQ"), i < Profile::High);
            QVERIFY(slider->accessibleDescription().contains(value->text()));
        }
        slider->setValue(Profile::VeryHigh);
        toggle->click();
        QVERIFY(value->text().contains("288 Hz"));
        control.performance().save(prefs);
        QVERIFY(!prefs.contains("displayOverrideHz"));
    }

    void preserveFixedUntilMoved() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings prefs(dir.filePath("Display.ini"), QSettings::IniFormat);
        prefs.setValue("meterRefreshHz", 144);
        prefs.setValue("displayOverrideHz", 165);
        QCheckBox spectrum;
        MeterPerformanceControl control(Profile::load(prefs), 60, &spectrum);
        auto slider = control.findChild<QSlider *>("meterPerformance");
        QVERIFY(slider);
        QCOMPARE(slider->maximum() - slider->minimum(), 4);
        spectrum.setChecked(true);
        control.setDisplayRefreshRate(240);
        QCOMPARE(control.performance().targetHz(240), 165.);
        QVERIFY(slider->accessibleDescription().contains("165 Hz"));
        control.performance().save(prefs);
        QCOMPARE(Profile::load(prefs).targetHz(90), 165.);
        auto toggle = control.findChild<QCheckBox *>("displayOverride");
        QVERIFY(toggle);
        toggle->click();
        QCOMPARE(control.performance().targetHz(240), 144.);
        QVERIFY(slider->accessibleDescription().contains("Saved · 144 Hz"));
        toggle->click();
        QTest::keyClick(slider, Qt::Key_End);
        QCOMPARE(control.performance().level, Profile::Ultra);
        QCOMPARE(control.performance().fixedHz, 0);
        QCOMPARE(control.performance().displayOverrideHz, 165);
        // The dialog writes only when accepted.
        QCOMPARE(Profile::load(prefs).fixedHz, 144);
        control.performance().save(prefs);
        QCOMPARE(Profile::load(prefs).level, Profile::Ultra);
    }

    void descriptionAndFit() {
        QWidget form;
        form.setFont(QFont("Noto Sans", 10));
        auto rows = new QFormLayout(&form);
        rows->setContentsMargins(24, 22, 24, 22);
        auto spectrum = new QCheckBox("Show spectrum analyzers in Mixer");
        rows->addRow(spectrum);
        auto control = new MeterPerformanceControl({}, 144, spectrum);
        rows->addRow(control);
        auto slider = control->findChild<QSlider *>("meterPerformance");
        auto value = control->findChild<QLabel *>("meterPerformanceValue");
        auto detail = control->findChild<QLabel *>("meterPerformanceDescription");
        QVERIFY(slider && value && detail);
        form.resize(530, 220);
        form.show();
        QCoreApplication::processEvents();
        QCOMPARE(slider->value(), int(Profile::High));
        QVERIFY(detail->text().contains("144 Hz"));
        QVERIFY(detail->text().contains("peak meters"));
        QVERIFY(detail->text().contains("CPU"));
        spectrum->setChecked(true);
        QVERIFY(detail->text().contains("below 200 Hz"));
        QTest::keyClick(slider, Qt::Key_Right);
        QVERIFY(value->text().contains("288 Hz"));
        control->setDisplayRefreshRate(540);
        QVERIFY(value->text().contains("1,000 Hz"));
        for (int i = 0; i < 5; ++i) {
            slider->setValue(i);
            QCoreApplication::processEvents();
            QCOMPARE(form.width(), 530);
            QCOMPARE(detail->text().contains("below 200 Hz"), i >= Profile::High);
            QCOMPARE(detail->text().contains("parametric EQ"), i < Profile::High);
            QVERIFY(detail->text().contains("CPU"));
            QVERIFY(slider->accessibleDescription().contains(value->text()));
            QVERIFY(detail->heightForWidth(detail->width()) <= detail->height());
        }
        spectrum->setChecked(false);
        QVERIFY(!detail->text().contains("below 200 Hz"));
    }
};

QTEST_MAIN(MeterPerformanceTest)
#include "meter_performance.moc"
