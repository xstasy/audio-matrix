#include "nodes_canvas.h"
#include "participant_status.h"
#include <QHelpEvent>
#include <QInputDialog>
#include <QToolTip>
#include "nodes_view.h"
#include "nodes_page.h"
#include "nodes_summary.h"
#include "nodes_visibility.h"
#include "audio_session.h"
#include "mixer_theme.h"
#include <QAbstractButton>
#include <QMenu>
#include <QLineEdit>
#include <QVBoxLayout>
#include <QtTest>

using namespace Nodes;
namespace {
QJsonObject node(QString id, QString kind, bool input, bool output, QString media = "audio") {
    return {{"id", id},       {"node", id},       {"name", id},    {"kind", kind},
            {"input", input}, {"output", output}, {"media", media}};
}
QJsonObject graphLink(QString source, QString target) {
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
    QJsonArray links{graphLink("browser", "bus_media"),         graphLink("player", "bus_media"),
                     graphLink("spotify", "bus_aux"),           graphLink("spotify", "radio"),
                     graphLink("alsa_input.mic", "voice_in"),   graphLink("voice_out", "recorder"),
                     graphLink("bus_stream", "stream-capture"), graphLink("kwin_wayland", "video-in")};
    MixerState mixer;
    mixer.devices = {"headset", "speakers", "bus_stream"};
    mixer.labels = {"Headphones", "Speakers", "Stream"};
    mixer.enabled[0][0] = true;
    return arrange({{"nodes", nodes}, {"links", links}}, mixer);
}
// Use the same graph for both sizes and all themes, without starting a live session.
MixerState routes() {
    MixerState m;
    m.devices = {"maxwell", "speakers", "bus_stream"};
    m.labels = {"Maxwell", "Speakers", "Stream"};
    m.enabled[0] = {true, false, true};
    m.enabled[1] = {true, false, false};
    m.enabled[2] = {true, true, true};
    m.enabled[3] = {false, true, false};
    return m;
}

QJsonObject graph() {
    auto named = [](QString id, QString name, QString kind, QString icon = {}) {
        auto obj = node(id, kind, kind != "app" && kind != "source", kind != "consumer");
        obj["name"] = name;
        obj["icon"] = icon;
        return obj;
    };
    QJsonArray nodes{node("bus_game", "sink", true, true),
                     node("bus_chat", "sink", true, true),
                     node("bus_media", "sink", true, true),
                     node("bus_aux", "sink", true, true),
                     node("bus_stream", "sink", true, true),
                     node("maxwell", "sink", true, true),
                     named("discord", "Discord Voice", "app", "discord"),
                     named("game", "pengvin-audio", "app"),
                     named("spotify", "Spotify", "app"),
                     named("monitor", "MPG321UX OLED", "sink"),
                     named("radio", "xAudioIV", "sink"),
                     named("capture", "PengVIn", "consumer"),
                     named("usb", "HD Pro Webcam C920", "source"),
                     named("alsa_input.mic", "Maxwell 2 Mic", "source"),
                     node("voice_in", "filter", true, false),
                     node("voice_out", "source", false, true),
                     named("mic", "Discord mic", "consumer", "discord"),
                     node("HD Pro Webcam C920", "source", false, true, "video")};
    QJsonArray links{graphLink("discord", "bus_chat"), graphLink("game", "bus_game"),
                     graphLink("spotify", "bus_aux"),  graphLink("spotify", "radio"),
                     graphLink("radio", "capture"),    graphLink("alsa_input.mic", "voice_in"),
                     graphLink("voice_out", "mic")};
    return {{"nodes", nodes}, {"links", links}};
}
void processSend(int index, float left, float right, int frames = 128) {
    eq::Processor processor;
    processor.begin(index);
    for (int i = 0; i < frames; ++i) {
        processor.process(left, 0);
        processor.process(right, 1);
        ++processor.pos;
    }
    processor.end();
}
QAbstractButton *button(QWidget &w, QString name) {
    for (auto *b : w.findChildren<QAbstractButton *>())
        if (b->accessibleName().simplified() == name)
            return b;
    return nullptr;
}
QRectF locate(const Layout &g, QString id) {
    for (auto &card : g.cards) {
        const int i = card.rows.indexOf(id);
        if (i >= 0)
            return card.row(i);
    }
    qFatal("Row missing");
}
bool placed(const Layout &g, const QString &id) {
    return std::any_of(g.cards.cbegin(), g.cards.cend(),
                       [&](const Card &c) { return c.rows.contains(id); });
}

void dragCard(Canvas &canvas, QPointF from, QPointF to, Qt::KeyboardModifiers modifiers = {}) {
    QTest::mousePress(&canvas, Qt::LeftButton, modifiers, from.toPoint());
    QTest::mouseMove(&canvas, to.toPoint());
    QTest::mouseRelease(&canvas, Qt::LeftButton, modifiers, to.toPoint());
}
} // namespace

class NodesTest : public QObject {
    Q_OBJECT
    QTemporaryDir temp;
  private slots:
    void quickTabChangesDiscardOldGraphs() {
        SnapshotState state;
        QVERIFY(state.acceptGraph());
        state.pause();
        QVERIFY(state.waiting());
        QVERIFY(!state.acceptGraph());
        state.pause(); // Back and away again before either pause was acknowledged.
        state.paused();
        QVERIFY(!state.acceptGraph());
        state.paused();
        QVERIFY(state.waiting());
        QVERIFY(state.acceptGraph());
        QVERIFY(!state.waiting());
    }
    void processedStreamsHaveProtectedLinks() {
        auto playback = node("browser", "app", false, true);
        playback["readOnly"] = true;
        auto cable = graphLink("browser", "bus_media");
        cable["readOnly"] = true;
        QJsonArray nodes{playback, node("bus_media", "sink", true, true), node("bus_game", "sink", true, true)};
        auto g = arrange({{"nodes", nodes}, {"links", QJsonArray{cable}}}, routes());
        QVERIFY(!g.allowed("browser", "bus_game"));
        QVERIFY(g.cables.contains(Cable{"browser", "bus_media", Link::Internal}));
    }
    void combinedFluxerPlayback() {
        auto player = node("fluxer-group:test", "app", false, true);
        player["node"] = "Fluxer (Audio Matrix)";
        player["name"] = player["node"];
        player["memberCount"] = 3;
        player["key"] = "fluxer/regular";
        const QJsonObject graph{{"nodes", QJsonArray{player, node("bus_chat", "sink", true, true),
                                                      node("bus_game", "sink", true, true)}},
                                {"links", QJsonArray{graphLink("fluxer-group:test", "bus_chat")}}};
        setApplicationsGrouped(false);
        const auto layout = arrange(graph, routes());
        const auto group = layout.nodes.value("fluxer-group:test");
        QCOMPARE(group.caption(), "Fluxer audio");
        QCOMPARE(group.icon, "fluxer");
        QCOMPARE(group.memberCount, 3);
        QVERIFY(layout.allowed(group.id, "bus_game"));
        Canvas canvas(nullptr);
        canvas.resize(1000, 540);
        canvas.setLayoutData(layout);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.search("Fluxer (Audio Matrix)");
        canvas.nextMatch();
        const auto pos = canvas.rect().center();
        QHelpEvent event(QEvent::ToolTip, pos, canvas.mapToGlobal(pos));
        QApplication::sendEvent(&canvas, &event);
        QVERIFY(QToolTip::text().contains("3 playback streams"));
        QVERIFY(QToolTip::text().contains("all 3 streams"));
        QToolTip::hideText();
    }

