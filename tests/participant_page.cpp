#include "participant_page.h"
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

int pageChecks(const QString &helper) {
    std::unique_ptr<QWidget> page(participantPage(helper));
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
    tabs->setCurrentIndex(1);
    auto *eq = tabs->findChild<QGroupBox *>("eq");
    CHECK(eq && !eq->isChecked());
    eq->setChecked(true);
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
    const auto settings = load(alice);
    CHECK(settings && settings->value("gate").toBool() && settings->value("eq").toBool());
    CHECK(settings->value("muted").toBool() && load(bob) == defaults());
    auto effects = settings->value("plugins").toArray();
    CHECK(effects.size() == 2 && effects.at(0).toObject()["id"] == "ladspa:test");
    auto previous = effects.at(1).toObject();
    CHECK(previous["id"] == "lv2:test" && !previous["enabled"].toBool());
    auto params = previous["params"].toObject();
    CHECK(params["threshold"].toDouble() == -14 && params["enabled"].toDouble(-1) == 0 &&
          params["mode"].toDouble() == 1);
    CHECK(QFile::remove(fileFor(alice)));
    CHECK(waitFor([&] { return !page->findChild<QWidget *>("caller_" + alice); }));
    CHECK(announce(alice, "NewName", "Missing effect"));
    CHECK(waitFor([&] { return hasText(page.get(), "NewName") && hasText(page.get(), "Missing effect"); }));
    auto *returned = page->findChild<QWidget *>("caller_" + alice);
    CHECK(returned && returned->findChild<QPushButton *>("mute")->isChecked());
    returned->findChild<QPushButton *>("effects")->click();
    auto *restored = page->findChild<QListWidget *>("pluginChain");
    CHECK(restored && restored->count() == 2 && restored->item(1)->checkState() == Qt::Unchecked);
    CHECK(load(alice) == settings);
    CHECK(announce("3", "Broken"));
    CHECK(waitFor([&] { return hasText(page.get(), "Can’t read the saved settings."); }));
    CHECK(!load("3"));
    return 0;
}
} // namespace

int main(int argc, char **argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
    QApplication app(argc, argv);
    CHECK(QDir().mkpath(dir.filePath("audio-matrix-participants")));
    const auto helper = dir.filePath("effects");
    CHECK(put(helper, scanner) && QFile::setPermissions(helper, QFile::ReadOwner | QFile::ExeOwner));
    return profileChecks() || pageChecks(helper);
}
