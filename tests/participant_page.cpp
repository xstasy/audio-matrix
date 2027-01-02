#include "participant_page.h"
#include "participant_status.h"
#include "equalizer.h"
#include "../src/participant_profile.h"

#include <QTest>
#include <QtWidgets>
#include <memory>

namespace {
using namespace ParticipantProfile;
const QString alice = "1234567890123456789", bob = "1234567890123456790";
auto fileFor(const QString &id) {
    return qEnvironmentVariable("XDG_RUNTIME_DIR") + "/audio-matrix-participants/" + id + ".json";
}
bool put(const QString &name, const QByteArray &data) {
    QFile file(name);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
bool announce(QString id, QString name, QString warning = {},
              qint64 pid = QCoreApplication::applicationPid()) {
    auto item = QJsonObject{{"id", id},
                            {"username", name},
                            {"pid", pid},
                            {"status", warning.isEmpty() ? "ready" : "warning"},
                            {"warning", warning}};
    return put(fileFor(id), QJsonDocument(item).toJson());
}
bool hasText(QWidget *widget, const QString &text) {
    for (auto *label : widget->findChildren<QLabel *>())
        if (label->text().contains(text))
            return true;
    return false;
}
#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            qCritical() << __LINE__ << #condition;                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)
template <typename Check> bool waitFor(Check check) {
    for (int i = 0; i < 125; ++i) {
        if (check())
            return true;
        QTest::qWait(20);
    }
    return check();
}

int clientChecks() {
    const auto config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const auto folder = config + "/fluxer-audio-matrix";
    const auto lock = folder + "/SingletonLock";
    CHECK(QDir().mkpath(folder + "/resources"));
    CHECK(!ParticipantStatus::clientAvailable());
    // A profile lock alone does not indicate support. Match the writer to
    // the running binary without launching a real client or touching its data.
    const auto executable = folder + "/fixture";
    CHECK(QFile::copy(QStandardPaths::findExecutable("sleep"), executable));
    QProcess process;
    process.start(executable, {"30"});
    CHECK(process.waitForStarted());
    CHECK(QFile::link(QSysInfo::machineHostName() + "-" + QString::number(process.processId()), lock));
    CHECK(!ParticipantStatus::clientAvailable());
    CHECK(QFile::link(executable, folder + "/resources/fluxer-participant"));
    CHECK(ParticipantStatus::clientAvailable());
    process.terminate();
    CHECK(process.waitForFinished());
    CHECK(!ParticipantStatus::clientAvailable());
    CHECK(announce(alice, "Portable client") && ParticipantStatus::clientAvailable());
    CHECK(QFile::remove(fileFor(alice)) && !ParticipantStatus::clientAvailable());
    return 0;
}

int profileChecks() {
    CHECK(path("../1").isEmpty() && path("1\n").isEmpty() && path("-4").isEmpty());
    CHECK(!load("abc") && !save("abc", defaults()));
    CHECK(load(alice) == defaults() && valid(defaults()));
    auto original = defaults();
    original["muted"] = true;
    original["volume"] = -4;
    CHECK(save(alice, original));
    CHECK(load(alice) == original && load(bob) == defaults());
    CHECK(!QFileInfo(path(alice)).permission(QFile::ReadOther));
    auto invalid = original;
    invalid.remove("muted");
    CHECK(!save(alice, invalid) && load(alice) == original);
    invalid = original;
    invalid["volume"] = 500;
    CHECK(!save(alice, invalid));
    invalid = original;
    invalid["plugins"] = QJsonArray{QJsonObject{{"uid", "../bad"}}};
    CHECK(!save(alice, invalid));
    CHECK(put(path("3"), "{broken") && !load("3"));
    return 0;
}

// The fake editor echoes one native control change and records what the
// integrated controls subsequently send back. Never load a system plugin here.
const char scanner[] = R"(#!/bin/sh
if [ "$1" = "--scan" ]; then
  printf '%s\n' '[{"id":"lv2:test","name":"Editor","format":"LV2","editor":true,"params":[{"symbol":"threshold","name":"Threshold","min":-50,"max":0,"default":-20},{"symbol":"enabled","name":"Enabled","toggle":true,"default":1},{"symbol":"mode","name":"Mode","choices":[{"name":"Soft","value":0},{"name":"Hard","value":1}]}]},{"id":"ladspa:test","name":"Gain","format":"LADSPA","params":[]}]'
elif [ "$1" = "--editor" ] && [ "$2" = lv2:test ] && [ -n "$3" ]; then
  read -r initial
  printf '%s\n' '{"threshold":-12}'
  while read -r change; do printf '%s\n' "$change" > "$XDG_RUNTIME_DIR/feedback"; done
else
  exit 1
fi
)";

eq::Plot *plot(QWidget *tab) {
    return static_cast<eq::Plot *>(tab->findChild<QWidget *>("eqPlot"));
}

int editCallerEq(QWidget *tab, FilterSettings &settings, eq::Curve &edited) {
    auto *graph = plot(tab);
    auto *preset = tab->findChild<QComboBox *>("eqPreset");
    auto *bands = tab->findChild<QWidget *>("eqBands");
    QCheckBox *on = nullptr;
    for (auto *box : tab->findChildren<QCheckBox *>())
        if (box->text() == "EQ on")
            on = box;
    CHECK(graph && preset && bands && on && !on->isChecked());
    CHECK(preset->currentData().toString() == "Flat");
    CHECK(graph->width() > 350 && graph->height() >= graph->minimumHeight());
    // Only the right channel carries this synthetic 1500 Hz tone. A Mic
    // spectrum read would be mono and would also change the shared lease.
    std::array<float, eq::Plot::L * 2> samples{};
    for (int i = 0; i < eq::Plot::L; ++i)
        samples[i * 2 + 1] = .25f * std::sin(2 * M_PI * 128 * i / eq::Plot::L);
    graph->collect(samples.data(), eq::Plot::L);
    graph->analyze();
    CHECK(graph->spectrum[128] > .12 && !eq::read(eq::shared()->route[eq::VoiceMic].lease));
    const eq::Presets mic(settings, true);
    CHECK(preset->findData("Playback only") < 0);
    for (const auto &name : mic.names()) {
        const int index = preset->findData(name);
        CHECK(index >= 0);
        preset->activated(index);
        CHECK(eq::sameEq(graph->c, mic.get(name)));
        CHECK(graph->c.bypass && !on->isChecked());
        CHECK(waitFor([&] {
            const auto saved = load(alice);
            return saved && saved->value("eqPreset") == name && !saved->value("eq").toBool() &&
                   saved->value("bands").toArray().size() == graph->c.count &&
                   saved->value("preamp").toDouble() == graph->c.db;
        }));
    }
    CHECK(preset->currentData().toString() == "Studio voice");
    on->click();
    CHECK(!graph->c.bypass);
    graph->c.b[1].hz = 177;
    graph->c.b[1].gain = -3.5f;
    graph->c.b[1].q = 1.25f;
    graph->changed();
    edited = graph->c;
    CHECK(preset->currentText().contains("Modified"));
    CHECK(!eq::sameEq(edited, mic.get("Studio voice")));
    return 0;
}

int pageChecks(const QString &helper) {
    FilterSettings settings;
    const auto activeMic = eq::recommended();
    eq::writeSettings(settings, eq::VoiceMic, activeMic);
    settings.setValue("voice_in", "eq/preset", "Recommended");
    eq::publish(eq::VoiceMic, activeMic);
    CHECK(eq::shared());
    const auto &micRoute = eq::shared()->route[eq::VoiceMic];
    const auto micSequence = eq::read(micRoute.seq);
    auto personal = activeMic;
    personal.db = -4.5f;
    CHECK(eq::Presets(settings, true).store("Studio voice", personal, false));
    CHECK(eq::Presets(settings, false).store("Playback only", eq::flat(), false));

    // A previous caller profile has a custom curve and no preset metadata.
    auto legacy = defaults();
    legacy.remove("eqPreset");
    legacy["eq"] = true;
    legacy["preamp"] = -2;
    legacy["bands"] = QJsonArray{QJsonObject{{"hz", 650}, {"gain", 3}, {"q", 2}, {"type", 1}}};
    CHECK(save(bob, legacy));
    std::unique_ptr<ParticipantPage> page(participantPage(helper));
    CHECK(!page->setCallerMuted("../123", false));
    // The Nodes switch works before first opening the Fluxer tab.
    CHECK(page->setCallerMuted(alice, false) && !load(alice)->value("muted").toBool());
    CHECK(page->setCallerMuted(alice, true) && load(alice)->value("muted").toBool());
    page->resize(1200, 750);
    page->show();
    CHECK(hasText(page.get(), "Join a voice call"));
    CHECK(announce(alice, "Alice"));
    CHECK(announce(bob, "Bob"));
    CHECK(announce("4", "Stale", {}, 2147483647));
    CHECK(waitFor([&] { return hasText(page.get(), "Alice") && hasText(page.get(), "Bob"); }));
    CHECK(!hasText(page.get(), "Stale"));
    auto *row = page->findChild<QWidget *>("caller_" + alice);
    CHECK(row);
    auto *mute = row->findChild<QPushButton *>("mute");
    auto *volume = row->findChild<QSlider *>("participantVolume");
    CHECK(mute && mute->isChecked() && volume && volume->value() == -40);
    volume->setValue(-60);
    mute->click();
    CHECK(!load(alice)->value("muted").toBool() && load(alice)->value("volume").toDouble() == -6);
    auto *tabs = page->findChild<QTabWidget *>("callerSettings");
    CHECK(tabs);
    auto *gate = tabs->findChild<QGroupBox *>("gate");
    CHECK(gate && !gate->isChecked());
    gate->setChecked(true);
    CHECK(page->setCallerMuted(alice, true));
    CHECK(mute->isChecked() && load(alice)->value("gate").toBool());
    page->hide();
    CHECK(page->setCallerMuted(alice, false));
    page->show();
    CHECK(!mute->isChecked() && gate->isChecked() && load(bob) == legacy);
    tabs->setCurrentIndex(1);
    eq::Curve edited;
    CHECK(editCallerEq(tabs->currentWidget(), settings, edited) == 0);
    tabs->setCurrentIndex(2);
    auto *picker = tabs->findChild<QComboBox *>("pluginPicker");
    auto *chain = tabs->findChild<QListWidget *>("pluginChain");
    CHECK(picker && chain);
    CHECK(waitFor([=] { return picker->count() == 2; }));
    auto button = [tabs](const QString &text) -> QPushButton * {
        for (auto *control : tabs->findChildren<QPushButton *>())
            if (control->text() == text)
                return control;
        return nullptr;
    };
    auto *add = button("Add");
    auto *editor = button("Open editor");
    CHECK(add && editor && !add->isEnabled());
    picker->setCurrentIndex(picker->findData("lv2:test"));
    CHECK(add->isEnabled());
    add->click();
    CHECK(chain->count() == 1 && editor->isEnabled());
    auto *spin = tabs->findChild<QDoubleSpinBox *>("threshold");
    auto *toggle = tabs->findChild<QCheckBox *>("enabled");
    auto *mode = tabs->findChild<QComboBox *>("mode");
    CHECK(spin && spin->value() == -20 && toggle && toggle->isChecked() && mode);
    mode->setCurrentIndex(1);
    mode->activated(1);
    toggle->click();
    editor->click();
    CHECK(waitFor([=] { return spin->value() == -12; }));
    spin->setValue(-14);
    QFile feedback(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/feedback");
    CHECK(waitFor([&] { return feedback.size() > 0; }));
    CHECK(feedback.open(QIODevice::ReadOnly));
    CHECK(QJsonDocument::fromJson(feedback.readAll()).object()["threshold"].toInt() == -14);
    chain->item(0)->setCheckState(Qt::Unchecked);
    picker->setCurrentIndex(picker->findData("ladspa:test"));
    add->click();
    CHECK(chain->count() == 2 && !editor->isEnabled());
    auto *up = button("Move up");
    CHECK(up && up->isEnabled());
    up->click();
    CHECK(chain->item(0)->text() == "Gain");
    mute->click();
    const auto saved = load(alice);
    CHECK(saved && saved->value("gate").toBool() && saved->value("eq").toBool());
    CHECK(saved->value("muted").toBool() && load(bob) == legacy);
    CHECK(saved->value("eqPreset") == "Studio voice");
    auto effects = saved->value("plugins").toArray();
    CHECK(effects.size() == 2 && effects.at(0).toObject()["id"] == "ladspa:test");
    auto previous = effects.at(1).toObject();
    CHECK(previous["id"] == "lv2:test" && !previous["enabled"].toBool());
    auto params = previous["params"].toObject();
    CHECK(params["threshold"].toDouble() == -14 && params["enabled"].toDouble(-1) == 0 &&
          params["mode"].toDouble() == 1);
    CHECK(QFile::remove(fileFor(alice)));
    CHECK(waitFor([&] { return !page->findChild<QWidget *>("caller_" + alice); }));
    auto *other = page->findChild<QTabWidget *>("callerSettings");
    CHECK(other);
    other->setCurrentIndex(1);
    auto *custom = plot(other);
    auto *choice = other->findChild<QComboBox *>("eqPreset");
    CHECK(custom && custom->c.count == 1 && custom->c.db == -2 && !custom->c.bypass);
    const eq::Band oldBand{650, 3, 2, eq::LowShelf};
    CHECK(custom->c.b[0] == oldBand && choice && choice->currentText() == "Custom");
    CHECK(announce(alice, "NewName", "Missing effect"));
    CHECK(waitFor([&] { return hasText(page.get(), "NewName") && hasText(page.get(), "Missing effect"); }));
    auto *returned = page->findChild<QWidget *>("caller_" + alice);
    CHECK(returned && returned->findChild<QPushButton *>("mute")->isChecked());
    returned->findChild<QPushButton *>("effects")->click();
    auto *restored = page->findChild<QListWidget *>("pluginChain");
    CHECK(restored && restored->count() == 2 && restored->item(1)->checkState() == Qt::Unchecked);
    auto *resumed = plot(page.get());
    auto *preset = page->findChild<QComboBox *>("eqPreset");
    CHECK(resumed && !resumed->c.bypass && eq::sameEq(resumed->c, edited));
    CHECK(preset && preset->currentData().toString() == "Studio voice");
    CHECK(preset->currentText().contains("Modified"));
    CHECK(load(alice) == saved && load(bob) == legacy);
    CHECK(eq::sameEq(eq::Presets(settings, true).get("Studio voice"), personal));
    const auto storedMic = eq::load(settings, eq::VoiceMic);
    CHECK(!storedMic.bypass && eq::sameEq(storedMic, activeMic));
    CHECK(settings.value("voice_in", "eq/preset").toString() == "Recommended");
    CHECK(eq::read(micRoute.seq) == micSequence && eq::sameEq(micRoute.curve, activeMic));

    auto *activeTab = page->findChild<QTabWidget *>("callerSettings")->currentWidget();
    auto buttonFor = [activeTab](const QString &text) -> QPushButton * {
        for (auto *control : activeTab->findChildren<QPushButton *>())
            if (control->text() == text)
                return control;
        return nullptr;
    };
    CHECK(buttonFor("Save as…") && buttonFor("Update") && buttonFor("Revert"));
    QTimer::singleShot(0, [] {
        auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
        Q_ASSERT(dialog);
        dialog->setTextValue("From a caller");
        dialog->accept();
    });
    buttonFor("Save as…")->click();
    CHECK(preset->currentData().toString() == "From a caller");
    CHECK(eq::sameEq(eq::Presets(settings, true).get("From a caller"), edited));
    CHECK(!eq::Presets(settings, false).names().contains("From a caller"));
    resumed->c.db = -3;
    resumed->changed();
    buttonFor("Update")->click();
    CHECK(eq::Presets(settings, true).get("From a caller").db == -3);
    resumed->c.db = -12;
    resumed->changed();
    buttonFor("Revert")->click();
    CHECK(resumed->c.db == -3 && !resumed->c.bypass);
    CHECK(waitFor([] {
        const auto stored = load(alice);
        return stored && stored->value("eqPreset") == "From a caller" && stored->value("preamp") == -3;
    }));
    CHECK(eq::sameEq(eq::load(settings, eq::VoiceMic), activeMic));
    CHECK(eq::read(micRoute.seq) == micSequence && load(bob) == legacy);
    CHECK(announce("3", "Broken"));
    CHECK(waitFor([&] { return hasText(page.get(), "Can’t read the saved settings."); }));
    CHECK(!load("3"));
    // A shortcut from Nodes must work on a hidden page and switch callers
    // by ID even if multiple callers use the same display name.
    page->hide();
    CHECK(announce(bob, "NewName"));
    CHECK(page->openCaller(bob, CallerSection::Equalizer));
    page->show();
    auto *bobRow = page->findChild<QWidget *>("caller_" + bob);
    CHECK(bobRow && bobRow->findChild<QPushButton *>("effects")->isChecked());
    auto *eqTab = page->findChild<QTabWidget *>("callerSettings");
    CHECK(eqTab->tabText(eqTab->currentIndex()) == "Equalizer");
    CHECK(waitFor([&] { return page->focusWidget() == eqTab->findChild<QComboBox *>("eqPreset"); }));
    CHECK(page->openCaller(alice, CallerSection::Voice));
    auto *voiceTab = page->findChild<QTabWidget *>("callerSettings");
    CHECK(voiceTab->tabText(voiceTab->currentIndex()) == "Voice");
    CHECK(returned->findChild<QPushButton *>("effects")->isChecked());
    CHECK(waitFor([&] { return page->focusWidget() == voiceTab->findChild<QGroupBox *>("gate"); }));
    CHECK(page->openCaller(alice, CallerSection::Plugins));
    CHECK(voiceTab->tabText(voiceTab->currentIndex()) == "Plugins");
    CHECK(waitFor([&] { return page->focusWidget() == voiceTab->findChild<QListWidget *>("pluginChain"); }));
    CHECK(!page->openCaller("3", CallerSection::Voice));
    CHECK(!page->openCaller("4", CallerSection::Equalizer));
    CHECK(page->openCaller(alice, CallerSection::Voice));
    auto *engine = page->findChild<QComboBox *>("denoise");
    CHECK(engine && engine->findData("cues") >= 0);
    engine->setCurrentIndex(engine->findData("cues"));
    engine->activated(engine->currentIndex());
    auto *cueButton = page->findChild<QPushButton *>("cueSettings");
    CHECK(cueButton && !cueButton->isHidden());
    cueButton->click();
    QPointer<QDialog> dialog = cueButton->findChild<QDialog *>("vocalCues");
    CHECK(dialog && dialog->windowTitle().contains("NewName"));
    dialog->findChild<QSlider *>()->setValue(-37);
    CHECK(page->openCaller(bob, CallerSection::Voice));
    CHECK(!dialog && page->findChild<QPushButton *>("cueSettings")->isHidden());
    CHECK(waitFor([&] { return load(alice)->value("vocalCues")["enabled"].toBool(); }));
    CHECK(load(alice)->value("denoise") == "off");
    CHECK(page->openCaller(alice, CallerSection::Voice));
    page->findChild<QPushButton *>("cueSettings")->click();
    dialog = page->findChild<QDialog *>("vocalCues");
    CHECK(dialog && dialog->findChild<QSlider *>()->value() == -37);
    CHECK(QFile::remove(fileFor(alice)));
    CHECK(waitFor([&] { return !dialog; }));
    CHECK(load(alice)->value("muted").toBool() && load(bob) == legacy);
    return 0;
}
} // namespace

int main(int argc, char **argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QApplication app(argc, argv);
    CHECK(QDir().mkpath(dir.filePath("audio-matrix-participants")));
    const auto helper = dir.filePath("effects");
    CHECK(put(helper, scanner) && QFile::setPermissions(helper, QFile::ReadOwner | QFile::ExeOwner));
    return clientChecks() || profileChecks() || pageChecks(helper);
}
