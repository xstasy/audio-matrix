#include "equalizer.h"
#include "filter_pages.h"
#include <QtTest>

class EqualizerTest : public QObject {
    Q_OBJECT
    QTemporaryDir dir;

    static eq::Plot *plot(eq::Editor &editor) {
        return static_cast<eq::Plot *>(editor.findChild<QWidget *>("eqPlot"));
    }

  private slots:
    void initTestCase() {
        QVERIFY(dir.isValid());
        QVERIFY(qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8()));
        QFile cli(dir.filePath("pw-cli"));
        QVERIFY(cli.open(QIODevice::WriteOnly));
        cli.write(R"(#!/bin/sh
case "$1" in
    set-param) echo "$*" > "$XDG_RUNTIME_DIR/params" ;;
    enum-params)
        echo 'String "mic:noise"'
        test -f "$XDG_RUNTIME_DIR/legacy" || echo 'String "mic:vadThreshold"' ;;
esac
)");
        cli.close();
        QVERIFY(cli.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(qputenv("PATH", dir.path().toUtf8() + ':' + qgetenv("PATH")));
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QVERIFY(eq::shared());
        QVERIFY(QFile::exists(dir.filePath("matrix-eq-v7")));
    }

    void presets() {
        FilterSettings s;
        for (int id : {0,1,2,3,4,5,6,7,8,9,10,11,eq::VoiceMic})
            QVERIFY(eq::sameEq(eq::load(s, id), eq::flat()));
        eq::Presets mic(s, true), playback(s, false);
        QCOMPARE(mic.names(), QStringList({"Flat", "Recommended", "Walkie Talkie"}));
        QCOMPARE(playback.names(), QStringList({"Flat"}));
        QVERIFY(!mic.store("Walkie Talkie", eq::flat(), true));
        QVERIFY(!mic.store("recommended", eq::flat(), false));
        QVERIFY(!playback.store("Flat", eq::flat(), true));

        QWidget bar;
        eq::Editor game(s, 0, new QHBoxLayout(&bar));
        auto pick = bar.findChild<QComboBox *>("eqPreset");
        QVERIFY(pick);
        auto button = [&](const QString &text) {
            for (auto b : bar.findChildren<QPushButton *>())
                if (b->text() == text)
                    return b;
            qFatal("Missing preset control");
        };
        auto p = plot(game);
        p->c.b[2].gain = 3;
        p->c.db = -4;
        p->c.bypass = 1;
        p->changed();
        QVERIFY(pick->currentText().contains("Modified"));
        QTimer::singleShot(0, [] {
            auto dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->setTextValue("Warm / Desk");
            dialog->accept();
        });
        button("Save as…")->click();
        QCOMPARE(pick->currentText(), QString("Warm / Desk"));
        QVERIFY(!mic.names().contains("Warm / Desk"));
        QVERIFY(!playback.get("Warm / Desk").bypass);
        game.select(2);
        QVERIFY(eq::sameEq(p->c, eq::flat()));
        pick->activated(pick->findData("Warm / Desk"));
        QCOMPARE(p->c.db, -4.f);
        QVERIFY(!p->c.bypass);
        p->c.db = -7;
        p->changed();
        button("Update")->click();
        QCOMPARE(playback.get("Warm / Desk").db, -7.f);
        game.select(0);
        QCOMPARE(p->c.db, -4.f);
        QVERIFY(p->c.bypass);
        QVERIFY(pick->currentText().contains("Modified"));
        QVERIFY(s.sync());
        FilterSettings restarted;
        QCOMPARE(eq::load(restarted, 0).db, -4.f);
        QCOMPARE(eq::load(restarted, 2).db, -7.f);
        QCOMPARE(eq::Presets(restarted, false).get("Warm / Desk").db, -7.f);
        button("Revert")->click();
        QCOMPARE(p->c.db, -7.f);
        QVERIFY(p->c.bypass);
        QVERIFY(eq::sameEq(eq::load(s, 1), eq::flat()));
        s.setValue(eq::node(11), "b3_Gain", -3);
        game.select(11);
        QCOMPARE(pick->currentText(), QString("Custom"));
        QCOMPARE(p->c.b[3].gain, -3.f);
    }

    void vocalCues() {
        FilterSettings s;
        s.setValue("voice_in", "mic_noise", .5);
        QScopedPointer<QWidget> page(microphonePage(s, nullptr));
        auto button = page->findChild<QPushButton *>("cueSettings");
        QVERIFY(button && button->isHidden());
        QComboBox *engine = nullptr, *strength = nullptr;
        for (auto box : page->findChildren<QComboBox *>()) {
            if (box->findText("Vocal Cues") >= 0) engine = box;
            if (box->findText("Strong") >= 0) strength = box;
        }
        QVERIFY(engine && strength);
        engine->setCurrentIndex(2);
        engine->activated(2);
        QVERIFY(!button->isHidden() && strength->isHidden());
        button->click();
        auto editor = button->findChild<QDialog *>("vocalCues");
        QVERIFY(editor && editor->windowTitle().endsWith("Mic"));
        QCOMPARE(editor->findChildren<QCheckBox *>().size(), 10);
        auto model = editor->findChild<QComboBox *>();
        QVERIFY(model && model->findText("ONNX FP16") >= 0);
        model->setCurrentText("ONNX FP16");
        auto status = editor->findChild<QLabel *>("cueStatus");
        QVERIFY(status && status->parentWidget() == editor);
        QCOMPARE(cues::restoreMic(s).model, cues::Model::Fp16);
        model->setCurrentIndex(0);
        auto sliders = editor->findChildren<QSlider *>();
        QCOMPARE(sliders.size(), 10);
        QCOMPARE(sliders.front()->value(), -18);
        sliders.front()->setValue(-61);
        editor->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        engine->setCurrentIndex(0);
        engine->activated(0);
        QVERIFY(button->isHidden() && !strength->isHidden());
        QCOMPARE(strength->currentIndex(), 1);
        FilterSettings saved;
        const auto config = cues::restoreMic(saved);
        QVERIFY(!config.enabled && !config.buffered && !config.strong);
        QCOMPARE(config.db[cues::Cough], -61);
        QCOMPARE(config.selected, cues::Settings{}.selected);
    }

    void microphoneLayout() {
        FilterSettings s;
        s.setValue("voice_in", "mic_threshold", -35);
        s.setValue("voice_in", "eq/deep", true);
        QScopedPointer<QWidget> page(microphonePage(s, nullptr));
        page->resize(1212, 770);
        page->show();
        QVERIFY(QTest::qWaitForWindowExposed(page.data()));
        auto preset = page->findChild<QComboBox *>("eqPreset");
        auto bands = page->findChild<QWidget *>("eqBands");
        auto fx = page->findChild<QWidget *>("micEffects");
        auto voice = page->findChild<QGroupBox *>("micVoiceGate");
        QVERIFY(voice && !voice->isChecked());
        auto threshold = voice->findChild<QSlider *>();
        QVERIFY(threshold && !threshold->isEnabled() && !threshold->accessibleName().isEmpty());
        QCOMPARE(threshold->value(), 95);
        QCOMPARE(threshold->maximum(), 99);
        QFile legacy(dir.filePath("legacy"));
        QVERIFY(legacy.open(QIODevice::WriteOnly));
        legacy.close();
        voice->setChecked(true);
        QVERIFY(threshold->isEnabled());
        QFile params(dir.filePath("params"));
        QVERIFY(params.open(QIODevice::ReadOnly));
        const auto first = params.readAll();
        QVERIFY(first.contains("set-param voice_in Props"));
        QVERIFY(first.contains("\"mic:vad\" 1.000000"));
        QVERIFY(first.contains("\"mic:vadThreshold\" 95.000000"));
        auto pending = voice->findChild<QLabel *>("voiceGatePending");
        QVERIFY(pending);
        QTRY_VERIFY(pending->isVisible());
        QVERIFY(legacy.remove());
        threshold->setValue(82);
        QTRY_COMPARE(s.value("voice_in", "mic_vadThreshold").toInt(), 82);
        threshold->setValue(99);
        QTRY_COMPARE(s.value("voice_in", "mic_vadThreshold").toInt(), 99);
        QVERIFY(params.seek(0));
        QVERIFY(params.readAll().contains("\"mic:vadThreshold\" 99.000000"));
        voice->setChecked(false);
        QVERIFY(!threshold->isEnabled() && pending->isHidden());
        voice->setChecked(true);
        QTRY_COMPARE(voice->findChild<QProcess *>()->state(), QProcess::NotRunning);
        QVERIFY(pending->isHidden());
        auto area = page->findChild<QScrollArea *>();
        auto grid = qobject_cast<QGridLayout *>(bands->layout());
        QVERIFY(area && fx && grid && preset);
        QCOMPARE(preset->currentData().toString(), QString("Flat"));
        QVERIFY(bands->width() > page->width() * .9);
        QVERIFY(bands->mapTo(page.data(), QPoint()).y() > fx->mapTo(page.data(), fx->rect().bottomLeft()).y());
        QCOMPARE(area->horizontalScrollBar()->maximum(), 0);
        QVERIFY(grid->itemAtPosition(5, 12));
        QVERIFY(grid->itemAtPosition(5, 12)->widget()->isVisible());
        for (const auto &name : {"Recommended", "Walkie Talkie", "Flat"}) {
            preset->activated(preset->findData(name));
            const auto curve = eq::Presets(s, true).get(name);
            QVERIFY(eq::sameEq(eq::load(s, eq::VoiceMic), curve));
            QVERIFY(eq::sameEq(eq::shared()->route[eq::VoiceMic].curve, curve));
            QCOMPARE(s.value("voice_in", "mic_threshold").toInt(), -35);
            QCOMPARE(s.value("voice_in", "mic_vad").toInt(), 1);
            QCOMPARE(s.value("voice_in", "mic_vadThreshold").toInt(), 99);
            QVERIFY(s.value("voice_in", "eq/deep").toBool());
            if (curve.b[0].type == eq::LowCut) {
                QVERIFY(!grid->itemAtPosition(1, 3)->widget()->isEnabled());
                auto graph = static_cast<eq::Plot *>(page->findChild<QWidget *>("eqPlot"));
                QTest::mouseDClick(graph, Qt::LeftButton, {}, graph->point(0).toPoint());
                QTest::mouseRelease(graph, Qt::LeftButton, {}, graph->point(0).toPoint());
                QCOMPARE(eq::load(s, eq::VoiceMic).b[0].type, float(eq::Peak));
                QVERIFY(grid->itemAtPosition(1, 3)->widget()->isEnabled());
                QCOMPARE(static_cast<QComboBox *>(grid->itemAtPosition(1, 1)->widget())->currentText(), "Peak");
                QVERIFY(eq::sameEq(eq::Presets(s, true).get(name), curve));
            }
        }
        page->resize(730, 680);
        QTRY_VERIFY(grid->itemAtPosition(10, 5));
        QVERIFY(threshold->isVisible() && threshold->width() > 0);
        QCOMPARE(area->horizontalScrollBar()->maximum(), 0);
        page->resize(1212, 770);
        QTRY_VERIFY(grid->itemAtPosition(5, 12));
        for (auto button : page->findChildren<QPushButton *>())
            if (button->text().contains("Add band")) {
                for (int i = 0; i < 6; ++i)
                    button->click();
                QVERIFY(!button->isEnabled());
            }
        QCOMPARE(eq::load(s, eq::VoiceMic).count, 16);
        QTRY_VERIFY(grid->itemAtPosition(8, 12));
        preset->activated(0);
        FilterSettings restored;
        page.reset(microphonePage(restored, nullptr));
        voice = page->findChild<QGroupBox *>("micVoiceGate");
        QVERIFY(voice && voice->isChecked());
        QCOMPARE(voice->findChild<QSlider *>()->value(), 99);
        QTRY_COMPARE(voice->findChild<QProcess *>()->state(), QProcess::NotRunning);
    }

    void responseFill() {
        eq::Plot p;
        p.resize(900, 320);
        for (const auto &curve : {eq::flat(), eq::recommended(), eq::walkieTalkie()}) {
            p.c = curve;
            QImage image(p.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            p.render(&image);
            for (int hz : {430, 1730, 15400}) {
                const int x = qRound(p.X(hz));
                const auto floor = image.pixelColor(x, qRound(p.Y(-13)));
                const auto top = image.pixelColor(x, qRound(p.Y(11)));
                QVERIFY(floor != top);
                QCOMPARE(floor, image.pixelColor(x, qRound(p.Y(-10))));
            }
        }
    }

    void handles() {
        FilterSettings s;
        QWidget bar;
        eq::Editor mic(s, eq::VoiceMic, new QHBoxLayout(&bar));
        auto p = plot(mic);
        QVERIFY(p);
        mic.resize(1100, 720);
        mic.show();
        QVERIFY(QTest::qWaitForWindowExposed(&mic));
        const eq::Band initial{641.3f, 6.6f, .707f, 0};
        p->c.b[5] = initial;
        const QPoint center = p->point(5).toPoint();
        QTest::mouseMove(p, center);
        QCOMPARE(p->selected, 5);
        for (int side : {-1, 1}) {
            auto end = center + QPoint(side * qRound(p->halfWidth(5)), 0);
            QTest::mouseMove(p, end);
            QTest::mousePress(p, Qt::LeftButton, {}, end);
            QCOMPARE(p->widthSide, side);
            auto wide = end + QPoint(side * 35, 12);
            QTest::mouseMove(p, wide);
            QVERIFY(p->c.b[5].q < initial.q);
            auto narrow = end - QPoint(side * 25, 0);
            QTest::mouseMove(p, narrow);
            QTest::mouseRelease(p, Qt::LeftButton, {}, narrow);
            QVERIFY(p->c.b[5].q > initial.q);
            const auto b = eq::load(s, eq::VoiceMic).b[5];
            QCOMPARE(b.hz, initial.hz);
            QCOMPARE(b.gain, initial.gain);
            QCOMPARE(b.q, p->c.b[5].q);
            QCOMPARE(eq::shared()->route[eq::VoiceMic].curve.b[5].q, b.q);
        }
        QTest::mousePress(p, Qt::LeftButton, {}, center);
        QTest::mouseMove(p, center + QPoint(25, 25));
        QTest::mouseRelease(p, Qt::LeftButton, {}, center + QPoint(25, 25));
        QVERIFY(p->c.b[5].hz > initial.hz);
        QVERIFY(p->c.b[5].gain < initial.gain);
        QCOMPARE(p->contextMenuPolicy(), Qt::DefaultContextMenu);
    }

    void virtualBusLayout() {
        FilterSettings s;
        QWidget bar;
        eq::Editor bus(s, 9, new QHBoxLayout(&bar));
        bus.resize(1234, 2100);
        bus.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bus));
        QVERIFY(plot(bus)->height() < 450);

        const auto bands = bus.findChild<QWidget *>("eqBands");
        QVERIFY(bands);
        const auto grid = qobject_cast<QGridLayout *>(bands->layout());
        QVERIFY(grid);
        const auto heading = grid->itemAtPosition(0, 2)->widget();
        const auto first = grid->itemAtPosition(1, 2)->widget();
        const auto last = grid->itemAtPosition(5, 2)->widget();
        QVERIFY(first->y() - heading->geometry().bottom() < first->height());
        QVERIFY(last->geometry().bottom() < bands->height() / 2);
    }

    void shortWindowWithSpatialAudio() {
        FilterSettings settings;
        settings.setValue(eq::node(9), "spatial/enabled", 1);
        settings.setValue(eq::node(9), "spatial/speaker", 1);
        QWidget bar;
        eq::Editor bus(settings, 9, new QHBoxLayout(&bar));
        bus.resize(820, 415);
        bus.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bus));
        auto *bands = bus.findChild<QWidget *>("eqBands");
        auto *stage = bus.findChild<QWidget *>("spatialStage");
        QVERIFY(!bus.findChild<QWidget *>("spatialSpeaker"));
        QVERIFY(!bus.findChild<QWidget *>("spatialAngle"));
        QVERIFY(!bus.findChild<QWidget *>("spatialSpeakerDistance"));
        QVERIFY(bands && stage && stage->isVisible());
        auto *upmix = bus.findChild<QCheckBox *>("spatialFullUpmix");
        QVERIFY(upmix && upmix->isVisible() && upmix->width() >= upmix->minimumSizeHint().width());
        auto *outer = bus.findChild<QScrollArea *>();
        QVERIFY(outer);
        auto *inner = outer->findChild<QScrollArea *>();
        QVERIFY(inner);
        QVERIFY(bus.minimumSizeHint().height() < 415);
        for (int height : {415, 675, 890, 415}) {
            bus.resize(820, height);
            QTRY_COMPARE(bus.height(), height);
            QTRY_COMPARE(outer->verticalScrollBar()->isVisible(), height == 415);
            QTRY_VERIFY(!outer->horizontalScrollBar()->isVisible());
            if (height == 415) {
                QTRY_VERIFY(!inner->verticalScrollBar()->isVisible());
                outer->verticalScrollBar()->setValue(outer->verticalScrollBar()->maximum());
                QVERIFY(!bands->visibleRegion().isEmpty());
            } else {
                QVERIFY(!plot(bus)->visibleRegion().isEmpty());
            }
        }
        const int bandsHeight = bands->height();
        for (auto *b : bus.findChildren<QPushButton *>())
            if (b->text() == "+ Add band")
                b->click();
        QTRY_VERIFY(bands->height() > bandsHeight);
        QTRY_VERIFY(!inner->verticalScrollBar()->isVisible());
        settings.setValue(eq::node(9), "spatial/enabled", 0);
    }

    void copy_data() {
        QTest::addColumn<int>("slot");
        QTest::addColumn<QString>("group");
        QTest::addColumn<bool>("copyEq");
        QTest::addColumn<bool>("copySpatial");
        QTest::newRow("same output visible") << 0 << "Copy EQ and spatial to" << true << true;
        QTest::newRow("different output visible") << 1 << "Copy EQ only to" << true << false;
        QTest::newRow("stream") << 2 << "Copy spatial only to" << false << true;
    }

    void copy() {
        QFETCH(int, slot);
        QFETCH(QString, group);
        QFETCH(bool, copyEq);
        QFETCH(bool, copySpatial);
        FilterSettings s;
        int dest = 3 + slot;
        eq::Curve curve;
        curve.count = 2;
        curve.bypass = 1;
        curve.db = -3;
        curve.b[1] = {640, 6.6f, .707f, 2};
        eq::writeSettings(s, slot, curve);
        spatial::Settings layout{true, true, 82, spatial::defaults(35, 21)};
        layout.fullUpmix = true;
        layout.setLinked(4, false);
        layout.setPosition(4, -138, 36);
        spatial::writeSettings(s, eq::node(slot), layout);
        s.setValue(eq::node(dest), "routeMuted", true);
        QWidget a, b;
        eq::Editor game(s, slot, new QHBoxLayout(&a)), chat(s, 3, new QHBoxLayout(&b));
        game.enableCopy({{"Game", &game}, {"Chat", &chat}});
        auto source = plot(game);
        auto target = plot(chat);
        QVERIFY(source && target);
        float previous = target->c.db;
        auto area = slot == 1 ? game.findChild<QWidget *>("eqBands") : source;
        QVERIFY(area);
        QPoint pos(8, 8);
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, area->mapToGlobal(pos));
        QApplication::sendEvent(area, &event);
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        QAction *action = nullptr;
        for (auto item : menu->actions()) {
            if (item->text() == group) {
                QCOMPARE(item->menu()->actions().size(), 1);
                action = item->menu()->actions().first();
            }
        }
        QVERIFY(action);
        QCOMPARE(action->text(), QString("Chat · A%1").arg(slot));
        action->trigger();
        menu->close();
        QCOMPARE(target->id, 3);
        QCOMPARE(target->c.db, slot == 0 ? curve.db : previous);
        chat.select(dest);
        QCOMPARE(target->c.db, copyEq ? curve.db : 0.f);
        QCOMPARE(target->c.count, copyEq ? 2 : 10);
        QCOMPARE(target->c.bypass, int(copyEq));
        if (copyEq) {
            QCOMPARE(target->c.b[1].q, curve.b[1].q);
            QCOMPARE(target->c.b[1].type, curve.b[1].type);
            QCOMPARE(eq::shared()->route[dest].curve.db, curve.db);
        }
        QCOMPARE(bool(eq::shared()->route[dest].seq), copyEq);
        QCOMPARE(bool(eq::shared()->spatialSlots[dest].seq), copySpatial);
        FilterSettings saved;
        const auto spatial = spatial::readSettings(saved, eq::node(dest), dest);
        QCOMPARE(spatial.enabled, copySpatial);
        QCOMPARE(spatial.fullUpmix, copySpatial);
        QCOMPARE(spatial.tuning, copySpatial ? 82 : 50);
        QCOMPARE(spatial.layout[0].distance, copySpatial ? 21 : 65);
        QCOMPARE(spatial.layout[4].angle, copySpatial ? -138 : -145);
        QCOMPARE(spatial.layout[4].distance, copySpatial ? 36 : 65);
        QCOMPARE(spatial.layout[5].distance, copySpatial ? 21 : 65);
        QCOMPARE(spatial.isLinked(4), !copySpatial);
        QVERIFY(saved.routeMuted(eq::node(dest)));
        QVERIFY(!saved.value(eq::node(6 + slot), "eq/db").isValid());
    }
};

QTEST_MAIN(EqualizerTest)
#include "equalizer.moc"
