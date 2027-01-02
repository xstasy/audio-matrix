#include "updates.h"
#include "update_package.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QVersionNumber>
#include <gnu/libc-version.h>
#include <optional>

namespace Updates {
namespace {
constexpr auto repository = "https://github.com/xstasy/audio-matrix/";
constexpr qint64 day = 24 * 60 * 60;

struct Version {
    QVersionNumber core;
    int phase, revision;

    bool operator<(const Version &other) const {
        return std::tie(core, phase, revision) < std::tie(other.core, other.phase, other.revision);
    }
};

std::optional<Version> parse(QString tag, bool local = false) {
    // git describe adds a distance and hash to the last tag on development builds.
    if (local) tag.remove(QRegularExpression(R"((?:-\d+-g[0-9a-f]+)?(?:-dirty)?$)"));
    static const QRegularExpression pattern(
        R"(^v([0-9]{1,8}\.[0-9]{1,8}\.[0-9]{1,8})(?:-(alpha|beta|rc)\.([0-9]{1,8}))?\z)");
    const auto match = pattern.match(tag);
    if (!match.hasMatch()) return {};
    const QStringList phases{"alpha", "beta", "rc", ""};
    return Version{QVersionNumber::fromString(match.captured(1)),
                   int(phases.indexOf(match.captured(2))), match.captured(3).toInt()};
}
}

QUrl Release::changelog() const { return QUrl(repository + QString("blob/") + tag + "/CHANGELOG.md"); }
QUrl Release::asset(const QString &suffix) const {
    return QUrl(repository + QString("releases/download/") + tag + "/" + image + suffix);
}

bool compatible(const Release &release, const Build &build, bool includeBeta) {
    const auto from = parse(build.version, build.local());
    const auto to = parse(release.tag);
    if (!from || !to || !(*from < *to) || (to->phase < 3) != release.beta || (release.beta && !includeBeta))
        return false;
    const auto prefix = "Audio-Matrix-" + release.tag + "-" + build.architecture + "-glibc";
    if (!release.image.startsWith(prefix)) return false;
    static const QRegularExpression suffix(R"(^([0-9]{1,3}\.[0-9]{1,3})\.AppImage\z)");
    const auto match = suffix.match(release.image.mid(prefix.size()));
    const auto host = QVersionNumber::fromString(QString::fromLatin1(gnu_get_libc_version()));
    return match.hasMatch() && QVersionNumber::fromString(match.captured(1)) <= host;
}

Result selectRelease(const QByteArray &response, const Build &build, bool includeBeta) {
    auto current = parse(build.version, build.local());
    if (!current) return {{}, "This build has no comparable version tag."};
    const auto json = QJsonDocument::fromJson(response);
    if (!json.isArray()) return {{}, "Invalid response from GitHub. Try again."};
    Release best;
    bool recognized = false, incompatible = false;
    for (auto item : json.array()) {
        const auto release = item.toObject();
        const auto tag = release["tag_name"].toString();
        auto version = parse(tag);
        if (!version || release["draft"].toBool(true)) continue;
        const bool beta = version->phase < 3;
        if (release["prerelease"].toBool(!beta) != beta || (beta && !includeBeta)) continue;
        recognized = true;
        if (!(*current < *version)) continue;
        bool found = false;
        for (auto entry : release["assets"].toArray()) {
            const auto name = entry.toObject()["name"].toString();
            if (!compatible({tag, name, beta}, build, includeBeta)) continue;
            best = {tag, name, beta};
            current = version;
            found = true;
            break;
        }
        if (!found) incompatible = true;
    }
    if (!best.tag.isEmpty()) return {best, "Update " + best.tag + " available"};
    if (!recognized) return {{}, "No releases found for this channel."};
    if (incompatible) return {{}, "No compatible update for this build."};
    return {{}, "You’re up to date"};
}

Controller::Controller(QObject *parent, Build current, QNetworkAccessManager *manager)
    : QObject(parent), build(std::move(current)), network(manager ? manager : new QNetworkAccessManager(this)),
      original(build.local() ? QByteArray{} : imageIdentity()) {
    timer.setSingleShot(true);
    latest.message = QSettings("LocalAudio", "Updates").value("lastError").toString();
    connect(&timer, &QTimer::timeout, this, &Controller::check);
    schedule();
}

Controller::~Controller() = default;

bool Controller::daily() const {
    return !build.local() && QSettings("LocalAudio", "Updates").value("daily", true).toBool();
}

bool Controller::beta() const {
    return QSettings("LocalAudio", "Updates").value("beta", false).toBool();
}

bool Controller::canDownload() const {
    return !original.isEmpty() && original == imageIdentity();
}

bool Controller::autoDownload() const {
    return canDownload() && QSettings("LocalAudio", "Updates").value("download", false).toBool();
}

void Controller::setPreferences(bool automaticChecks, bool includeBeta, bool downloads) {
    QSettings prefs("LocalAudio", "Updates");
    if (!build.local()) prefs.setValue("daily", automaticChecks);
    if (canDownload()) prefs.setValue("download", downloads);
    if (includeBeta != beta()) {
        prefs.setValue("beta", includeBeta);
        prefs.remove("lastCheck");
        if (!ready() || !compatible(staged->package.release, build, includeBeta)) {
            latest = {};
            if (transfer) transfer->requestInterruption();
            else staged.reset();
        }
        emit changed();
    }
    schedule();
}

void Controller::schedule() {
    timer.stop();
    if (!daily() || pending || fetchingPackage) return;
    const auto last = QSettings("LocalAudio", "Updates").value("lastCheck").toLongLong();
    const auto elapsed = QDateTime::currentSecsSinceEpoch() - last;
    timer.setTimerType(Qt::PreciseTimer);
    timer.start(int(qBound<qint64>(15, day - elapsed, day)) * 1000);
}

void Controller::fetch(const QUrl &url, std::function<void(QByteArray, QString)> finished) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Audio-Matrix/" + build.version);
    request.setTransferTimeout(30000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    auto *reply = network->get(request);
    constexpr auto limit = 4 * 1024 * 1024;
    connect(reply, &QIODevice::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > limit) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, finished = std::move(finished)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 403 || status == 429) finished({}, "GitHub request limit reached. Try again later.");
        else if (reply->error() != QNetworkReply::NoError || status != 200 || reply->bytesAvailable() > limit)
            finished({}, "Could not reach the update service. Try again.");
        else finished(reply->readAll(), {});
    });
}

