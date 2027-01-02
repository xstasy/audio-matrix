#include "update_settings.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QPainter>
#include "navigation_icons.h"

namespace Updates {
void activateUpdatedAudio(QWidget *parent) {
    auto *process = new QProcess(parent);
    const auto warn = [parent] {
        QMessageBox::warning(parent, "Audio Matrix updated",
                             "The update was installed, but the audio services could not be restarted. "
                             "Check your user services or reboot after finishing any calls.");
    };
    QObject::connect(process, &QProcess::errorOccurred, parent, [process, warn](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            warn();
        }
    });
    QObject::connect(process, &QProcess::finished, parent, [process, warn](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (code || status != QProcess::NormalExit) warn();
    });
    process->start(QCoreApplication::applicationDirPath() + "/audio-matrix-helper", {"restart-updated-audio"});
}

void bindUpdateButton(QPushButton *button, Controller &controller) {
    const auto size = NavigationIcons::size;
    QPixmap icon(size * 2);
    icon.setDevicePixelRatio(2);
    icon.fill(Qt::transparent);
    QPainter p(&icon);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#54dc98"), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawArc(QRectF(3, 3.5, 18, 18), 122 * 16, 296 * 16);
    p.drawLine(QPointF(12, 2.5), QPointF(12, 14.5));
    p.drawPolyline(QPolygonF{{8, 10.5}, {12, 14.5}, {16, 10.5}});
    p.end();
    button->setIcon(icon);
    const auto refresh = [button, &controller] {
        const auto &tag = controller.result().release.tag;
        const auto hint = "Update " + tag + " available · Open Settings";
        button->setAccessibleName(hint);
        button->setToolTip(hint);
        button->setVisible(!tag.isEmpty());
    };
    QObject::connect(&controller, &Controller::changed, button, refresh);
    refresh();
}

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
    downloads = menu->addAction("Download updates automatically");
    downloads->setCheckable(true);
    downloads->setChecked(controller.autoDownload());
    downloads->setEnabled(controller.canDownload());
    if (build.local()) menu->addSection("Local build · manual checks only");

    message = new QLabel;
    message->setObjectName("updateStatus");
    message->setTextFormat(Qt::PlainText);
    message->setWordWrap(true);
    changes = new QLabel("<a style='color:#c0d6ff' href='changes'>View changelog ↗</a>");
    changes->setObjectName("updateChangelog");
    changes->setTextInteractionFlags(Qt::TextBrowserInteraction);
    connect(changes, &QLabel::linkActivated, this, [this] {
        const auto &release = this->controller.result().release;
        if (!release.tag.isEmpty()) QDesktopServices::openUrl(release.changelog());
    });
    layout->addWidget(message, 1, 0);
    layout->addWidget(changes, 1, 1, Qt::AlignCenter);
    action = new QPushButton("Download");
    action->setObjectName("downloadUpdate");
    action->setAutoDefault(false);
    layout->addWidget(action, 1, 2);
    connect(action, &QPushButton::clicked, this, [this] {
        if (this->controller.ready()) emit restartRequested();
        else this->controller.download();
    });
    readOnly = new QLabel("To download updates, open a writable installation from the applications menu.");
    readOnly->setWordWrap(true);
    layout->addWidget(readOnly, 2, 0, 1, 3);
    restartAudio = new QCheckBox("Restart audio and Fluxer voices with this update (brief pause)");
    restartAudio->setObjectName("restartUpdateAudio");
    restartAudio->setToolTip("Uncheck during a call to keep audio running. New filters will load when the services next start.");
    layout->addWidget(restartAudio, 3, 0, 1, 3);
    connect(restartAudio, &QCheckBox::clicked, &controller, &Controller::setRestartAudio);
    connect(&controller, &Controller::changed, this, &Settings::refresh);
    refresh();
}

void Settings::refresh() {
    const auto &result = controller.result();
    const bool available = !result.release.tag.isEmpty();
    check->setEnabled(!controller.checking() && !controller.downloading());
    check->setText(controller.checking() ? "Checking…" : "Check for updates");
    message->setText(result.message);
    message->setStyleSheet(available && result.message.startsWith("Update ") ?
                               "color:#54dc98; font-weight:600" : "");
    message->setVisible(!result.message.isEmpty());
    changes->setVisible(available);
    changes->setToolTip(available ? result.release.changelog().toString() : QString{});
    const bool writable = controller.canDownload();
    action->setText(controller.ready() ? "Restart to Update" : "Download");
    action->setVisible(available && writable && !controller.downloading());
    action->setEnabled(!controller.checking());
    restartAudio->setChecked(controller.restartAudio());
    restartAudio->setVisible(controller.ready() && writable);
    readOnly->setVisible(available && !controller.build.local() && !writable);
}

void Settings::focusCheck() { (action->isHidden() ? check : action)->setFocus(); }

bool Settings::modified() const {
    return daily->isChecked() != controller.daily() || beta->isChecked() != controller.beta() ||
           downloads->isChecked() != controller.autoDownload();
}

void Settings::save() {
    controller.setPreferences(daily->isChecked(), beta->isChecked(), downloads->isChecked());
}
}