    void fluxerCallerNamesAndHover() {
        const QString id = "1324000000000000999", title = "fluxer-user-delta-" + id;
        auto caller = node("first", "app", false, true);
        caller["name"] = "Delta <guest>";
        caller["node"] = "Fluxer (Audio Matrix)";
        caller["participantId"] = id;
        caller["participantStream"] = title;
        caller["participantManaged"] = true;
        caller["readOnly"] = true;
        auto standalone = caller;
        standalone["id"] = "second";
        standalone["name"] = "Jordan";
        standalone["participantId"] = "234";
        standalone["participantStream"] = "fluxer-user-jordan-234";
        standalone["participantManaged"] = false;
        standalone["readOnly"] = false;
        QJsonArray nodes{caller, standalone, node("bus_chat", "sink", true, true)};
        QJsonArray links{graphLink("first", "bus_chat"), graphLink("second", "bus_chat")};
        auto mixer = routes();
        mixer.config.buses[1].name = "Calls";
        const auto layout = arrange({{"nodes", nodes}, {"links", links}}, mixer);
        QCOMPARE(layout.nodes["first"].caption(), "Delta <guest>");
        QCOMPARE(layout.nodes["first"].icon, "fluxer");
        QCOMPARE(layout.nodes["second"].caption(), "Jordan");
        QCOMPARE(locate(layout, "first").bottom(), locate(layout, "second").top());
        QVERIFY(!layout.allowed("first", "bus_chat"));

        auto profile = ParticipantProfile::defaults();
        profile["muted"] = true;
        profile["volume"] = -3.5;
        profile["eq"] = true;
        profile["plugins"] = QJsonArray{QJsonObject{{"id", "test"}, {"name", "De-esser"},
            {"uid", QString(32, 'a')}, {"params", QJsonObject{}}, {"enabled", true}}};
        QVERIFY(ParticipantProfile::save(id, profile));
        const auto dir = ParticipantStatus::directory();
        QVERIFY(QDir().mkpath(dir.path()));
        QFile file(dir.filePath(id + ".json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QJsonObject status{{"pid", QCoreApplication::applicationPid()}, {"id", id},
                           {"status", "warning"}, {"warning", "Bypassed <plugin>"}};
        file.write(QJsonDocument(status).toJson());
        file.close();

        Canvas canvas(nullptr);
        canvas.resize(1000, 540);
        canvas.setLayoutData(layout);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QSignalSpy hints(&canvas, &Canvas::hintChanged);
        for (const QString &term : QStringList{"DELTA", id, title}) {
            canvas.search(term);
            QVERIFY(hints.last().first().toString().contains("1 match"));
        }
        auto hover = [&] {
            const auto pos = canvas.rect().center();
            QHelpEvent event(QEvent::ToolTip, pos, canvas.mapToGlobal(pos));
            QApplication::sendEvent(&canvas, &event);
            return QToolTip::text();
        };
        canvas.nextMatch();
        const auto tip = hover();
        for (const QString &part : QStringList{"Delta &lt;guest&gt;", "User ID " + id, title,
                                                "Fluxer voices → Calls", "Muted", "-3.5 dB", "EQ",
                                                "De-esser", "Bypassed &lt;plugin&gt;"})
            QVERIFY2(tip.contains(part), qPrintable(tip));
        QVERIFY(!tip.contains("<guest>"));
        profile["muted"] = false;
        QVERIFY(ParticipantProfile::save(id, profile));
        QVERIFY(file.remove());
        const auto updated = hover();
        QVERIFY(updated.contains("Unmuted"));
        QVERIFY(!updated.contains("Bypassed"));
        // The two indicators change independently without a graph rebuild.
        const auto badgeRect = QRect(canvas.rect().center() + QPoint(20, -23), QSize(74, 46));
        const auto hasColor = [&](const QColor &color) {
            auto image = canvas.grab(badgeRect).toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y) == color) return true;
            return false;
        };
        const QColor eqTag("#d2afff"), fxTag("#70e5c3");
        QTRY_VERIFY(hasColor(eqTag) && hasColor(fxTag));
        profile["eq"] = false;
        QVERIFY(ParticipantProfile::save(id, profile));
        QTRY_VERIFY(!hasColor(eqTag) && hasColor(fxTag));
        profile["plugins"] = QJsonArray{};
        QVERIFY(ParticipantProfile::save(id, profile));
        QTRY_VERIFY(!hasColor(eqTag) && !hasColor(fxTag));
        profile["compressor"] = true;
        QVERIFY(ParticipantProfile::save(id, profile));
        QTRY_VERIFY(!hasColor(eqTag) && hasColor(fxTag));
        QSignalSpy changes(&canvas, &Canvas::muteCaller), edits(&canvas, &Canvas::edit);
        const auto center = canvas.rect().center();
        const auto toggle = center + QPoint(70, -11);
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, toggle);
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.last().at(0).toString(), id);
        QVERIFY(changes.last().at(1).toBool());
        profile["muted"] = true;
        QVERIFY(ParticipantProfile::save(id, profile));
        canvas.hide();
        canvas.show();
        canvas.zoom(2., center);
        const auto zoomed = center + 2 * (toggle - center);
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, zoomed);
        QCOMPARE(changes.size(), 2);
        QVERIFY(!changes.last().at(1).toBool());
        dragCard(canvas, zoomed, zoomed + QPoint(12, 0));
        QCOMPARE(changes.size(), 2);
        QVERIFY(edits.isEmpty());
        canvas.actualSize();

        // An unreadable profile may contain a mute. Never let a stale
        // switch silently replace it with defaults.
        QFile bad(ParticipantProfile::path(id));
        QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
        bad.write("{}");
        bad.close();
        canvas.setLayoutData(layout);
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, toggle);
        QCOMPARE(changes.size(), 2);
        QVERIFY(!ParticipantProfile::load(id));
        QVERIFY(bad.remove());
        canvas.search("Jordan");
        canvas.nextMatch();
        const auto other = hover();
        QVERIFY(other.contains("Standalone → Calls"));
        QVERIFY(!other.contains("dB"));
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, toggle);
        QCOMPARE(changes.size(), 2);
        QVERIFY(edits.isEmpty());
        QToolTip::hideText();
    }

    void callerBadgesOpenSettingsWithoutMuting() {
        const QString id = "1324000000000000789";
        auto caller = node("caller", "app", false, true);
        caller["participantId"] = id;
        caller["participantManaged"] = true;
        caller["readOnly"] = true;
        auto route = graphLink("caller", "bus_chat");
        route["readOnly"] = true;
        const auto layout = arrange({{"nodes", QJsonArray{caller, node("bus_chat", "sink", true, true)}},
                                     {"links", QJsonArray{route}}}, routes());
        auto profile = ParticipantProfile::defaults();
        profile["eq"] = true;
        profile["muted"] = true;
        profile["plugins"] = QJsonArray{QJsonObject{{"id", "test"}, {"uid", QString(32, 'c')},
                                                    {"params", QJsonObject{}}, {"enabled", true}}};
        Canvas canvas(nullptr);
        canvas.resize(1000, 540);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        auto refresh = [&] {
            QVERIFY(ParticipantProfile::save(id, profile));
            canvas.setLayoutData(layout);
            canvas.search(id);
            canvas.nextMatch();
        };
        refresh();
        QSignalSpy opened(&canvas, &Canvas::openCaller), muted(&canvas, &Canvas::muteCaller),
                   edited(&canvas, &Canvas::edit);
        const auto center = canvas.rect().center();
        const auto right = center + QPoint(70, 11), left = right - QPoint(29, 0);
        const auto click = [&](QPoint position, CallerSection section) {
            QTest::mouseClick(&canvas, Qt::LeftButton, {}, position);
            QCOMPARE(opened.size(), 1);
            const auto event = opened.takeFirst();
            QCOMPARE(event.at(0).toString(), id);
            QCOMPARE(event.at(1).value<CallerSection>(), section);
        };
        click(left, CallerSection::Equalizer);
        click(right, CallerSection::Plugins);
        profile["compressor"] = true;
        refresh();
        click(right, CallerSection::Voice);
        profile["compressor"] = false;
        profile["vocalCues"] = QJsonObject{{"enabled", true}};
        refresh();
        click(right, CallerSection::Voice);
        profile.remove("vocalCues");
        profile["plugins"] = QJsonArray{};
        refresh();
        // With no other effects, EQ occupies the rightmost badge.
        click(right, CallerSection::Equalizer);
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, left);
        QTest::mouseClick(&canvas, Qt::LeftButton, Qt::ControlModifier, right);
        QVERIFY(canvas.arrangingCards());
        canvas.cancel();
        QVERIFY(opened.isEmpty() && muted.isEmpty());
        canvas.zoom(2., center);
        const auto zoomed = center + 2 * (right - center);
        click(zoomed, CallerSection::Equalizer);
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, zoomed - QPoint(0, 44));
        QCOMPARE(muted.size(), 1);
        QVERIFY(!muted.first().at(1).toBool());
        dragCard(canvas, zoomed, zoomed - QPoint(56, 0));
        QCOMPARE(muted.size(), 1);
        QVERIFY(opened.isEmpty() && edited.isEmpty());
        QVERIFY(ParticipantProfile::load(id) == profile);
        canvas.resetLayout();
    }

    void customBusesAndOptionalOutputs() {
        auto m = routes();
        m.outputIcons = {"Microphone", "Broadcast", "Keyboard"};
        const auto customized = arrange(graph(), m);
        for (int slot = 0; slot < 3; ++slot)
            QCOMPARE(customized.nodes.value(customized.slotsById[slot]).icon, m.outputIcons[slot]);
        QCOMPARE(customized.cables, arrange(graph(), routes()).cables);
        m.config.a1 = false;
        m.config.buses.insert(2, {"x000000000aaa", "Browser", "#3366cc", "Browser", 4});
        m.enabled[2][2] = true;
        auto g = arrange({}, m);
        QCOMPARE(g.buses.size(), 5);
        const auto bus = g.nodes.value(g.buses[2]);
        QCOMPARE(bus.name, "Browser");
        QCOMPARE(bus.dspSlot, 4);
        QCOMPARE(bus.icon, "Browser");
        QCOMPARE(bus.color(), QColor("#3366cc"));
        QVERIFY(g.slotsById[1].isEmpty());
        QVERIFY(!g.nodes.contains(g.sendId(2,1)));
        const auto send = g.connection(g.buses[2],g.slotsById[2]);
        QVERIFY(g.cables.contains(send));
        QVERIFY(g.describe(send).startsWith("Browser"));
        QCOMPARE(g.nodes.value(g.slotsById[2]).meter, 8);
        m.config.a2 = false;
        g = arrange({}, m);
        QVERIFY(!g.nodes.contains(g.sendId(2,2)));
        QCOMPARE(g.nodes.value(g.slotsById[0]).meter, 6);
    }

    void initTestCase() {
        QVERIFY(temp.isValid());
        qputenv("XDG_CONFIG_HOME", temp.path().toUtf8());
        QVERIFY(qputenv("XDG_RUNTIME_DIR", temp.path().toUtf8()));
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, temp.path());
    }
    void cleanup() {
        QSettings("LocalAudio", "Nodes").remove("Names");
        QSettings("LocalAudio", "Nodes").remove("Positions");
        QSettings("LocalAudio", "Nodes").remove("GroupApplications");
        QSettings("LocalAudio", "Nodes").remove("GroupParticipants");
        resetHiddenNodes();
    }
    void applicationCards() {
        auto first = node("a", "app", false, true);
        first["name"] = "Fluxer";
        first["key"] = "stream/fluxer";
        auto second = first;
        second["id"] = "b";
        auto caller = node("c", "app", false, true);
        caller["name"] = "Alex";
        caller["participantId"] = "1324000000000000999";
        caller["participantManaged"] = true;
        caller["readOnly"] = true;
        auto idle = caller;
        idle["id"] = "idle";
        idle["participantId"] = "123";
        auto data = [&](const QString &bus) {
            auto managed = graphLink(caller["id"].toString(), "bus_chat");
            managed["readOnly"] = true;
            return QJsonObject{
                {"nodes", QJsonArray{first, second, caller, idle, node("unassigned", "app", false, true),
                                    node("bus_chat", "sink", true, true), node("bus_media", "sink", true, true)}},
                {"links", QJsonArray{graphLink("a", "bus_chat"), graphLink("b", bus), managed}}};
        };
        auto card = [](const Layout &g, const QString &id) {
            for (const auto &c : g.cards)
                if (c.rows.contains(id)) return c;
            return Card{};
        };
        QVERIFY(applicationsGrouped());
        const auto grouped = arrange(data("bus_chat"), routes());
        QCOMPARE(card(grouped, "a").key, "@bus_chat-apps");
        QCOMPARE(card(grouped, "c").rows, QStringList{"c"});
        QCOMPARE(card(grouped, "idle").key, "playback-participants");
        QCOMPARE(locate(grouped, "c").bottom() + gridPitch, locate(grouped, "a").top());
        setApplicationsGrouped(false);
        setParticipantsGrouped(false);
        const auto separate = arrange(data("bus_chat"), routes());
        QCOMPARE(separate.cables, grouped.cables);
        for (const auto *g : {&grouped, &separate}) {
            QCOMPARE(locate(*g, "c").height(), 4 * gridPitch);
            QCOMPARE(locate(*g, "idle").height(), 4 * gridPitch);
            for (const auto &id : {"a", "b", "unassigned"})
                QCOMPARE(locate(*g, id).height(), 3 * gridPitch);
            for (const auto &a : g->cards)
                for (const auto &b : g->cards)
                    if (a.key != b.key) QVERIFY(!a.rect.intersects(b.rect));
        }
        QVERIFY(card(separate, "a").key != card(separate, "b").key);
        for (const auto &id : {"a", "b", "c", "idle", "unassigned"})
            QCOMPARE(card(separate, id).rows, QStringList{id});
        const auto rejoined = [&] {
            caller["id"] = "new-id";
            caller["key"] = "renamed";
            caller["name"] = "Zoe";
            return arrange(data("bus_media"), routes());
        }();
        QCOMPARE(card(rejoined, "new-id").key, card(separate, "c").key);
        QCOMPARE(card(rejoined, "a").key, card(separate, "a").key);
        QCOMPARE(card(rejoined, "b").key, card(separate, "b").key);
        QCOMPARE(locate(rejoined, "b").center().y(), locate(rejoined, "bus_media").center().y());
    }
    void participantGroups() {
        auto a = node("a", "app", false, true);
        a["participantId"] = "123";
        a["participantManaged"] = true;
        auto b = a;
        b["id"] = "b";
        b["participantId"] = "456";
        auto regular = node("fluxer-group:test", "app", false, true);
        regular["memberCount"] = 2;
        auto player = node("player", "app", false, true);
        QJsonArray links;
        for (auto id : {"a", "b", "fluxer-group:test", "player"})
            links << graphLink(id, "bus_chat");
        QJsonObject data{{"nodes", QJsonArray{a, b, regular, player, node("bus_chat", "sink", true, true)}},
                         {"links", links}};
        const auto cables = arrange(data, routes()).cables;
        for (bool people : {false, true}) for (bool apps : {false, true}) {
            setParticipantsGrouped(people);
            setApplicationsGrouped(apps);
            const auto g = arrange(data, routes());
            QCOMPARE(g.cables, cables);
            QCOMPARE(locate(g, "a").bottom() == locate(g, "b").top(), people);
            for (const auto &card : g.cards) {
                if (card.rows.contains("a")) {
                    QCOMPARE(card.rows.contains("b"), people);
                    QVERIFY(!card.rows.contains("fluxer-group:test"));
                }
                if (card.rows.contains("fluxer-group:test")) {
                    QCOMPARE(card.rows.contains("player"), apps);
                    QVERIFY(!card.rows.contains("b"));
                }
            }
            QVERIFY(locate(g, "b").bottom() < locate(g, "fluxer-group:test").top());
        }
    }
    void renameNode() {
        auto caller = node("caller", "app", false, true);
        caller["name"] = "Alex";
        caller["participantId"] = "123456789012345678";
        caller["participantManaged"] = true;
        caller["readOnly"] = true;
        auto graph = [&] {
            auto link = graphLink(caller["id"].toString(), "bus_chat");
            link["readOnly"] = true;
            return arrange({{"nodes", QJsonArray{caller, node("bus_chat", "sink", true, true)}},
                            {"links", QJsonArray{link}}}, routes());
        };
        auto layout = graph();
        Canvas canvas(nullptr);
        canvas.resize(layout.size.toSize());
        canvas.setLayoutData(layout);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QSignalSpy edits(&canvas, &Canvas::edit), mutes(&canvas, &Canvas::muteCaller);
        QSignalSpy hints(&canvas, &Canvas::hintChanged);
        auto rename = [&](QString id, QString name, bool reset = false, bool cancel = false) {
            QTimer::singleShot(0, &canvas, [&] {
                auto *menu = canvas.findChild<QMenu *>();
                if (!menu) return;
                for (auto *action : menu->actions()) {
                    if (action->text() != (reset ? "Reset name" : "Rename…")) continue;
                    if (!reset) QTimer::singleShot(0, &canvas, [&, name, cancel] {
                        auto *dialog = canvas.findChild<QInputDialog *>();
                        if (!dialog) return;
                        dialog->setTextValue(name);
                        if (cancel) dialog->reject();
                        else dialog->accept();
                    });
                    menu->setActiveAction(action);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return;
                }
                menu->close();
            });
            QTest::mouseClick(&canvas, Qt::RightButton, {}, locate(layout, id).center().toPoint());
        };
        auto matches = [&](QString query) {
            canvas.search(query);
            return hints.last().first().toString().contains("1 match");
        };
        rename("caller", "  Short <&>  ");
        QVERIFY(matches("short <&>"));
        QVERIFY(matches("Alex"));
        rename("caller", "Cancelled", false, true);
        QVERIFY(matches("short"));
        rename("bus_chat", "Friends");
        // Bus names also appear in each of their three send descriptions.
        canvas.search("Friends");
        QVERIFY(hints.last().first().toString().contains("4 matches"));
        rename("bus_chat", "  ");
        canvas.search("Friends");
        QCOMPARE(hints.last().first().toString(), "No matching nodes");
        canvas.resetLayout();
        caller["id"] = "reconnected";
        caller["name"] = "New username";
        layout = graph();
        canvas.setLayoutData(layout);
        QVERIFY(matches("Short"));
        QVERIFY(matches("New username"));
        canvas.nextMatch();
        const auto pos = canvas.rect().center();
        QHelpEvent event(QEvent::ToolTip, pos, canvas.mapToGlobal(pos));
        QApplication::sendEvent(&canvas, &event);
        QVERIFY(QToolTip::text().contains("Short &lt;&amp;&gt;"));
        QVERIFY(QToolTip::text().contains("New username"));
        QToolTip::hideText();
        canvas.fit();
        rename("reconnected", {}, true);
        QVERIFY(!matches("Short"));
        QVERIFY(matches("New username"));
        QVERIFY(edits.isEmpty());
        QVERIFY(mutes.isEmpty());
    }
    void applicationMenu() {
        auto caller = node("caller", "app", false, true);
        caller["readOnly"] = true;
        caller["participantManaged"] = true;
        caller["participantId"] = "123";
        auto protectedLink = graphLink("caller", "bus_chat");
        protectedLink["readOnly"] = true;
        const QJsonObject data{{"nodes", QJsonArray{caller, node("bus_chat", "sink", true, true),
                                                   node("player", "app", false, true),
                                                   node("idle", "app", false, true)}},
                               {"links", QJsonArray{protectedLink, graphLink("player", "bus_chat")}}};
        auto layout = arrange(data, routes());
        Canvas canvas(nullptr);
        auto refresh = [&] {
            layout = arrange(data, routes());
            canvas.resize(layout.size.toSize());
            canvas.setLayoutData(layout);
        };
        connect(&canvas, &Canvas::visibilityChanged, &canvas, refresh);
        QSignalSpy changes(&canvas, &Canvas::visibilityChanged), edits(&canvas, &Canvas::edit);
        refresh();
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        auto choose = [&](const QString &id, const QString &label) {
            QStringList actions;
            QTimer timer;
            timer.setSingleShot(true);
            connect(&timer, &QTimer::timeout, &canvas, [&] {
                auto *menu = canvas.findChild<QMenu *>();
                if (!menu) return;
                QAction *pick = nullptr;
                for (auto *action : menu->actions()) {
                    actions << action->text();
                    if (action->text() == label) pick = action;
                }
                if (pick) {
                    menu->setActiveAction(pick);
                    QTest::keyClick(menu, Qt::Key_Return);
                } else menu->close();
            });
            timer.start(0);
            QTest::mouseClick(&canvas, Qt::RightButton, {}, locate(layout, id).center().toPoint());
            return actions;
        };
        QCOMPARE(choose("caller", "Ungroup participants"), (QStringList{"Rename…", "Ungroup participants"}));
        QVERIFY(!participantsGrouped());
        QVERIFY(applicationsGrouped());
        QVERIFY(locate(layout, "caller").bottom() < locate(layout, "player").top());
        QVERIFY(choose("caller", "Group participants").contains("Group participants"));
        QVERIFY(participantsGrouped());
        QVERIFY(choose("player", "Ungroup applications").join(" ").contains("Disconnect"));
        QVERIFY(!applicationsGrouped());
        QVERIFY(participantsGrouped());
        QVERIFY(choose("idle", "Group applications").contains("Hide"));
        QVERIFY(applicationsGrouped());
        QCOMPARE(changes.size(), 4);
        QVERIFY(edits.isEmpty());
        QVERIFY(hiddenNodes().isEmpty());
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
        QCOMPARE(g.nodes.value("voice_in").caption(), "Mic");
        QCOMPARE(g.nodes.value("voice_in").glyph, Glyph::Cpu);
        QCOMPARE(g.nodes.value("voice_out").caption(), "Voice Mic");
        QCOMPARE(g.nodes.value("voice_out").glyph, Glyph::Mic);
        QVERIFY(!g.allowed("headset", "bus_game"));
        QVERIFY(!g.allowed("spotify", g.slotsById[1]));
        QVERIFY(g.allowed("bus_game", g.slotsById[1]));
        QCOMPARE(g.connection("bus_game", "headset").type, Link::Send);
        QCOMPARE(g.connection("spotify", "headset").type, Link::External);
        QVERIFY(arrange({}, {}).lanes.isEmpty());
    }
    void channelSeparators_data() {
        QTest::addColumn<bool>("grouped");
        QTest::addColumn<bool>("wide");
        QTest::newRow("grouped") << true << false;
        QTest::newRow("grouped-wide") << true << true;
        QTest::newRow("individual") << false << false;
        QTest::newRow("individual-wide") << false << true;
    }
    void channelSeparators() {
        QFETCH(bool, grouped);
        QFETCH(bool, wide);
        setApplicationsGrouped(grouped);
        auto mixer = routes();
        auto caller = node("caller", "app", false, true);
        caller["participantId"] = "123";
        caller["participantManaged"] = true;
        QJsonArray nodes{node("bus_chat", "sink", true, true), node("maxwell", "sink", true, true),
                         caller, node("a", "app", false, true), node("b", "app", false, true),
                         node("alsa_input.mic", "source", false, true),
                         node("voice_in", "filter", true, false), node("voice_out", "source", false, true),
                         node("camera", "source", false, true, "video"),
                         node("viewer", "consumer", true, false, "video")};
        QJsonArray links{graphLink("caller", "bus_chat"), graphLink("a", "bus_chat"),
                         graphLink("b", "bus_chat"), graphLink("alsa_input.mic", "voice_in"),
                         graphLink("camera", "viewer")};
        // Fill the consumer column enough for the wide inspector to move both lanes.
        for (int i = 0; i < 7; ++i) {
            const auto id = QString("capture-%1").arg(i);
            nodes << node(id, "consumer", true, false);
            links << graphLink("maxwell", id);
        }
        const QJsonObject data{{"nodes", nodes}, {"links", links}};
        const int initial = mixer.config.buses.size();
        QList<QPair<double, Glyph>> original;
        for (int count : {initial, initial + 1, MatrixLayout::MaxBuses, initial}) {
            while (mixer.config.buses.size() > count)
                mixer.config.buses.removeLast();
            while (mixer.config.buses.size() < count) {
                auto bus = mixer.config.newBus();
                bus.name = QString("Channel %1").arg(bus.slot);
                mixer.config.buses << bus;
            }
            auto g = arrange(data, mixer);
            QCOMPARE(g.buses.size(), count);
            QCOMPARE(g.lanes.size(), 2);
            const auto before = g.lanes.first().first;
            if (wide) {
                g.reserveSummary();
                if (count == initial)
                    QVERIFY(g.lanes.first().first > before);
            }
            QCOMPARE(g.lanes.first().second, Glyph::Mic);
            QCOMPARE(g.lanes.last().second, Glyph::Video);
            const auto mic = g.lanes.first().first, video = g.lanes.last().first;
            if (original.isEmpty())
                original = g.lanes;
            else if (count == initial)
                QCOMPARE(g.lanes, original);
            else {
                QVERIFY(mic > original.first().first);
                QCOMPARE(video - mic, original.last().first - original.first().first);
            }
            for (const auto &card : g.cards) {
                const auto id = card.rows.first();
                if (g.nodes.value(id).video)
                    QVERIFY(card.rect.top() > video && card.rect.bottom() < g.size.height());
                else if (id == "alsa_input.mic" || id == "voice_in" || id == "voice_out")
                    QVERIFY(card.rect.top() > mic && card.rect.bottom() < video);
                else
                    QVERIFY(card.rect.bottom() < mic);
                QVERIFY(!card.rect.intersects(g.summary));
                for (const auto &other : g.cards)
                    if (&card != &other)
                        QVERIFY(!card.rect.intersects(other.rect));
            }
        }
    }

    void savedLanePositions() {
        auto mixer = routes();
        QJsonArray nodes{node("alsa_input.mic", "source", false, true),
                         node("voice_in", "filter", true, false), node("voice_out", "source", false, true),
                         node("camera", "source", false, true, "video")};
        const auto before = arrange({{"nodes", nodes}}, mixer);
        auto extra = mixer.config.newBus();
        extra.name = "Extra";
        mixer.config.buses << extra;
        const auto after = arrange({{"nodes", nodes}}, mixer);
        Canvas view(nullptr);
        view.resize(before.size.toSize());
        view.setLayoutData(before);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.zoom(1., {}); // Keep one graph unit per pixel as the graph grows.
        view.resize(view.width(), qRound(after.size.height()) + 300);
        QSignalSpy edits(&view, &Canvas::edit);
        auto at = [&](QPointF point) {
            const auto p = point.toPoint();
            QHelpEvent event(QEvent::ToolTip, p, view.mapToGlobal(p));
            QApplication::sendEvent(&view, &event);
            return QToolTip::text();
        };
        // Moving Mic one grid pitch right used to displace the next virtual
        // channel all the way past Video when the channel was added.
        const QPointF right(gridPitch, 0);
        const auto mic = locate(before, "voice_in").center();
        const auto camera = locate(before, "camera").center();
        dragCard(view, mic, mic + right, Qt::ShiftModifier);
        dragCard(view, camera, camera + right, Qt::ShiftModifier);
        QSettings settings("LocalAudio", "Nodes");
        const QString key = "Positions/Lane/processing";
        QVERIFY(settings.contains(key));
        settings.remove(key); // Migrate an older placement while adding the bus.
        view.setLayoutData(after);
        const auto added = locate(after, after.buses.last());
        QVERIFY(at(added.center()).contains("Extra"));
        QVERIFY(at(locate(after, "voice_in").center() + right).contains("voice_in"));
        QVERIFY(at(locate(after, "camera").center() + right).contains("camera"));
        view.setLayoutData(before);
        QVERIFY(at(mic + right).contains("voice_in"));
        QVERIFY(at(camera + right).contains("camera"));

        // A deliberate cross-lane drop stays put through channel and width changes.
        const QPointF custom(168, 112);
        dragCard(view, camera + right, custom, Qt::ShiftModifier);
        view.setLayoutData(after);
        QVERIFY(at(locate(after, "voice_in").center() + right).contains("voice_in"));
        QVERIFY(at(custom).contains("camera"));
        mixer.config.buses.removeLast();
        nodes << node("maxwell", "sink", true, true);
        QJsonArray links;
        for (int i = 0; i < 7; ++i) {
            const auto id = QString("capture-%1").arg(i);
            nodes << node(id, "consumer", true, false);
            links << graphLink("maxwell", id);
        }
        const auto compact = arrange({{"nodes", nodes}, {"links", links}}, mixer);
        auto wide = compact;
        wide.reserveSummary();
        QVERIFY(wide.lanes.first().first > compact.lanes.first().first);
        view.setLayoutData(compact);
        QVERIFY(at(locate(wide, "voice_in").center() + right).contains("voice_in"));
        view.resize(1200, view.height());
        QVERIFY(at(custom).contains("camera"));
        QVERIFY(at(locate(compact, "voice_in").center() + right).contains("voice_in"));

        // A playback card occupying the new channel's default spot keeps its
        // absolute position. Its neighbour makes room above both lower lanes.
        settings.setValue("Positions/Graph/@bus_aux", added.topLeft());
        view.setLayoutData(after);
        QVERIFY(at(added.center()).contains("Aux"));
        const auto displaced = added.translated(0, added.height() + gridPitch);
        QVERIFY(at(displaced.center()).contains("Extra"));
        const auto shift = displaced.bottom() + gridPitch - after.lanes.first().first;
        QVERIFY(shift > 0);
        QVERIFY(at(locate(after, "voice_in").center() + right + QPointF(0, shift)).contains("voice_in"));
        QVERIFY(at(custom).contains("camera"));
        QCOMPARE(settings.value("Positions/Graph/@bus_aux").toPointF(), added.topLeft());
        QVERIFY(edits.isEmpty());
        view.resetLayout();
        QVERIFY(!settings.contains(key));
        QToolTip::hideText();
    }

    void easyEffectsBeforeVoiceMic() {
        QJsonArray nodes{node("voice_in", "filter", true, false), node("voice_out", "source", false, true),
                         node("ee_sie_pitch", "filter", true, true),
                         node("ee_sie_output_level", "filter", true, true), node("call", "consumer", true, false)};
        QJsonArray links{graphLink("voice_out", "call"), graphLink("ee_sie_pitch", "ee_sie_output_level")};
        auto layout = [&] { return arrange({{"nodes", nodes}, {"links", links}}, routes()); };
        const Cable direct{"voice_in", "voice_out", Link::Internal};
        QVERIFY(layout().cables.contains(direct));
        links.append(QJsonObject{{"source", "voice_in"}, {"target", "ee_sie_pitch"}, {"readOnly", true}});
        links.append(QJsonObject{{"source", "ee_sie_output_level"}, {"target", "voice_out"}, {"readOnly", true}});
        const auto g = layout();
        QVERIFY(!g.cables.contains(direct));
        QVERIFY(g.cables.contains({"ee_sie_output_level", "voice_out", Link::Internal}));
        QVERIFY(locate(g, "voice_in").right() < locate(g, "ee_sie_pitch").left());
        QVERIFY(locate(g, "ee_sie_output_level").right() < locate(g, "voice_out").left());
        QVERIFY(locate(g, "voice_out").right() < locate(g, "call").left());
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto tip = [&] {
            view.search("Voice Mic");
            view.nextMatch();
            const auto pos = view.rect().center();
            QHelpEvent event(QEvent::ToolTip, pos, view.mapToGlobal(pos));
            QApplication::sendEvent(&view, &event);
            return QToolTip::text();
        };
        QVERIFY(tip().contains("EasyEffects Output level"));
        links.removeLast();
        QVERIFY(layout().cables.contains(direct));
        view.setLayoutData(layout());
        QVERIFY(tip().contains("Mic processing"));
        QVERIFY(QToolTip::text().contains("read-only"));
        QToolTip::hideText();
    }

    void hardwareMicUsesSystemName() {
        auto mic = node("mic", "source", false, true);
        mic["node"] = "alsa_input.usb-Audeze_LLC_Audeze_Maxwell_XBOX_Dongle-00.mono-fallback";
        for (const auto *name : {"Maxwell 2 Mic", "Desk microphone"}) {
            mic["name"] = name;
            const auto g = arrange({{"nodes", QJsonArray{mic, node("voice_in", "filter", true, false)}}}, {});
            QCOMPARE(g.nodes.value("mic").caption(), QString::fromUtf8(name));
            QVERIFY(g.allowed("mic", "voice_in"));
        }
    }
    void headersFollowCards() {
        auto g = arrange(graph(), routes());
        g.reserveSummary();
        for (auto &card : g.cards) {
            if (card.combined)
                card.rect.moveLeft(card.rows.contains("bus_aux") ? 441 : 434);
            if (g.slotsById.contains(card.rows.first()))
                card.rect.moveLeft(1596);
            if (card.rows.contains("capture"))
                card.rect.moveLeft(1950);
            if (card.column == 0)
                card.rect.moveLeft(21);
            if (card.rows.contains("voice_out"))
                QCOMPARE(card.column, -1);
        }
        g.alignHeaders();
        QCOMPARE(g.headers.at(0).left(), 21.);
        QCOMPARE(g.headers.at(1).left(), 434.);
        QCOMPARE(g.headers.at(2).left(), 1596.);
        QCOMPARE(g.headers.at(3).left(), 1950.);
        QCOMPARE(g.summary.left(), g.headers.at(3).left());
        for (auto &card : g.cards)
            if (card.rows.contains("capture"))
                card.rect.moveLeft(1596);
        g.alignHeaders();
        QVERIFY(!g.headers.at(2).intersects(g.headers.at(3)));
        g.cards.removeIf([](const Card &c) { return c.column == 3; });
        g.alignHeaders();
        QCOMPARE(g.headers.at(3).left(), g.headers.at(2).right() + 3 * gridPitch);
        QCOMPARE(g.headers.at(3).top(), g.headers.at(2).top());
        QCOMPARE(g.summary.left(), g.headers.at(3).left());
    }

    void dragColumnHeading() {
        auto data = graph();
        QJsonArray nodes;
        for (auto item : data["nodes"].toArray()) {
            const auto id = item.toObject()["id"].toString();
            if (id != "radio" && id != "monitor" && id != "capture")
                nodes << item;
        }
        data["nodes"] = nodes;
        const auto g = arrange(data, routes());
        Canvas view(nullptr);
        view.resize(g.size.toSize().width(), 900);
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.cancel();
        view.zoom(1., {});
        QSignalSpy edits(&view, &Canvas::edit);
        QSettings settings("LocalAudio", "Nodes");
        const auto output = g.headers.at(2).topLeft() + QPointF(20, 17);
        const QPointF shift(742, 0);
        view.resize(3200, 1000);
        dragCard(view, output, output + shift + QPointF(0, 31));
        auto checkSlots = [&](QPointF delta) {
            for (int i = 0; i < 3; ++i)
                QCOMPARE(settings.value(QString("Positions/Graph/@slot%1").arg(i)).toPointF(),
                         locate(g, g.slotsById[i]).topLeft() + delta);
        };
        checkSlots(shift);
        QVERIFY(!settings.contains("Positions/Graph/@bus_game"));
        const auto bus = g.headers.at(1).topLeft() + QPointF(70, 17);
        dragCard(view, bus, bus + QPointF(112, 0));
        QCOMPARE(settings.value("Positions/Graph/@bus_game").toPointF().x(), 434.);
        QVERIFY(!settings.contains("Positions/Graph/@bus_game-apps"));
        QVERIFY(!settings.contains("Positions/Graph/voice"));
        // Rebuild across the compact breakpoint, then hit the restored title
        // at the graph's current zoom and pan offset.
        view.resize(1100, 800);
        view.resize(3200, 1000);
        view.setLayoutData(g);
        view.zoom(1.34, {});
        const QPoint pan(28, 49);
        QTest::mousePress(&view, Qt::MiddleButton, {}, QPoint(60, 20));
        QTest::mouseMove(&view, QPoint(60, 20) + pan);
        QTest::mouseRelease(&view, Qt::MiddleButton, {}, QPoint(60, 20) + pan);
        const auto moved = ((output + shift) * 1.34).toPoint() + pan;
        QTest::mouseMove(&view, moved);
        QCOMPARE(view.cursor().shape(), Qt::SizeHorCursor);
        const auto out = qEnvironmentVariable("NODES_SCREENSHOTS");
        if (!out.isEmpty())
            QVERIFY(view.grab().save(out + "/nodes-columns.png"));
        QTest::mousePress(&view, Qt::LeftButton, {}, moved);
        QTest::mouseMove(&view, moved - QPoint(134, 0));
        QTest::keyClick(&view, Qt::Key_Escape);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, moved - QPoint(134, 0));
        checkSlots(shift);
        dragCard(view, moved, moved - QPoint(134, 0), Qt::ShiftModifier);
        checkSlots(shift - QPointF(100, 0));
        QVERIFY(edits.isEmpty());
    }

    void stackedColumnHeadings() {
        const auto g = arrange({}, routes());
        Canvas view(nullptr);
        view.resize(g.size.toSize().width(), 900);
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.cancel();
        view.zoom(1., {});
        QSettings settings("LocalAudio", "Nodes");
        const auto old = g.headers.at(2).topLeft();
        // A card can use a former heading position after its column has moved.
        settings.setValue("Positions/Graph/@slot0", old);
        for (int i = 1; i <= 2; ++i)
            settings.setValue(QString("Positions/Graph/@slot%1").arg(i), QPointF(1176, 70 * i));
        view.setLayoutData(g);
        const auto center = (old + QPointF(126, 28)).toPoint();
        QHelpEvent help(QEvent::ToolTip, center, view.mapToGlobal(center));
        QApplication::sendEvent(&view, &help);
        QVERIFY(QToolTip::text().contains("Maxwell"));
        QToolTip::hideText();
        // Placing Outputs below the buses must leave both handles on screen
        // without requiring the user to refit the graph.
        const auto x = g.headers.at(1).left();
        for (int i = 0; i < 3; ++i)
            settings.setValue(QString("Positions/Graph/@slot%1").arg(i), QPointF(x, 500 + 70 * i));
        view.setLayoutData(g);
        const auto upper = g.headers.at(1).topLeft() + QPointF(20, 17);
        dragCard(view, upper, upper + QPointF(21, 0));
        QCOMPARE(settings.value("Positions/Graph/@slot0").toPointF(), QPointF(x + 21, 500));
        QVERIFY(!settings.contains("Positions/Graph/@bus_game"));
    }

    void combinedCards() {
        const auto m = routes();
        auto data = graph();
        auto nodes = data["nodes"].toArray();
        auto links = data["links"].toArray();
        nodes << node("unassigned", "app", false, true);
        for (int i = 0; i < 10; ++i) {
            auto id = QString("recorder-%1").arg(i);
            nodes << node(id, "consumer", true, false);
            links << graphLink(i == 0 ? "bus_game" : i < 6 ? "maxwell" : "bus_stream", id);
        }
        data["nodes"] = nodes;
        data["links"] = links;
        auto g = arrange(data, m);
        QCOMPARE(g.headers.size(), 4);
        QVERIFY(!locate(g, "unassigned").isEmpty());
        QVERIFY(g.allowed("bus_game", "recorder-0"));
        QCOMPARE(g.connection("bus_game", "recorder-0").type, Link::External);
        QCOMPARE(g.nodes[g.slotsById[1]].online, false);
        g.reserveSummary();
        int buses = 0;
        QSet<QString> sends;
        for (const auto &card : std::as_const(g.cards)) {
            QVERIFY(!card.rect.intersects(g.summary));
            for (const auto &other : std::as_const(g.cards))
                if (card.key != other.key)
                    QVERIFY(!card.rect.intersects(other.rect));
            if (!card.combined)
                continue;
            ++buses;
            const auto bus = g.nodes[card.rows.first()].bus;
            QCOMPARE(card.rows.size(), 4);
            for (int slot = 0; slot < 3; ++slot) {
                const auto id = card.rows[slot + 1];
                QCOMPARE(id, g.sendId(bus, slot));
                QVERIFY(!card.row(0).intersects(card.row(slot + 1)));
                QCOMPARE(card.row(0).right(), card.row(slot + 1).left());
                sends.insert(id);
            }
        }
        QCOMPARE(buses, 4);
        QCOMPARE(sends.size(), 12);
        QVERIFY(g.lanes.first().first > locate(g, "recorder-0").bottom());
    }

    void individualSendLevels() {
        auto bank = eq::shared();
        QVERIFY(bank);
        auto &game = bank->route[0];
        auto &stream = bank->route[2];
        auto &chat = bank->route[3];
        SendMeter a, b, c;
        // Cross both the ring boundary and the unsigned head rollover.
        game.head = std::numeric_limits<unsigned>::max() - 9;
        QVERIFY(!a.sample(game, 0));
        QVERIFY(!b.sample(stream, 0));
        QVERIFY(!c.sample(chat, 0));
        processSend(0, 0, -.5f);
        processSend(2, .125f, -.01f, eq::Size + 2);
        processSend(3, .1f, .25f);
        QCOMPARE(a.sample(game, 25).value_or(0), 20.f * std::log10(.5f));
        QCOMPARE(b.sample(stream, 25).value_or(0), 20.f * std::log10(.125f));
        QCOMPARE(c.sample(chat, 25).value_or(0), 20.f * std::log10(.25f));
        for (int ms = 50; ms <= 750; ms += 25) {
            processSend(0, 0, 0);
            processSend(3, .5f, .125f);
            const auto silent = a.sample(game, ms);
            const auto playing = c.sample(chat, ms);
            QVERIFY(silent && playing);
            if (ms == 750) {
                QCOMPARE(meterBars(*silent), 0);
                QVERIFY(meterBars(*playing) > 0);
            }
            if (ms > 525)
                QVERIFY(!b.sample(stream, ms));
            else
                QVERIFY(b.sample(stream, ms));
        }
        processSend(2, .125f, .0625f);
        QCOMPARE(b.sample(stream, 775).value_or(0), 20.f * std::log10(.125f));
        // A second consumer does not consume, clear or expose old frames.
        SendMeter fresh;
        const auto head = game.head;
        QVERIFY(!fresh.sample(game, 800));
        QCOMPARE(game.head, head);
        processSend(0, 0, .5f);
        QCOMPARE(fresh.sample(game, 816), a.sample(game, 816));
        QVERIFY(!a.sample(chat, 830));
        QVERIFY(!fresh.sample(game, 1400));
    }

    void pinnedSelection() {
        auto m = routes();
        auto data = graph();
        const auto g = arrange(data, m);
        View view(nullptr);
        view.resize(1420, 850);
        auto *canvas = view.findChild<Canvas *>();
        canvas->setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *summary = view.findChild<Summary *>();
        auto *disconnect = button(view, "Disconnect");
        auto *pin = button(view, "Pin Game");
        QVERIFY(pin && disconnect && summary);
        QList<Cable> removed;
        connect(canvas, &Canvas::edit, &view, [&](Cable next, Cable old) {
            QVERIFY(next.source.isEmpty());
            removed << old;
            m.enabled[old.bus][old.slot] = false;
            canvas->setLayoutData(arrange(data, m));
        });
        auto select = [&](QString id) {
            QTest::mouseClick(canvas, Qt::LeftButton, {}, locate(g, id).center().toPoint());
        };
        select("bus_game");
        QTest::keyClick(canvas, Qt::Key_Delete);
        QTest::keyClick(canvas, Qt::Key_Backspace);
        canvas->disconnectSelection();
        QVERIFY(removed.isEmpty());
        QVERIFY(!disconnect->isEnabled());
        QTest::mouseClick(pin, Qt::LeftButton);
        QVERIFY(pin->isChecked());
        select(g.sendId(1, 0));
        QVERIFY(removed.isEmpty());
        QVERIFY(disconnect->isEnabled());
        QCOMPARE(summary->accessibleName(), "Game, 2 active sends");
        auto target = [&] {
            for (auto *w : view.findChildren<QWidget *>())
                if (w->accessibleName().simplified() == "Chat → A0 Maxwell")
                    return true;
            return false;
        };
        QVERIFY(target());
        for (int width : {1200, 1340, 1672, 1420}) {
            view.resize(width, 850);
            QApplication::processEvents();
            QCOMPARE(summary->width() == width, width == 1200);
            QCOMPARE(summary->accessibleName(), "Game, 2 active sends");
            QVERIFY(pin->isChecked() && target());
        }
        QTest::mouseClick(disconnect, Qt::LeftButton);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(removed.first(), g.connection("bus_chat", "maxwell"));
        QVERIFY(m.enabled[0][0] && m.enabled[0][2] && !m.enabled[1][0]);
        QVERIFY(!disconnect->isEnabled());
        auto *stream = button(view, "Select Game → A2 Stream");
        QVERIFY(stream);
        QTest::mouseClick(stream, Qt::LeftButton);
        QVERIFY(disconnect->isEnabled());
        QTest::keyClick(canvas, Qt::Key_Delete);
        QCOMPARE(removed.size(), 2);
        QCOMPARE(summary->accessibleName(), "Game, 1 active send");
        QVERIFY(m.enabled[0][0] && !m.enabled[0][2]);
        QVERIFY(!stream->isVisible());
        m.enabled[0][2] = true; // Mixer restores this route.
        canvas->setLayoutData(arrange(data, m));
        QVERIFY(stream->isVisible());
        QCOMPARE(summary->accessibleName(), "Game, 2 active sends");
        select("bus_chat");
        QTest::mouseClick(pin, Qt::LeftButton);
        QCOMPARE(summary->accessibleName(), "Chat, 0 active sends");
        select(g.sendId(0, 0));
        QVERIFY(disconnect->isEnabled());
        m.devices[0] = "replacement";
        m.labels[0] = "A very long replacement device name with spaces";
        auto nodes = data["nodes"].toArray();
        nodes << node("replacement", "sink", true, true);
        data["nodes"] = nodes;
        canvas->setLayoutData(arrange(data, m));
        QVERIFY(!disconnect->isEnabled());
        QTest::keyClick(canvas, Qt::Key_Delete);
        QCOMPARE(removed.size(), 2);
        QVERIFY(m.enabled[0][0]);
        canvas->setLayoutData(arrange({}, m));
        QVERIFY(!view.grab().isNull());
        canvas->setLayoutData(g);
        QVERIFY(!disconnect->isEnabled());
    }

    void meterVisibility() {
        auto bank = eq::shared();
        QVERIFY(bank);
        auto resetRequests = [&] {
            for (auto &r : bank->route)
                r.lease = 0;
        };
        auto requested = [&] {
            QList<int> active;
            for (int i = 0; i < 13; ++i)
                if (bank->route[i].lease)
                    active << i;
            return active;
        };
        AudioSession session;
        Canvas view(&session);
        const auto g = arrange(graph(), routes());
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        resetRequests();
        emit session.metersUpdated(false);
        QVERIFY(requested().isEmpty());
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        for (auto level : {MeterPerformance::High, MeterPerformance::VeryHigh}) {
            session.setMeterPerformance({level});
            resetRequests();
            emit session.metersUpdated(false);
            QCOMPARE(requested(), (QList<int>{0, 2}));
        }
        auto *pin = button(view, "Pin Game");
        QVERIFY(pin);
        QTest::mouseClick(pin, Qt::LeftButton);
        QTest::mouseClick(&view, Qt::LeftButton, {}, locate(g, "bus_chat").center().toPoint());
        resetRequests();
        emit session.metersUpdated(false);
        QCOMPARE(requested(), (QList<int>{0, 2}));
        // Simulate Chat feeding Maxwell while the two pinned Game sends differ.
        auto *game = button(view, "Select Game → A0 Maxwell");
        auto *stream = button(view, "Select Game → A2 Stream");
        QVERIFY(game && stream);
        auto &output = const_cast<AudioSession::Endpoint &>(session.endpoint(5));
        output.peaks.level = {-3, -4};
        processSend(0, 0, 0);
        processSend(2, .25f, .1f);
        emit session.metersUpdated(false);
        QCOMPARE(game->accessibleDescription(), "Silent");
        QCOMPARE(stream->accessibleDescription(), "Signal present");
        QTest::mouseClick(pin, Qt::LeftButton);
        resetRequests();
        emit session.metersUpdated(false);
        QCOMPARE(requested(), QList<int>{3});
        auto *chat = button(view, "Select Chat → A0 Maxwell");
        QVERIFY(chat);
        QCOMPARE(chat->accessibleDescription(), "Waiting for samples");
        processSend(3, .6f, 0);
        emit session.metersUpdated(false);
        QCOMPARE(chat->accessibleDescription(), "Signal present");
        QTest::mouseClick(&view, Qt::LeftButton, {}, locate(g, "bus_media").center().toPoint());
        resetRequests();
        emit session.metersUpdated(false);
        QCOMPARE(requested(), (QList<int>{6, 8})); // A1 enabled, but offline.
        auto *speakers = button(view, "Select Media → A1 Speakers");
        QVERIFY(speakers);
        QCOMPARE(speakers->accessibleDescription(), "Offline");
        view.showMinimized();
        resetRequests();
        emit session.metersUpdated(false);
        QVERIFY(requested().isEmpty());
        view.showNormal();
        view.hide();
        // An EQ editor's active lease must survive the transition.
        bank->route[6].lease = 700;
        emit session.metersUpdated(false);
        QCOMPARE(requested(), QList<int>{6});
        QCOMPARE(bank->route[6].lease, 700u);
    }
    void switchesAndPositions() {
        auto m = routes();
        auto g = arrange(graph(), m);
        Canvas canvas(nullptr);
        canvas.resize(g.size.toSize());
        canvas.setLayoutData(g);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QList<QPair<Cable, Cable>> edits;
        connect(&canvas, &Canvas::edit, &canvas,
                [&](Cable next, Cable old) { edits.append({next, old}); });
        for (int bus = 0; bus < 4; ++bus) {
            for (int slot = 0; slot < 3; ++slot) {
                const auto id = g.sendId(bus, slot);
                const auto rect = locate(g, id);
                const auto edge = g.connection(id, g.slotsById[slot]);
                for (int action = 0; action < 2; ++action) {
                    const auto count = edits.size();
                    QTest::mouseClick(&canvas, Qt::LeftButton, {}, rect.center().toPoint());
                    QCOMPARE(edits.size(), count);
                    QTest::mouseClick(&canvas, Qt::LeftButton, {},
                                      Card::switchRect(rect).center().toPoint());
                    QCOMPARE(edits.size(), count + 1);
                    bool &enabled = m.enabled[bus][slot];
                    QCOMPARE(edits.last().first, enabled ? Cable{} : edge);
                    QCOMPARE(edits.last().second, enabled ? edge : Cable{});
                    enabled = !enabled;
                    canvas.setLayoutData(arrange(graph(), m));
                }
            }
        }
        const auto send = locate(g, g.sendId(0, 0));
        const auto toggle = Card::switchRect(send).center();
        for (double scale : {.66, 1., 1.6}) {
            canvas.fit();
            canvas.zoom(scale, {});
            auto count = edits.size();
            QTest::mouseClick(&canvas, Qt::LeftButton, {}, (send.center() * scale).toPoint());
            QCOMPARE(edits.size(), count);
            QTest::mouseClick(&canvas, Qt::LeftButton, {}, (toggle * scale).toPoint());
            QCOMPARE(edits.size(), count + 1);
            QCOMPARE(edits.last().second, g.connection("bus_game", "maxwell"));
        }
        canvas.fit();
        QSettings settings("LocalAudio", "Nodes");
        settings.setValue("Positions/@bus_game", QPointF(25, 0));
        settings.setValue("Positions/@bus_game-sends", QPointF(0, 200));
        settings.setValue("Positions/@bus_chat", QPointF(0, 95)); // Would overlap Game.
        canvas.setLayoutData(g);
        const auto count = edits.size();
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, toggle.toPoint() + QPoint(25, 0));
        QCOMPARE(edits.size(), count + 1);
        auto drag = [&](QPointF a, QPointF b) {
            QTest::mousePress(&canvas, Qt::LeftButton, {}, a.toPoint());
            QTest::mouseMove(&canvas, b.toPoint());
            QTest::mouseRelease(&canvas, Qt::LeftButton, {}, b.toPoint());
        };
        const auto center = locate(g, "bus_game").center();
        dragCard(canvas, center + QPointF(25, 0), center + QPointF(48, 0), Qt::ShiftModifier);
        QCOMPARE(edits.size(), count + 1);
        QCOMPARE(settings.value("Positions/@bus_game").toPointF(), QPointF(48, 0));
        canvas.setLayoutData(g);
        drag({send.right() + 48, send.center().y()}, locate(g, g.slotsById[1]).center());
        QCOMPARE(edits.last().first, g.connection("bus_game", g.slotsById[1]));
        auto bus = locate(g, "bus_game");
        drag({bus.right() + 48, bus.center().y()}, locate(g, "capture").center());
        QCOMPARE(edits.last().first, g.connection("bus_game", "capture"));
        canvas.resetLayout();
        QVERIFY(!settings.contains("Positions/@bus_game"));
        QCOMPARE(edits.size(), count + 3);
        QTest::mouseClick(&canvas, Qt::LeftButton, {}, toggle.toPoint());
        QCOMPARE(edits.size(), count + 4);
    }

    void micEffects() {
        auto data = graph();
        auto nodes = data["nodes"].toArray();
        auto effect = node("fx1", "source", true, true);
        effect["node"] = "easyeffects_source";
        effect["name"] = "Easy Effects Source";
        effect["key"] = "virtual/mic";
        nodes.append(effect);
        auto links = data["links"].toArray();
        links.removeLast(); // Replace the direct Voice Mic to Discord patch.
        const auto unpatched = arrange({{"nodes", nodes}, {"links", links}}, routes());
        QVERIFY(locate(unpatched, "fx1").left() > locate(unpatched, "voice_out").right());
        for (const auto &cable : unpatched.cables)
            QVERIFY(cable.target != "fx1" && cable.source != "fx1");
        links << graphLink("voice_out", "fx1") << graphLink("fx1", "mic");
        auto g = arrange({{"nodes", nodes}, {"links", links}}, routes());
        const auto fx = locate(g, "fx1");
        const auto voice = locate(g, "voice_out");
        const auto discord = locate(g, "mic");
        QVERIFY(voice.right() < fx.left() && fx.right() < discord.left());
        QCOMPARE(fx.center().y(), voice.center().y());
        QCOMPARE(fx.center().y(), discord.center().y());
        QCOMPARE(g.nodes["fx1"].glyph, Glyph::Effect);
        QVERIFY(!g.allowed("fx1", "voice_in"));
        QVERIFY(g.allowed("voice_out", "fx1"));
        QVERIFY(g.allowed("fx1", "mic"));
        auto cardKey = [](const Layout &layout, const QString &id) {
            for (const auto &card : layout.cards)
                if (card.rows.contains(id))
                    return card.key;
            return QString();
        };
        const auto key = cardKey(g, "fx1");
        QVERIFY(!key.isEmpty());
        QVERIFY(key != cardKey(g, "alsa_input.mic"));
        QVERIFY(cardKey(g, "usb") != cardKey(g, "alsa_input.mic"));
        QSettings settings("LocalAudio", "Nodes");
        const QPointF oldOffset(-8, -2);
        settings.setValue("Positions/microphones", oldOffset);
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy edits(&view, &Canvas::edit);
        QSignalSpy hint(&view, &Canvas::hintChanged);
        const auto out = qEnvironmentVariable("NODES_SCREENSHOTS");
        if (!out.isEmpty()) {
            MixerTheme::select(3);
            QVERIFY(view.grab().save(out + "/nodes-effects.png"));
            const int top = qRound(g.lanes.first().first);
            const int bottom = qRound(g.lanes.last().first);
            QVERIFY(
                view.grab(QRect(0, top, view.width(), bottom - top)).save(out + "/nodes-mic-lane.png"));
            MixerTheme::select(0);
        }
        auto clickInput = [&](QRectF r) {
            QTest::mouseClick(&view, Qt::LeftButton, {}, QPointF(r.left(), r.center().y()).toPoint());
            return hint.last().first().toString().simplified();
        };
        QCOMPARE(clickInput(discord), "Easy Effects Source → Discord mic");
        const QPointF delta(7, 60);
        dragCard(view, fx.center(), fx.center() + delta, Qt::ShiftModifier);
        QCOMPARE(settings.value("Positions/" + key).toPointF(), delta);
        QCOMPARE(settings.value("Positions/microphones").toPointF(), oldOffset);
        // The PipeWire ID changes when EasyEffects restarts.
        nodes.removeLast();
        effect["id"] = "fx2";
        nodes.append(effect);
        links.removeLast();
        links.removeLast();
        links << graphLink("voice_out", "fx2") << graphLink("fx2", "mic");
        const auto refreshed = arrange({{"nodes", nodes}, {"links", links}}, routes());
        QCOMPARE(cardKey(refreshed, "fx2"), key);
        view.setLayoutData(refreshed);
        QCOMPARE(clickInput(fx.translated(delta)), "Voice Mic → Easy Effects Source");
        const auto webcam = locate(g, "usb").translated(oldOffset);
        dragCard(view, webcam.center(), webcam.center() + QPointF(16, 0), Qt::ShiftModifier);
        QCOMPARE(settings.value("Positions/" + cardKey(g, "usb")).toPointF(),
                 oldOffset + QPointF(16, 0));
        QVERIFY(!settings.contains("Positions/" + cardKey(g, "alsa_input.mic")));
        QCOMPARE(clickInput(fx.translated(delta)), "Voice Mic → Easy Effects Source");
        view.resetLayout();
        QCOMPARE(clickInput(fx), "Voice Mic → Easy Effects Source");
        QVERIFY(edits.isEmpty());
    }

    void filterChain() {
        auto data = graph();
        auto nodes = data["nodes"].toArray();
        auto links = data["links"].toArray();
        links.removeLast(); // Voice Mic now enters the first EasyEffects stage.
        const QStringList chain{"ee_sie_reverb", "ee_sie_level_meter", "ee_sie_harmonizer",
                                "ee_sie_spectrum", "ee_sie_output_level"};
        for (const auto &id : chain + QStringList{"ee_soe_spectrum", "ee_soe_output_level"})
            nodes << node(id, "filter", true, true);
        nodes << node("ee_test_signals", "filter", false, true)
              << node("easyeffects_source", "source", true, true);
        links << graphLink("voice_out", chain.first()) << graphLink(chain.last(), "mic")
              << graphLink(chain.last(), "maxwell");
        for (int i = chain.size() - 1; i > 0; --i)
            links << graphLink(chain[i - 1], chain[i]);
        data["nodes"] = nodes;
        data["links"] = links;
        const auto g = arrange(data, routes());
        Card input, output;
        for (const auto &card : g.cards) {
            if (card.rack == Rack::Input)
                input = card;
            if (card.rack == Rack::Output)
                output = card;
        }
        QCOMPARE(input.rows, chain);
        QCOMPARE(output.rows.size(), 2);
        QVERIFY(output.rows.contains("ee_soe_output_level"));
        QVERIFY(output.rect.bottom() < g.lanes.first().first);
        QVERIFY(input.rect.top() > g.lanes.first().first);
        QVERIFY(input.rect.bottom() < g.lanes.last().first);
        QVERIFY(locate(g, "easyeffects_source").top() > input.rect.bottom());
        QCOMPARE(g.nodes[chain[1]].name, "Level meter");
        QCOMPARE(locate(g, "voice_out").center().y(), input.row(0).center().y());
        const auto last = input.row(chain.size() - 1);
        const auto recorder = locate(g, "mic");
        QCOMPARE(recorder.center().y(), last.center().y());
        QVERIFY(last.right() < recorder.left());
        Canvas canvas(nullptr);
        canvas.resize(g.size.toSize());
        canvas.setLayoutData(g);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QSignalSpy hints(&canvas, &Canvas::hintChanged);
        QList<Cable> removed;
        connect(&canvas, &Canvas::edit, &canvas, [&](Cable, Cable old) { removed << old; });
        for (int i = 1; i < chain.size(); ++i) {
            const auto point = (Card::stage(input.row(i - 1)) + Card::stage(input.row(i))) / 2;
            QTest::mouseClick(&canvas, Qt::LeftButton, {}, point.toPoint());
            QCOMPARE(hints.last().first().toString(), g.describe({chain[i - 1], chain[i]}));
        }
        QVERIFY(removed.isEmpty());
        QTest::keyClick(&canvas, Qt::Key_Delete);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(removed.first(), g.connection(chain[3], chain[4]));
        // The headphone return has its own visible run beyond the right edge.
        QTest::mouseClick(&canvas, Qt::LeftButton, {},
                          QPointF(input.rect.right() + 3 * gridUnit, input.rect.center().y()).toPoint());
        QCOMPARE(hints.last().first().toString(), g.describe({chain.last(), "maxwell"}));
        // The short recorder should line up with the last port, even though
        // the bottom of the tall rack is only one grid step away.
        QSettings settings("LocalAudio", "Nodes");
        dragCard(canvas, recorder.center(), recorder.center() + QPointF(-26, 2));
        QCOMPARE(settings.value("Positions/recorders").toPointF(), QPointF(-2 * gridPitch, 0));
        canvas.resetLayout();
        dragCard(canvas, input.heading().center(), input.heading().center() + QPointF(15, 0));
        QCOMPARE(settings.value("Positions/" + input.key).toPointF(), QPointF(gridPitch, 0));
        QCOMPARE(removed.size(), 1);
        // A change in the order must move the arrows with the real links.
        links.removeLast();
        links.removeLast();
        links.removeLast();
        links << graphLink(chain[0], chain[2]) << graphLink(chain[2], chain[1])
              << graphLink(chain[1], chain[3]);
        data["links"] = links;
        const auto reordered = arrange(data, routes());
        QVERIFY(locate(reordered, chain[2]).top() < locate(reordered, chain[1]).top());
    }

    void gridGeometry() {
        for (auto g : {sample(), arrange(graph(), routes())}) {
            g.reserveSummary();
            for (const auto &card : std::as_const(g.cards)) {
                for (double n : {card.rect.left(), card.rect.right(), card.rect.top(),
                                 card.rect.bottom(), card.rect.center().x(), card.rect.center().y()})
                    QCOMPARE(std::remainder(n, double(gridUnit)), 0.);
                for (int i = 0; i < card.rows.size(); ++i)
                    QCOMPARE(std::remainder(card.row(i).center().y(), double(gridUnit)), 0.);
            }
        }
    }

    void socketAlignment() {
        // A saved fractional offset and a 63-unit gap between Voice Mic and
        // Reverb. The processor is close enough to compete for edge snapping.
        Layout g;
        g.size = {1428, 620};
        const double error = 1.28125;
        const QRectF voice(252.25, 189 + error, 224, 42);
        const Card rack{"fx",
                        {539.25, 154, 238, rackHeader + 2 * rackRow},
                        {"reverb", "harmonizer"},
                        false,
                        Rack::Input};
        g.cards = {{"processing", {28.25, 189 + error, 196, 42}, {"processing"}},
                   {"voice", voice, {"voice"}},
                   rack};
        for (const auto &card : std::as_const(g.cards))
            for (const auto &id : card.rows) {
                Node n;
                n.id = n.key = n.name = id;
                n.output = id != "processing";
                n.input = card.rack != Rack::None;
                n.rack = card.rack;
                g.nodes.insert(id, n);
            }
        const Cable link{"voice", "reverb"};
        g.cables = {{"processing", "voice", Link::Internal}, {"reverb", "harmonizer"}, link};
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy edits(&view, &Canvas::edit);
        QSettings settings("LocalAudio", "Nodes");
        auto offset = [&](const QString &key) { return settings.value("Positions/" + key).toPointF(); };
        for (const auto scale : {.65, 1., 1.35}) {
            for (bool moveInput : {true, false}) {
                view.resetLayout();
                view.zoom(scale, {});
                auto press = (moveInput ? rack.heading().center() : voice.center()) * scale;
                const int direction = moveInput ? 1 : -1;
                QTest::mousePress(&view, Qt::LeftButton, {}, press.toPoint());
                QTest::mouseMove(&view, press.toPoint() + QPoint(0, direction * 20));
                QTest::mouseMove(&view, press.toPoint() + QPoint(0, direction * 5));
                QTest::mouseRelease(&view, Qt::LeftButton, {},
                                    press.toPoint() + QPoint(0, direction * 5));
                QCOMPARE(offset(moveInput ? "fx" : "voice"), QPointF(0, direction * error));
                QCOMPARE(offset(moveInput ? "voice" : "fx"), QPointF());
            }
        }
        view.resetLayout();
        const auto handle = rack.heading().center();
        QTest::mouseClick(&view, Qt::LeftButton, {}, handle.toPoint());
        QCOMPARE(offset("fx"), QPointF());
        dragCard(view, handle, handle + QPointF(0, 1));
        QCOMPARE(offset("fx"), QPointF(0, error));
        view.resetLayout();
        dragCard(view, handle, handle + QPointF(0, 6), Qt::ShiftModifier);
        QCOMPARE(offset("fx"), QPointF(0, 6));
        view.resetLayout();
        auto chooseAlign = [&](QPointF point) {
            bool found = false;
            QTimer timer;
            timer.setSingleShot(true);
            connect(&timer, &QTimer::timeout, &view, [&] {
                auto *menu = view.findChild<QMenu *>();
                if (!menu)
                    return;
                for (auto *action : menu->actions())
                    if (action->text() == "Align input to output") {
                        found = true;
                        menu->setActiveAction(action);
                        QTest::keyClick(menu, Qt::Key_Return);
                        return;
                    }
                menu->close();
            });
            timer.start(0);
            QTest::mouseClick(&view, Qt::RightButton, {}, point.toPoint());
            return found;
        };
        const QPointF input(rack.rect.left(), rack.row(0).center().y());
        QVERIFY(chooseAlign(input));
        QCOMPARE(offset("fx"), QPointF(0, error));
        view.setLayoutData(g);
        QVERIFY(!chooseAlign(input + QPointF(0, error))); // Already straight after reload.
        view.resetLayout();
        QVERIFY(chooseAlign(input - QPointF(30, 0)));
        QCOMPARE(offset("fx"), QPointF(0, error));
        view.resetLayout();
        g.cables.removeLast();
        view.setLayoutData(g);
        dragCard(view, handle, handle + QPointF(0, 5));
        QCOMPARE(offset("fx"), QPointF(0, error)); // Facing sockets before connecting.
        QVERIFY(edits.isEmpty());
    }

    void dropCaptureBesideStream() {
        // Two extra outputs put Stream near the bottom edge of the wide
        // route summary. A user can move it higher than its automatic position.
        auto data = graph();
        auto links = data["links"].toArray();
        for (auto link = links.begin(); link != links.end(); ++link)
            if (link->toObject() == graphLink("radio", "capture"))
                *link = graphLink("bus_stream", "capture");
        data["links"] = links;
        const auto g = arrange(data, routes());
        auto wide = g;
        wide.reserveSummary();
        auto stream = locate(g, "bus_stream");
        stream.moveCenter({stream.center().x(), wide.summary.bottom()});
        auto capture = locate(g, "capture");
        const auto initial = capture.topLeft();
        capture.moveLeft(stream.right() + 2 * gridPitch);
        capture.moveTop(stream.center().y() - capture.height() / 2);
        QVERIFY(capture.intersects(wide.summary));

        QSettings settings("LocalAudio", "Nodes");
        settings.setValue("Positions/@slot2", stream.topLeft() - locate(g, "bus_stream").topLeft());
        const QString key = "Positions/@slot2-capture";
        Canvas view(nullptr);
        view.resize(wide.size.toSize().width(), qRound(wide.size.height()) + 100);
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.cancel();
        auto *summary = view.findChild<Summary *>();
        QVERIFY(summary && summary->isHidden());
        QSignalSpy edits(&view, &Canvas::edit);
        const auto from = locate(wide, "capture").center();
        const auto away = from + QPointF(0, 112);
        dragCard(view, from, away, Qt::ShiftModifier);
        QVERIFY(settings.contains(key));
        dragCard(view, away, capture.center() + QPointF(2, 2));
        QCOMPARE(settings.value(key).toPointF(), capture.topLeft() - initial);
        view.setLayoutData(g);
        // Media has all three sends. Its summary must yield to the card.
        QTest::mouseClick(&view, Qt::LeftButton, {}, locate(g, "bus_media").center().toPoint());
        QVERIFY(summary->isVisible());
        QCOMPARE(summary->width(), view.width());
        QVERIFY(!summary->geometry().intersects(capture.toRect()));
        auto *pin = button(view, "Pin Media");
        QVERIFY(pin);
        QTest::mouseClick(pin, Qt::LeftButton);
        QVERIFY(pin->isChecked());
        for (const auto &rect : {stream, capture})
            QTest::mouseClick(&view, Qt::LeftButton, Qt::ControlModifier, rect.center().toPoint());
        QVERIFY(pin->isChecked());
        const QPointF delta(0, -gridUnit);
        dragCard(view, stream.center(), stream.center() + delta, Qt::ShiftModifier);
        QCOMPARE(settings.value(key).toPointF(), capture.topLeft() - initial + delta);
        QCOMPARE(settings.value("Positions/@slot2").toPointF(),
                 stream.topLeft() - locate(g, "bus_stream").topLeft() + delta);
        QVERIFY(!summary->geometry().intersects(capture.translated(delta).toRect()));
        // Keep the same relative socket heights across the compact breakpoint.
        view.resize(1200, view.height());
        QApplication::processEvents();
        view.zoom(g.size.width() / view.width(), {});
        const auto grab = QPointF(capture.left() + 3 * gridUnit, capture.center().y()) + delta;
        const QPointF across(-gridUnit, 0);
        dragCard(view, grab, grab + across, Qt::ShiftModifier);
        QCOMPARE(settings.value(key).toPointF(), capture.topLeft() - initial + delta + across);
        QCOMPARE(settings.value("Positions/@slot2").toPointF(),
                 stream.topLeft() - locate(g, "bus_stream").topLeft() + delta + across);
        view.resetLayout();
        QVERIFY(!view.arrangingCards());
        view.resize(wide.size.toSize().width(), view.height());
        QApplication::processEvents();
        QVERIFY(summary->width() < view.width());
        QVERIFY(pin->isChecked());
        QVERIFY(edits.isEmpty());
    }

    void groupMovement() {
        Layout g;
        g.size = {1428, 660};
        const QRectF voice(168, 182, 224, 42);
        const Card rack{"fx",
                        {455, 147, 238, rackHeader + 2 * rackRow},
                        {"reverb", "harmonizer"},
                        false,
                        Rack::Input};
        g.cards = {{"voice", voice, {"voice"}}, rack, {"fixed", {826, 350, 196, 42}, {"fixed"}}};
        for (const auto &card : g.cards)
            for (const auto &id : card.rows) {
                Node n;
                n.id = n.key = n.name = id;
                n.input = id != "voice";
                n.output = id != "fixed";
                n.rack = card.rack;
                g.nodes.insert(id, n);
            }
        g.cables = {{"voice", "reverb"}, {"reverb", "harmonizer"}};
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy hints(&view, &Canvas::hintChanged);
        QSignalSpy edits(&view, &Canvas::edit);
        QSettings settings("LocalAudio", "Nodes");
        auto offset = [&](const QString &key) { return settings.value("Positions/" + key).toPointF(); };
        auto toggle = [&](QPointF pos) {
            QTest::mouseClick(&view, Qt::LeftButton, Qt::ControlModifier, pos.toPoint());
        };
        auto hint = [&] { return hints.last().first().toString(); };
        const auto a = voice.center(), b = rack.heading().center();
        toggle(a);
        QVERIFY(hint().startsWith("1 node selected"));
        toggle(b);
        QVERIFY(hint().startsWith("2 nodes selected"));
        toggle(rack.row(1).center()); // A rack is one movable card.
        QVERIFY(hint().startsWith("1 node selected"));
        toggle(b);
        QVERIFY(!settings.contains("Positions/voice"));
        QVERIFY(!settings.contains("Positions/fx"));
        // The connected peer moves too. Its old socket should not hold us back.
        const QPointF grid(0, gridUnit);
        dragCard(view, a, a + grid);
        QCOMPARE(offset("voice"), grid);
        QCOMPARE(offset("fx"), grid);
        view.setLayoutData(g); // Reapply saved offsets on a live graph refresh.
        QVERIFY(hint().startsWith("2 nodes selected"));
        const QPointF delta(40, 34);
        dragCard(view, b + grid, b + grid + delta, Qt::ControlModifier | Qt::ShiftModifier);
        const auto moved = grid + delta;
        QCOMPARE(offset("voice"), moved);
        QCOMPARE(offset("fx"), moved);
        // Only the follower hits the stationary card. Neither may be committed.
        const auto blocked = (a + QPointF(350, 175)).toPoint();
        QTest::mousePress(&view, Qt::LeftButton, {}, (a + moved).toPoint());
        QTest::mouseMove(&view, blocked);
        QVERIFY(hint().startsWith("No room here"));
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::ShiftModifier, blocked);
        QVERIFY(hint().startsWith("2 nodes selected"));
        QCOMPARE(offset("voice"), moved);
        QCOMPARE(offset("fx"), moved);
        QVERIFY(!settings.contains("Positions/fixed"));
        QTest::mousePress(&view, Qt::LeftButton, {}, (b + moved).toPoint());
        QTest::mouseMove(&view, (b + moved + QPointF(70, 70)).toPoint());
        QTest::keyClick(&view, Qt::Key_Escape);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, (b + moved + QPointF(70, 70)).toPoint());
        QVERIFY(hint().startsWith("2 nodes selected"));
        QCOMPARE(offset("voice"), moved);
        QCOMPARE(offset("fx"), moved);
        dragCard(view, a + moved, a + moved + delta, Qt::ShiftModifier);
        QCOMPARE(offset("voice"), moved + delta);
        QCOMPARE(offset("fx"), moved + delta);
        QTest::keyClick(&view, Qt::Key_Escape);
        QVERIFY(!hint().startsWith("2 nodes selected"));
        dragCard(view, b + moved + delta, b + moved, Qt::ShiftModifier);
        QCOMPARE(offset("voice"), moved + delta);
        QCOMPARE(offset("fx"), moved);
        toggle(a + moved + delta);
        toggle(b + moved);
        QVERIFY(hint().startsWith("2 nodes selected"));
        g.cards.removeIf([](const Card &c) { return c.key == "fx"; });
        g.cables.clear();
        view.setLayoutData(g);
        QVERIFY(hint().startsWith("1 node selected"));
        QTest::mouseClick(&view, Qt::LeftButton, {}, locate(g, "fixed").center().toPoint());
        QVERIFY(!view.arrangingCards());
        QVERIFY(edits.isEmpty());
    }

    void groupSelectionControls() {
        const auto g = arrange(graph(), routes());
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy hints(&view, &Canvas::hintChanged);
        QSignalSpy edits(&view, &Canvas::edit);
        const auto send = locate(g, g.sendId(0, 0));
        const auto app = locate(g, "game");
        auto click = [&](QPointF pos, Qt::KeyboardModifiers modifiers = {}) {
            QTest::mouseClick(&view, Qt::LeftButton, modifiers, pos.toPoint());
        };
        click(send.center());
        QVERIFY(hints.last().at(1).toBool());
        click(Card::switchRect(send).center(), Qt::ControlModifier);
        click(app.center(), Qt::ControlModifier);
        QVERIFY(hints.last().first().toString().startsWith("2 nodes selected"));
        QVERIFY(!hints.last().at(1).toBool());
        QTest::keyClick(&view, Qt::Key_Delete);
        view.disconnectSelection();
        QVERIFY(edits.isEmpty());
        click({20, 20});
        QVERIFY(!hints.last().first().toString().startsWith("2 nodes selected"));
        view.zoom(.75, {});
        click(app.center() * .75, Qt::ControlModifier);
        click(send.center() * .75, Qt::ControlModifier);
        const auto start = app.center() * .75;
        dragCard(view, start, start + QPointF(12, 0), Qt::ShiftModifier);
        QSettings settings("LocalAudio", "Nodes");
        QCOMPARE(settings.value("Positions/@bus_game-apps").toPointF(), QPointF(16, 0));
        QCOMPARE(settings.value("Positions/@bus_game").toPointF(), QPointF(16, 0));
        view.resetLayout();
        click(app.center(), Qt::ControlModifier);
        click(send.center(), Qt::ControlModifier);
        dragCard(view, {app.right(), app.center().y()}, locate(g, "bus_chat").center());
        QCOMPARE(edits.size(), 1);
        QCOMPARE(edits.first().first().value<Cable>(), g.connection("game", "bus_chat"));
        QVERIFY(!settings.contains("Positions/@bus_game"));
    }

    void exchangeBusPositions() {
        const auto g = arrange(graph(), routes());
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy edits(&view, &Canvas::edit);
        const auto chat = locate(g, "bus_chat").center().toPoint();
        const auto game = locate(g, "bus_game").center().toPoint();
        const auto media = locate(g, "bus_media").center().toPoint();
        // Inspect actual hit targets, independent of the saved coordinate format.
        auto nameAt = [&](QPoint point) {
            QHelpEvent event(QEvent::ToolTip, point, view.mapToGlobal(point));
            QApplication::sendEvent(&view, &event);
            return QToolTip::text();
        };
        auto original = [&] {
            return nameAt(chat).contains("Chat") && nameAt(game).contains("Game");
        };
        auto exchanged = [&] {
            return nameAt(chat).contains("Game") && nameAt(game).contains("Chat");
        };
        QVERIFY(original());
        QTest::mousePress(&view, Qt::LeftButton, {}, chat);
        QTest::mouseMove(&view, game);
        QVERIFY(exchanged());
        QTest::mouseMove(&view, media);
        QVERIFY(nameAt(game).contains("Game"));
        QVERIFY(nameAt(chat).contains("Media"));
        QTest::keyClick(&view, Qt::Key_Escape);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, media);
        QVERIFY(original());
        QVERIFY(nameAt(media).contains("Media"));

        dragCard(view, chat, game, Qt::ShiftModifier);
        QVERIFY(original());
        QTest::mouseClick(&view, Qt::LeftButton, Qt::ControlModifier, chat);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::ControlModifier, media);
        dragCard(view, chat, game);
        QVERIFY(original());
        QTest::keyClick(&view, Qt::Key_Escape);

        dragCard(view, chat, game + QPoint(3, -2));
        QVERIFY(exchanged());
        view.setLayoutData(g);
        QVERIFY(exchanged());
        QVERIFY(nameAt(media).contains("Media"));
        QVERIFY(edits.isEmpty());
        QToolTip::hideText();
    }

    void mixedHeightSnapping() {
        const auto g = arrange(graph(), routes());
        const auto fixed = locate(g, "bus_media");
        const auto moving = locate(g, "monitor");
        QVERIFY(fixed.height() > moving.height());
        QString key;
        for (const auto &card : g.cards)
            if (card.rows.contains("monitor"))
                key = card.key;
        QVERIFY(!key.isEmpty());
        Canvas canvas(nullptr);
        canvas.resize(g.size.toSize());
        canvas.setLayoutData(g);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QSettings settings("LocalAudio", "Nodes");
        const auto x = fixed.left() - 2 * gridPitch - moving.width();
        for (const auto scale : {.65, 1., 1.2}) {
            for (const auto y : {fixed.top(), fixed.center().y() - moving.height() / 2,
                                 fixed.bottom() - moving.height()}) {
                canvas.resetLayout();
                canvas.zoom(scale, {});
                const auto target = QPointF(x, y) + QPointF(moving.width() / 2, moving.height() / 2);
                dragCard(canvas, moving.center() * scale, (target + QPointF(3, -2)) * scale);
                const auto offset = settings.value("Positions/" + key).toPointF();
                QCOMPARE(moving.translated(offset).topLeft(), QPointF(x, y));
            }
        }
    }

    void restoreGraphCoordinates() {
        QSettings settings("LocalAudio", "Nodes");
        const QString caller = "app/fluxer-1234", browser = "app/browser";
        const QString position = "Positions/Graph/";
        const QRectF initial(84, 70, 210, 56), pinned(448, 210, 210, 56);
        const QRectF previous(42, 462, 210, 42);
        const QPointF oldOffset(14, -7);
        settings.setValue("Positions/" + browser, oldOffset);
        Layout g;
        g.size = {1420, 660};
        auto add = [&](QString key, QString id, QString name, QRectF rect) {
            Node n;
            n.id = id;
            n.key = key;
            n.name = name;
            if (key == caller)
                n.participantId = "1234";
            g.nodes.insert(id, n);
            g.cards.append({key, rect, {id}});
        };
        add(caller, "11", "Before", initial);
        add(browser, "12", "Browser", previous);
        {
            Canvas view(nullptr);
            view.resize(g.size.toSize());
            view.setLayoutData(g);
            view.show();
            QVERIFY(QTest::qWaitForWindowExposed(&view));
            dragCard(view, initial.center(), pinned.center(), Qt::ShiftModifier);
            QCOMPARE(settings.value(position + caller).toPointF(), pinned.topLeft());
            QCOMPARE(settings.value(position + browser).toPointF(), previous.topLeft() + oldOffset);
        }
        // Reopen while both are absent. An unrelated card takes the caller's
        // place in the automatic layout, then both return with new stream IDs.
        g.cards.clear();
        g.nodes.clear();
        add("app/new", "13", "New card", pinned);
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy edits(&view, &Canvas::edit);
        auto at = [&](QPointF point) {
            const auto p = point.toPoint();
            QHelpEvent event(QEvent::ToolTip, p, view.mapToGlobal(p));
            QApplication::sendEvent(&view, &event);
            return QToolTip::text();
        };
        QVERIFY(at(pinned.center()).contains("New card"));
        add(browser, "51", "Browser again", initial);
        add(caller, "52", "Renamed", previous);
        view.setLayoutData(g);
        QVERIFY(at(pinned.center()).contains("Renamed"));
        QVERIFY(at(previous.center() + oldOffset).contains("Browser again"));
        QVERIFY(at(pinned.center() + QPointF(0, pinned.height() + gridPitch)).contains("New card"));
        QVERIFY(!settings.contains(position + "app/new"));
        // A heading temporarily covers the browser's saved location.
        // Make sure fallback placement never rewrites either coordinate.
        g.headers << previous;
        view.setLayoutData(g);
        QVERIFY(at(initial.center()).contains("Browser again"));
        QCOMPARE(settings.value(position + browser).toPointF(), previous.topLeft() + oldOffset);
        g.headers.clear();
        view.setLayoutData(g);
        QVERIFY(at(pinned.center()).contains("Renamed"));
        QVERIFY(at(previous.center() + oldOffset).contains("Browser again"));
        view.resetLayout();
        QVERIFY(at(pinned.center()).contains("New card"));
        QVERIFY(!settings.contains(position + caller));
        QVERIFY(!settings.contains(position + browser));
        QVERIFY(!settings.contains("Positions/" + browser));
        QVERIFY(edits.isEmpty());
        QToolTip::hideText();
    }

    void snapping() {
        Layout g;
        g.size = {1420, 660};
        const QRectF home(168, 70, 120, 40);
        g.cards = {{"moving", home, {"moving"}}, {"fixed", {528, 230, 200, 60}, {"fixed"}}};
        for (const auto &card : g.cards) {
            Node node;
            node.id = node.key = node.name = card.key;
            g.nodes.insert(node.id, node);
        }
        Canvas view(nullptr);
        view.resize(g.size.toSize());
        view.setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy edits(&view, &Canvas::edit);
        QSettings settings("LocalAudio", "Nodes");
        auto position = [&] { return home.topLeft() + settings.value("Positions/moving").toPointF(); };
        auto move = [&](QPointF target, Qt::KeyboardModifiers modifiers = {}) {
            view.resetLayout();
            dragCard(view, home.center(), home.center() + target - home.topLeft(), modifiers);
            return position();
        };
        // Facing sockets have two grid units of clearance. Stacked cards have one.
        QCOMPARE(move({385, 241}), QPointF(380, 240)); // left
        QCOMPARE(move({762, 243}), QPointF(756, 240)); // right
        QCOMPARE(move({533, 171}), QPointF(528, 176)); // above
        QCOMPARE(move({529, 311}), QPointF(528, 304)); // below
        QCOMPARE(move({324, 361}), QPointF(322, 364)); // grid
        QCOMPARE(move({324, 361}, Qt::ShiftModifier), QPointF(324, 361));
        QCOMPARE(move({385, 241}, Qt::ShiftModifier), QPointF(385, 241));
        QCOMPARE(move({560, 238}), home.topLeft()); // occupied
        QVERIFY(!settings.contains("Positions/fixed"));
        const auto center = [&](int x) { return QPoint(x + 60, 260); };
        auto pull = [&](int x) {
            view.resetLayout();
            QTest::mousePress(&view, Qt::LeftButton, {}, home.center().toPoint());
            QTest::mouseMove(&view, center(762));
            QTest::mouseMove(&view, center(x));
            QTest::mouseRelease(&view, Qt::LeftButton, {}, center(x));
            return position();
        };
        QCOMPARE(pull(770), QPointF(756, 240)); // held just outside the initial snap distance
        QCOMPARE(pull(790), QPointF(791, 238)); // released onto the grid
        view.resetLayout();
        view.zoom(.75, {});
        dragCard(view, home.center() * .75, QPointF(center(762)) * .75);
        QCOMPARE(position(), QPointF(756, 240));
        view.resetLayout();
        QTest::mousePress(&view, Qt::LeftButton, {}, home.center().toPoint());
        QTest::mouseMove(&view, center(762));
        QTest::keyClick(&view, Qt::Key_Escape);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, center(762));
        QVERIFY(!settings.contains("Positions/moving"));
        QVERIFY(edits.isEmpty());
    }

    void hideFromMenu() {
        auto data = graph();
        const auto g = arrange(data, routes());
        Canvas canvas(nullptr);
        canvas.resize(g.size.toSize());
        canvas.setLayoutData(g);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QSignalSpy edits(&canvas, &Canvas::edit);
        QSignalSpy changes(&canvas, &Canvas::visibilityChanged);
        QSignalSpy hints(&canvas, &Canvas::hintChanged);
        const auto rebuild = [&] { canvas.setLayoutData(arrange(data, routes(), hiddenNodes())); };
        connect(&canvas, &Canvas::visibilityChanged, &canvas, rebuild);
        canvas.search("usb");
        QVERIFY(hints.last().first().toString().contains("1 match"));
        auto chooseHide = [&](bool connectDuringMenu) {
            QStringList actions;
            QTimer timer;
            timer.setSingleShot(true);
            connect(&timer, &QTimer::timeout, &canvas, [&] {
                auto *menu = canvas.findChild<QMenu *>();
                if (!menu)
                    return;
                for (const auto *action : menu->actions())
                    actions << action->text();
                if (connectDuringMenu) {
                    auto links = data["links"].toArray();
                    links << graphLink("usb", "mic");
                    data["links"] = links;
                    rebuild();
                }
                if (actions.contains("Hide")) {
                    menu->setActiveAction(menu->actions().at(actions.indexOf("Hide")));
                    QTest::keyClick(menu, Qt::Key_Return);
                } else {
                    menu->close();
                }
            });
            timer.start(0);
            QTest::mouseClick(&canvas, Qt::RightButton, {}, locate(g, "usb").center().toPoint());
            QCOMPARE(actions, (QStringList{"Rename…", "Hide"}));
        };
        chooseHide(true);
        QVERIFY(hiddenNodes().isEmpty());
        QVERIFY(changes.isEmpty());
        data = graph();
        rebuild();
        chooseHide(false);
        QCOMPARE(changes.count(), 1);
        QCOMPARE(hiddenNodes(), QStringList{g.nodes["usb"].hideKey});
        QCOMPARE(hints.last().first().toString(), "No matching nodes");
        canvas.resetLayout();
        const auto saved = arrange(graph(), routes(), hiddenNodes());
        QVERIFY(!placed(saved, "usb"));
        QVERIFY(placed(saved, "HD Pro Webcam C920")); // Same label, different media.
        QCOMPARE(saved.cables, g.cables);
        QVERIFY(edits.isEmpty());
    }

    void plasmaVideoPreview() {
        auto window = node("window", "app", false, true, "video");
        window["node"] = "kwin_wayland";
        auto shell = node("shell", "consumer", true, false, "video");
        shell["node"] = "plasmashell";
        QJsonArray nodes{window, shell};
        QJsonArray links{graphLink("window", "shell")};
        auto layout = [&] { return arrange({{"nodes", nodes}, {"links", links}}, routes()); };
        auto g = layout();
        QVERIFY(!placed(g, "window"));
        QVERIFY(!placed(g, "shell"));
        QVERIFY(!g.cables.contains(Cable{"window", "shell"}));
        QVERIFY(g.lanes.isEmpty());

        nodes << node("webcam", "source", false, true, "video");
        g = layout();
        QVERIFY(placed(g, "webcam"));
        QCOMPARE(g.lanes.size(), 1);

        // A real share can use the same KWin source as the desktop preview.
        nodes << node("Discord", "consumer", true, false, "video");
        links << graphLink("window", "Discord");
        g = layout();
        QVERIFY(placed(g, "window"));
        QVERIFY(!placed(g, "shell"));
        QVERIFY(g.cables.contains(Cable{"window", "Discord"}));
        links << graphLink("webcam", "shell");
        g = layout();
        QVERIFY(placed(g, "shell"));
        QVERIFY(g.cables.contains(Cable{"webcam", "shell"}));
        QVERIFY(!g.cables.contains(Cable{"window", "shell"}));
    }

    void hiddenRows() {
        auto a = node("a", "filter", true, true);
        a["key"] = "filter/output_level";
        a["name"] = "output_level";
        auto b = a;
        b["id"] = "b";
        auto camera = node("cam", "source", false, true, "video");
        camera["key"] = "video/camera";
        QJsonObject data{{"nodes", QJsonArray{a, b, camera}}};
        const auto g = arrange(data, routes());
        const QStringList hidden{g.nodes["a"].hideKey, g.nodes["cam"].hideKey};
        auto filtered = arrange(data, routes(), hidden);
        QVERIFY(!placed(filtered, "a"));
        QVERIFY(placed(filtered, "b"));
        QVERIFY(!placed(filtered, "cam"));
        QVERIFY(filtered.lanes.isEmpty());
        QVERIFY(filtered.size.height() < g.size.height());
        camera["id"] = "new-cam";
        data["nodes"] = QJsonArray{a, camera, node("viewer", "consumer", true, false, "video")};
        filtered = arrange(data, routes(), hidden);
        QVERIFY(!placed(filtered, "a"));
        QVERIFY(!placed(filtered, "new-cam"));
        data["links"] = QJsonArray{graphLink("new-cam", "viewer")};
        filtered = arrange(data, routes(), hidden);
        QVERIFY(placed(filtered, "new-cam"));
        QVERIFY(filtered.nodes["new-cam"].hideKey.isEmpty());
        QVERIFY(filtered.nodes["viewer"].hideKey.isEmpty());
        QVERIFY(filtered.cables.contains(Cable{"new-cam", "viewer"}));
        QCOMPARE(filtered.cables, arrange(data, routes()).cables);
        data.remove("links");
        QVERIFY(!placed(arrange(data, routes(), hidden), "new-cam"));
    }

    void hiddenMixEndpoints() {
        auto m = routes();
        m.enabled = {};
        const auto g = arrange({}, m);
        QStringList hidden;
        for (const auto &id : g.buses + g.slotsById)
            hidden << g.nodes[id].hideKey;
        QVERIFY(arrange({}, m, hidden).cards.isEmpty());
        m.enabled[0][1] = true;
        auto live = arrange({}, m, hidden);
        QCOMPARE(live.cards.size(), 2);
        QVERIFY(placed(live, live.buses[0]));
        QVERIFY(placed(live, live.slotsById[1]));
        QVERIFY(live.nodes[live.buses[0]].hideKey.isEmpty());
        QVERIFY(live.nodes[live.slotsById[1]].hideKey.isEmpty());
        QVERIFY(live.nodes[live.sendId(0, 0)].hideKey.isEmpty());
        QVERIFY(!placed(live, live.slotsById[0]));
        QCOMPARE(live.connection(live.sendId(0, 0), live.slotsById[0]).type, Link::Send);
        m.devices[0] = "another-device";
        live = arrange({}, m, hidden);
        QVERIFY(placed(live, live.slotsById[0]));
        QJsonObject data{{"nodes", QJsonArray{node("voice_in", "filter", true, false),
                                              node("voice_out", "source", false, true)}}};
        const auto voice = arrange(data, m, {"voice_in", "voice_out"});
        for (const auto &id : {"voice_in", "voice_out"}) {
            QVERIFY(placed(voice, id));
            QVERIFY(voice.nodes[id].hideKey.isEmpty());
        }
    }

    void sharedSocket() {
        const auto g = arrange(graph(), routes());
        Canvas canvas(nullptr);
        canvas.resize(g.size.toSize());
        canvas.setLayoutData(g);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QList<Cable> removed;
        connect(&canvas, &Canvas::edit, &canvas, [&](Cable, Cable old) { removed << old; });
        const auto r = locate(g, "maxwell");
        int choices = 0;
        QTimer::singleShot(0, &canvas, [&] {
            auto *menu = canvas.findChild<QMenu *>();
            if (!menu)
                return;
            choices = menu->actions().size();
            for (auto *action : menu->actions()) {
                if (action->text().contains("Chat")) {
                    menu->setActiveAction(action);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return;
                }
            }
            menu->close();
        });
        QTest::mouseClick(&canvas, Qt::RightButton, {}, QPointF(r.left(), r.center().y()).toPoint());
        QCOMPARE(choices, 4);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(removed.first(), g.connection("bus_chat", "maxwell"));
    }
    void navigationAndRawMic() {
        auto data = graph();
        auto links = data["links"].toArray();
        for (int i = links.size() - 1; i >= 0; --i)
            if (links.at(i) == graphLink("voice_out", "mic"))
                links.removeAt(i);
        links << graphLink("alsa_input.mic", "mic");
        data["links"] = links;
        const auto g = arrange(data, routes());
        View view(nullptr);
        view.resize(qRound(g.size.width()), 850);
        auto *canvas = view.findChild<Canvas *>();
        canvas->setLayoutData(g);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy hint(canvas, &Canvas::hintChanged);
        QSignalSpy zoom(canvas, &Canvas::zoomChanged);
        const auto r = locate(g, "mic");
        QTest::mouseClick(canvas, Qt::LeftButton, {}, QPointF(r.left(), r.center().y()).toPoint());
        QVERIFY(!hint.isEmpty() && hint.last()[0].toString().contains("bypasses Voice Mic mute"));
        QTest::keyClick(canvas, Qt::Key_Plus);
        QCOMPARE(zoom.last()[0].toInt(), 115);
        QTest::keyClick(canvas, Qt::Key_F);
        QCOMPARE(zoom.last()[0].toInt(), 100);
        QTest::keyClick(canvas, Qt::Key_K, Qt::ControlModifier);
        auto *search = view.findChild<QLineEdit *>();
        QVERIFY(search && search->hasFocus());
        QTest::keyClicks(search, "Maxwell");
        QVERIFY(hint.last()[0].toString().contains("matches"));
        QTest::keyClick(search, Qt::Key_Return);
        QTest::keyClick(search, Qt::Key_Escape);
        QVERIFY(search->text().isEmpty() && canvas->hasFocus());
        QCOMPARE(zoom.last()[0].toInt(), 100);
    }

    void compactFit() {
        auto data = graph();
        QJsonArray nodes, links;
        for (auto entry : data["nodes"].toArray()) {
            const auto id = entry.toObject()["id"].toString();
            if (!QStringList{"game", "radio", "monitor", "capture", "usb"}.contains(id))
                nodes << entry;
        }
        links << graphLink("discord", "bus_chat") << graphLink("spotify", "bus_aux")
              << graphLink("alsa_input.mic", "voice_in");
        QString previous = "voice_out";
        for (QString id : {"ee_sie_reverb", "ee_sie_level_meter", "ee_sie_harmonizer",
                           "ee_sie_autotune", "ee_sie_spectrum", "ee_sie_output_level"}) {
            nodes << node(id, "filter", true, true);
            links << graphLink(previous, id);
            previous = id;
        }
        links << graphLink(previous, "mic");
        auto mixer = routes();
        mixer.enabled[0] = mixer.enabled[3] = {true, true, true};
        nodes << node("speakers", "sink", true, true);
        auto layout = [&] { return arrange({{"nodes", nodes}, {"links", links}}, mixer); };
        QSettings settings("LocalAudio", "Nodes");
        settings.beginGroup("Positions");
        settings.setValue("@bus_chat-apps", QPointF(56, 0));
        settings.setValue("@bus_aux-apps", QPointF(56, 0));
        settings.setValue("@slot0", QPointF(-49, -14));
        settings.setValue("@slot1", QPointF(-49, 7));
        settings.setValue("@slot2", QPointF(-49, 0));
        settings.setValue("processing", QPointF(-28, 0));
        settings.setValue("voice", QPointF(-49, 0));
        settings.setValue("easyeffects-input", QPointF(-70, 0));
        settings.setValue("recorders", QPointF(-777, -21));

        QWidget window;
        auto *view = new View(nullptr);
        auto *root = new QVBoxLayout(&window);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(view);
        auto *canvas = view->findChild<Canvas *>();
        auto *search = view->findChild<QLineEdit *>();
        auto *disconnect = button(window, "Disconnect");
        auto *fit = button(window, "Fit all nodes (F)");
        QVERIFY(canvas && search && fit && disconnect);
        QSignalSpy zoom(canvas, &Canvas::zoomChanged);
        MixerTheme::select(3);
        const auto &c = mixerTheme().window;
        window.setStyleSheet(QString("QWidget{background:%1;color:#f1f1f6;font:10pt 'Noto Sans'}"
                                     "QPushButton{background:%2}QLineEdit{background:%3}")
                                 .arg(c.background.name(), c.control.name(), c.field.name()));
        window.resize(816, 726);
        canvas->setLayoutData(layout());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        canvas->cancel();
        fit->click();
        QVERIFY(!zoom.isEmpty());
        const auto fitted = zoom.last()[0].toInt();
        QVERIFY(fitted >= 72);
        QVERIFY(canvas->height() >= 640);
        QVERIFY(search->width() > search->fontMetrics().horizontalAdvance(search->placeholderText()) + 55);
        QCOMPARE(disconnect->height(), fit->height());
        QCOMPARE(fit->height(), search->height());
        const auto out = qEnvironmentVariable("NODES_SCREENSHOTS");
        if (!out.isEmpty())
            QVERIFY(window.grab().save(out + "/nodes-compact.png"));
        // With the recorder in its original location the mic lane needs the
        // full width, even though no app is capturing a playback output.
        settings.remove("recorders");
        settings.remove("Graph/recorders");
        canvas->setLayoutData(layout());
        QVERIFY(zoom.last()[0].toInt() < 60);
        settings.setValue("recorders", QPointF(-777, -21));
        canvas->setLayoutData(layout());
        QCOMPARE(zoom.last()[0].toInt(), fitted);
        canvas->actualSize();
        nodes << node("capture", "consumer", true, false);
        links << graphLink("bus_stream", "capture");
        canvas->setLayoutData(layout());
        QCOMPARE(zoom.last()[0].toInt(), 100);
        fit->click();
        QCOMPARE(zoom.last()[0].toInt(), qRound(canvas->width() * 100. / layout().size.width()));
        window.resize(1400, 812);
        QTRY_COMPARE(search->height(), 36);
        window.resize(816, 515);
        QTRY_COMPARE(search->height(), 28);
        QTRY_VERIFY(canvas->height() >= 435);
        QCOMPARE(window.size(), QSize(816, 515));
        if (!out.isEmpty())
            QVERIFY(window.grab().save(out + "/nodes-compact-capture.png"));
        const auto g = layout();
        const double scale = canvas->height() / g.size.height();
        const auto offset = QPointF((canvas->width() - g.size.width() * scale) / 2, 0);
        const auto target = Card::switchRect(locate(g, g.sendId(3, 2))).center();
        const auto position = (offset + scale * target).toPoint();
        QSignalSpy edits(canvas, &Canvas::edit);
        QTest::mousePress(canvas, Qt::LeftButton, {}, position);
        QCOMPARE(zoom.last()[0].toInt(), qRound(100 * scale));
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, position);
        QCOMPARE(edits.size(), 1);
        QVERIFY(zoom.last()[0].toInt() < qRound(100 * scale));
        QTest::keyClick(canvas, Qt::Key_Escape);
        QCOMPARE(zoom.last()[0].toInt(), qRound(100 * scale));
        MixerTheme::select(0);
    }

    void themes() {
        AudioSession session;
        const Peaks::Pair levels[] = {{-36, -36}, {-8, -17},  {-13, -23}, {-72, -72},
                                      {-11, -22}, {-10, -20}, {-72, -72}, {-7, -13}};
        // This scene uses the four default buses, not every available custom slot.
        static_assert(std::size(levels) <= AudioSession::endpointCount);
        for (int i = 0; i < int(std::size(levels)); ++i)
            const_cast<AudioSession::Endpoint &>(session.endpoint(i)).peaks.level = levels[i];
        QWidget window;
        auto *view = new View(&session);
        auto *layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(view);
        auto *canvas = view->findChild<Canvas *>();
        auto *summary = view->findChild<Summary *>();
        QVERIFY(canvas && summary);
        window.resize(1672, 856);
        canvas->setLayoutData(arrange(graph(), routes()));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        emit session.metersUpdated(false);
        processSend(0, .28f, .15f);
        processSend(2, .11f, .20f);
        emit session.metersUpdated(true);
        const auto out = qEnvironmentVariable("NODES_SCREENSHOTS");
        for (int i = 0; i < int(std::size(MixerTheme::all())); ++i) {
            MixerTheme::select(i);
            const auto &c = mixerTheme().window;
            window.setStyleSheet(QString("QWidget{background:%1;color:#f1f1f6;font:10pt 'Noto Sans'}"
                                         "QPushButton{background:%2}QLineEdit{background:%3}")
                                     .arg(c.background.name(), c.control.name(), c.field.name()));
            for (const auto &size : {QSize(1672, 856), QSize(1200, 760)}) {
                window.resize(size);
                QApplication::processEvents();
                QVERIFY(summary->isVisible());
                QCOMPARE(summary->width() == canvas->width(), size.width() == 1200);
                const auto image = window.grab();
                QCOMPARE(image.size(), size);
                if (!out.isEmpty())
                    QVERIFY(image.save(out + QString("/nodes-%1-%2.png").arg(i).arg(size.width())));
            }
        }
        // Independent activity on A0. A pinned Game meter must stay dark while
        // Chat is playing, even though the Maxwell endpoint meter is lit.
        window.resize(1672, 856);
        canvas->fit();
        auto *pin = button(window, "Pin Game");
        QVERIFY(pin);
        QTest::mouseClick(pin, Qt::LeftButton);
        const auto g = arrange(graph(), routes());
        const auto chat = locate(g, g.sendId(1, 0)).center();
        const double zoom =
            std::min(canvas->width() / g.size.width(), canvas->height() / g.size.height());
        QTest::mouseClick(
            canvas, Qt::LeftButton, {},
            (chat * zoom + QPointF((canvas->width() - zoom * g.size.width()) / 2, 0)).toPoint());
        window.hide();
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        SendMeter chatReader;
        auto &route = eq::shared()->route[3];
        QVERIFY(!chatReader.sample(route, 0));
        emit session.metersUpdated(false);
        processSend(0, 0, 0);
        processSend(2, 0, 0);
        processSend(3, .5f, .5f);
        const auto db = chatReader.sample(route, 20);
        QVERIFY(db && meterBars(*db) > 0);
        for (int i : {1, 7})
            const_cast<AudioSession::Endpoint &>(session.endpoint(i)).peaks = {};
        for (int i : {2, 5})
            const_cast<AudioSession::Endpoint &>(session.endpoint(i)).peaks.level = {*db, *db};
        emit session.metersUpdated(true);
        auto *maxwell = button(window, "Select Game → A0 Maxwell");
        QVERIFY(maxwell && maxwell->isVisible());
        QCOMPARE(maxwell->accessibleDescription(), "Silent");
        QVERIFY(button(window, "Disconnect")->isEnabled());
        if (!out.isEmpty())
            QVERIFY(window.grab().save(out + "/nodes-pinned.png"));
        MixerTheme::select(0);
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
        QCOMPARE(edits.size(), 4);
        QTest::mouseClick(&view, Qt::LeftButton, {},
                          Card::switchRect(locate(g, g.sendId(0, 0))).center().toPoint());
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