void Controller::check() {
    if (pending || fetchingPackage) return;
    timer.stop();
    pending = true;
    QSettings("LocalAudio", "Updates").remove("lastError");
    const bool includeBeta = beta();
    if (!build.local()) QSettings("LocalAudio", "Updates").setValue("lastCheck", QDateTime::currentSecsSinceEpoch());
    emit changed();
    fetch(QUrl("https://api.github.com/repos/xstasy/audio-matrix/releases?per_page=50"),
          [this, includeBeta](const QByteArray &data, const QString &error) {
        pending = false;
        if (includeBeta == beta()) {
            if (error.isEmpty()) {
                latest = selectRelease(data, build, includeBeta);
                if (staged && staged->package.release.image != latest.release.image) staged.reset();
                if (!latest.release.image.isEmpty() && !ready() && autoDownload()) {
                    download();
                    return;
                }
            } else latest.message = error;
        }
        schedule();
        emit changed();
    });
}

void Controller::download() {
    const auto release = latest.release;
    if (pending || staged || fetchingPackage || release.image.isEmpty() || !canDownload()) return;
    timer.stop();
    fetchingPackage = true;
    latest.message = "Verifying update instructions…";
    emit changed();
    fetch(release.asset(".update"), [this, release](const QByteArray &data, const QString &error) {
        if (release.image != latest.release.image) return finishDownload({});
        if (!error.isEmpty()) return finishDownload(error);
        auto package = verifyPackage(data, build, beta());
        if (!package || package->release.image != release.image)
            return finishDownload("Could not verify the release signature or target.");
        if (!canDownload()) return finishDownload("The installed copy has changed. Reopen Audio Matrix.");
        staged = std::make_unique<Installation>(std::move(*package), original);
        if (!staged->directory.isValid()) return finishDownload("Cannot write the update folder.");
        const auto updater = QCoreApplication::applicationDirPath() + "/../libexec/appimageupdatetool.AppImage";
        transfer = std::make_unique<Transfer>(staged->package, managedImage(), staged->directory.path(),
                                              updater, release.asset());
        connect(transfer.get(), &Transfer::progress, this, [this](int percent) {
            if (latest.release.image.isEmpty()) return;
            latest.message = QString("Downloading %1 · %2%").arg(latest.release.tag).arg(percent);
            emit changed();
        });
        connect(transfer.get(), &QThread::finished, this, [this] {
            const auto error = transfer->error;
            transfer.release()->deleteLater();
            finishDownload(error);
        });
        latest.message = "Downloading " + release.tag + "…";
        transfer->start();
        emit changed();
    });
}

void Controller::finishDownload(const QString &error) {
    fetchingPackage = false;
    if (latest.release.image.isEmpty() || !error.isEmpty()) staged.reset();
    if (staged) latest.message = "Update " + latest.release.tag + " verified";
    else if (!latest.release.image.isEmpty()) latest.message = error;
    schedule();
    emit changed();
}

bool Controller::restartAudio() const {
    return !staged || staged->restartAudio;
}

void Controller::setRestartAudio(bool enabled) {
    if (ready()) staged->restartAudio = enabled;
}

std::unique_ptr<Installation> Controller::takeInstallation() {
    if (!ready() || pending || !canDownload() || !compatible(staged->package.release, build, beta())) return {};
    timer.stop();
    return std::move(staged);
}
}
