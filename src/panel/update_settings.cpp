#include "update_settings.h"

#include <QActionGroup>
#include <QDesktopServices>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>

namespace Updates {
Settings::Settings(Controller &controller, QWidget *parent) : QWidget(parent), controller(controller) {
    auto *layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setColumnStretch(0, 1);
    const auto &build = controller.build;
    auto *version = new QLabel("Audio Matrix  " + build.version + (build.local() ? " · Local build" : ""));
    version->setTextFormat(Qt::PlainText);
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    version->setObjectName("runningVersion");
    version->setToolTip(build.architecture + (build.glibc.isEmpty() ? QString{} : " · glibc " + build.glibc));
    layout->addWidget(version, 0, 0);
    check = new QPushButton("Check for updates");
    check->setObjectName("checkUpdates");
    check->setAutoDefault(false);
    layout->addWidget(check, 0, 1);
    connect(check, &QPushButton::clicked, &controller, &Controller::check);

    auto *options = new QPushButton("Options");
    options->setAccessibleName("Update options");
    options->setAutoDefault(false);
    auto *menu = new QMenu(options);
    options->setMenu(menu);
    layout->addWidget(options, 0, 2);
    menu->addSection("Release channel");
    auto *channels = new QActionGroup(menu);
    auto *stable = menu->addAction("Stable");
    beta = menu->addAction("Beta and stable");
    for (auto *channel : {stable, beta}) {
        channel->setCheckable(true);
        channels->addAction(channel);
    }
    (controller.beta() ? beta : stable)->setChecked(true);
    menu->addSeparator();
    daily = menu->addAction("Check every 24 hours");
    daily->setCheckable(true);
    daily->setChecked(controller.daily());
    daily->setEnabled(!build.local());
    if (build.local()) menu->addSection("Local build · manual checks only");

    message = new QLabel;
    message->setObjectName("updateStatus");
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    changes = new QLabel("<a style='color:inherit' href='changes'>View changelog ↗</a>");
    changes->setObjectName("updateChangelog");
    changes->setTextInteractionFlags(Qt::TextBrowserInteraction);
    connect(changes, &QLabel::linkActivated, this, [this] {
        const auto &release = this->controller.result().release;
        if (!release.tag.isEmpty()) QDesktopServices::openUrl(release.changelog());
    });
    layout->addWidget(message, 1, 0);
    layout->addWidget(changes, 1, 1, 1, 2, Qt::AlignRight);
    connect(&controller, &Controller::changed, this, &Settings::refresh);
    refresh();
}

void Settings::refresh() {
    const auto &result = controller.result();
    const bool available = !result.release.tag.isEmpty();
    check->setEnabled(!controller.checking());
    check->setText(controller.checking() ? "Checking…" : "Check for updates");
    message->setText(result.message);
    message->setStyleSheet(available && result.message.startsWith("Update ") ?
                               "color:#54dc98; font-weight:600" : "");
    message->setVisible(!result.message.isEmpty());
    changes->setVisible(available);
    changes->setToolTip(available ? result.release.changelog().toString() : QString{});
}

void Settings::focusCheck() { check->setFocus(); }

bool Settings::modified() const {
    return daily->isChecked() != controller.daily() || beta->isChecked() != controller.beta();
}

void Settings::save() { controller.setPreferences(daily->isChecked(), beta->isChecked()); }
}
