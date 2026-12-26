#include "equalizer.h"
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
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QVERIFY(eq::shared());
        QVERIFY(QFile::exists(dir.filePath("matrix-eq-v5")));
    }

    void handles() {
        FilterSettings s;
        QWidget bar;
        eq::Editor mic(s, 12, new QHBoxLayout(&bar));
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
            const auto b = eq::load(s, 12).b[5];
            QCOMPARE(b.hz, initial.hz);
            QCOMPARE(b.gain, initial.gain);
            QCOMPARE(b.q, p->c.b[5].q);
            QCOMPARE(eq::shared()->route[12].curve.b[5].q, b.q);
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
