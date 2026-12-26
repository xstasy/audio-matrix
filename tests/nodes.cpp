#include "nodes_canvas.h"
#include <QtTest>

using namespace Nodes;
namespace {
QJsonObject node(QString id, QString kind, bool input, bool output, QString media = "audio") {
    return {{"id", id},       {"node", id},       {"name", id},    {"kind", kind},
            {"input", input}, {"output", output}, {"media", media}};
}
QJsonObject link(QString source, QString target) {
    return {{"source", source}, {"target", target}};
}
Layout sample() {
    QJsonArray nodes{node("bus_game", "sink", true, true),
                     node("bus_chat", "sink", true, true),
                     node("bus_media", "sink", true, true),
                     node("bus_aux", "sink", true, true),
                     node("bus_stream", "sink", true, true),
                     node("headset", "sink", true, true),
                     node("browser", "app", false, true),
                     node("player", "app", false, true),
                     node("spotify", "app", false, true),
                     node("radio", "sink", true, true),
                     node("alsa_input.mic", "source", false, true),
                     node("voice_in", "filter", true, false),
                     node("voice_out", "source", false, true),
                     node("recorder", "consumer", true, true),
                     node("stream-capture", "consumer", true, true),
                     node("kwin_wayland", "app", false, true, "video"),
                     node("video-in", "consumer", true, false, "video")};
    QJsonArray links{link("browser", "bus_media"),         link("player", "bus_media"),
                     link("spotify", "bus_aux"),           link("spotify", "radio"),
                     link("alsa_input.mic", "voice_in"),   link("voice_out", "recorder"),
                     link("bus_stream", "stream-capture"), link("kwin_wayland", "video-in")};
    MixerState mixer;
    mixer.devices = {"headset", "speakers", "bus_stream"};
    mixer.labels = {"Headphones", "Speakers", "Stream"};
    mixer.enabled[0][0] = true;
    return arrange({{"nodes", nodes}, {"links", links}}, mixer);
}
QRectF locate(const Layout &g, QString id) {
    for (auto &card : g.cards) {
        const int i = card.rows.indexOf(id);
        if (i >= 0)
            return card.row(i);
    }
    qFatal("Row missing");
}
} // namespace

class NodesTest : public QObject {
    Q_OBJECT
    QTemporaryDir temp;
  private slots:
    void initTestCase() {
        QVERIFY(temp.isValid());
        qputenv("XDG_CONFIG_HOME", temp.path().toUtf8());
    }
    void layout() {
        const auto g = sample();
        QSet<QString> placed;
        for (const auto &c : g.cards) {
            for (const auto &d : g.cards)
                if (c.key != d.key)
                    QVERIFY(!d.rect.intersects(c.rect));
            for (const auto &id : c.rows) {
                QVERIFY(!placed.contains(id));
                placed.insert(id);
            }
        }
        QCOMPARE(placed.size(), g.nodes.size());
        QCOMPARE(g.lanes.size(), 2);
        QCOMPARE(locate(g, "browser").bottom(), locate(g, "player").top());
        QVERIFY(locate(g, "stream-capture").left() > locate(g, "bus_stream").right());
        QVERIFY(locate(g, "recorder").left() > locate(g, "voice_out").right());
        QVERIFY(locate(g, "bus_chat").top() < locate(g, "bus_game").top());
        QVERIFY(!g.allowed("kwin_wayland", "bus_game"));
        QVERIFY(g.allowed("kwin_wayland", "video-in"));
        QVERIFY(!g.allowed("voice_out", "voice_in"));
        QVERIFY(g.allowed("alsa_input.mic", "voice_in"));
        QVERIFY(!g.allowed("headset", "bus_game"));
        QVERIFY(!g.allowed("spotify", g.slotsById[1]));
        QVERIFY(g.allowed("bus_game", g.slotsById[1]));
        QCOMPARE(g.connection("bus_game", "headset").type, Link::Send);
        QCOMPARE(g.connection("spotify", "headset").type, Link::External);
        QVERIFY(arrange({}, {}).lanes.isEmpty());
    }
    void gestures() {
        const auto g = sample();
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QList<QPair<Cable, Cable>> edits;
        connect(&view, &Canvas::edit, &view, [&](Cable next, Cable old) { edits.append({next, old}); });
        auto out = [&](QString id) {
            auto r = locate(g, id);
            return QPointF(r.right(), r.center().y()).toPoint();
        };
        auto center = [&](QString id) { return locate(g, id).center().toPoint(); };
        auto drag = [&](QPoint start, QPoint end) {
            QTest::mousePress(&view, Qt::LeftButton, {}, start);
            QTest::mouseMove(&view, end);
            QTest::mouseRelease(&view, Qt::LeftButton, {}, end);
        };
        drag(out("spotify"), center("bus_media"));
        QCOMPARE(edits.size(), 1);
        QCOMPARE(edits.last().first.source, "spotify");
        QCOMPARE(edits.last().first.target, "bus_media");
        QVERIFY(edits.last().second.target.isEmpty());
        auto auxCable = out("spotify") + QPoint(21, 0);
        drag(auxCable, center("bus_chat"));
        QCOMPARE(edits.size(), 2);
        QCOMPARE(edits.last().first.target, "bus_chat");
        QCOMPARE(edits.last().second.target, "bus_aux");
        drag(auxCable, center("radio")); // dropping on a duplicate preserves both
        drag(auxCable, QPoint(20, 20));
        drag(out("spotify"), center("video-in"));
        QCOMPARE(edits.size(), 2);
        QTest::mouseClick(&view, Qt::LeftButton, {}, auxCable);
        QTest::keyClick(&view, Qt::Key_Delete);
        QCOMPARE(edits.size(), 3);
        QCOMPARE(edits.last().second.source, "spotify");
        QCOMPARE(edits.last().second.target, "bus_aux");
        QVERIFY(edits.last().first.target.isEmpty());
        drag(out("bus_game"), center("bus_stream"));
        QCOMPARE(edits.size(), 4);
        QCOMPARE(edits.last().first.type, Link::Send);
        QCOMPARE(edits.last().first.bus, 0);
        QCOMPARE(edits.last().first.slot, 2);
        QTest::mouseClick(&view, Qt::LeftButton, {}, center(g.sendId(0, 0)));
        QCOMPARE(edits.size(), 5);
        QCOMPARE(edits.last().second.type, Link::Send);
        QCOMPARE(edits.last().second.slot, 0);
        drag(out("browser"), center("bus_chat"));
        QCOMPARE(edits.last().first.source, "browser");
        drag(out("player"), center("bus_chat"));
        QCOMPARE(edits.last().first.source, "player");
        auto before = edits.size();
        QTest::mousePress(&view, Qt::LeftButton, {}, out("spotify"));
        QTest::keyClick(&view, Qt::Key_Escape);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, center("bus_game"));
        QCOMPARE(before, edits.size());
        drag(center("spotify"), center("spotify") + QPoint(0, 60));
        view.setLayoutData(g);
        drag(out("spotify") + QPoint(0, 60), center("bus_game"));
        QCOMPARE(edits.size(), before + 1);
        view.resetLayout();
        drag(out("spotify"), center("bus_game"));
        QCOMPARE(edits.size(), before + 2);
        view.search("radio");
        view.nextMatch();
        view.fit();
        QVERIFY(!view.grab().isNull());
    }
};
QTEST_MAIN(NodesTest)
#include "nodes.moc"
