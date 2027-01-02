#include "cue_download.h"
#include "../voice/onnx_bundle.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QNetworkReply>
#include <QProcess>
#include <cstdio>
#include <fcntl.h>
#include <linux/fs.h>

namespace cues {
namespace {
using namespace bundle;
QString destination() {
    return QString::fromStdString(directory().string());
}
const File &item(int index) {
    return index == 2 ? archive : files[index];
}
bool matches(const QByteArray &data, const File &file) {
    return size_t(data.size()) == file.size &&
           QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == file.sha256;
}
bool complete(QDir dir, bool verify) {
    for (auto &file : files) {
        QFileInfo info(dir.filePath(file.name));
        if (!info.isFile() || info.isSymLink() || info.size() != qint64(file.size))
            return false;
        if (verify) {
            QFile input(info.filePath());
            if (!input.open(QIODevice::ReadOnly) || !matches(input.readAll(), file))
                return false;
        }
    }
    return true;
}
QString url(int step) {
    if (step == 2)
        return "https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/"
               "onnxruntime-linux-x64-1.32.0.tgz";
    return QStringLiteral("https://huggingface.co/Lumonopolis/vocal-cues/resolve/"
                          "2f3e4fdd4921593e64946ae9ff274cd5a8046afc/vocal_cues_streaming_") +
           item(step).name;
}
} // namespace
Download::Download(QObject *parent, QString fixtures) : QObject(parent), source(std::move(fixtures)) {}
Download::~Download() {
    cancel();
}
Download *Download::shared() {
    static auto instance = new Download(QCoreApplication::instance());
    return instance;
}
bool Download::installed() {
    return revision() && complete(QDir(destination()), false);
}
QString Download::status() const {
    if (!active())
        return failure;
    return QString("Downloading %1 of 3 · %2%").arg(step + 1).arg(data.size() * 100 / item(step).size);
}
void Download::start() {
    if (active())
        return;
    failure.clear();
    step = 0;
    auto target = destination();
    auto parent = QFileInfo(target).absolutePath();
    if (target.isEmpty() || !QDir().mkpath(parent))
        return fail("Cannot create the model directory.");
    stage = std::make_unique<QTemporaryDir>(parent + "/.install-XXXXXX");
    if (!stage->isValid())
        return fail("Cannot stage the ONNX installation.");
    request();
}
void Download::cancel() {
    if (reply) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
        reply = nullptr;
    }
    data.clear();
    stage.reset();
}
void Download::fail(QString message) {
    failure = message;
    cancel();
}
void Download::read() {
    if (!reply)
        return;
    data += reply->readAll();
    if (size_t(data.size()) > item(step).size)
        fail("Download exceeded the published size.");
}
void Download::request() {
    auto address =
        source.isEmpty() ? QUrl(url(step)) : QUrl::fromLocalFile(QDir(source).filePath(item(step).name));
    QNetworkRequest req(address);
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    reply = network.get(req);
    reply->setReadBufferSize(256 * 1024);
    connect(reply, &QNetworkReply::readyRead, this, &Download::read);
    connect(reply, &QNetworkReply::finished, this, [this, current = reply] {
        if (reply != current)
            return;
        read();
        if (!reply)
            return;
        if (reply->error() != QNetworkReply::NoError)
            return fail(reply->errorString());
        reply->deleteLater();
        reply = nullptr;
        auto &file = item(step);
        if (!matches(data, file))
            return fail("Size or SHA-256 check failed.");
        QFile out(stage->filePath(file.name));
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.flush())
            return fail("Could not write ONNX files.");
        out.close();
        data.clear();
        if (step == 2)
            finish();
        else {
            ++step;
            request();
        }
    });
}
void Download::finish() {
    // The archive has already passed its pinned size and hash. Extract only
    // the runtime, provider and notices into an unpublished sibling directory.
    QProcess tar;
    tar.setWorkingDirectory(stage->path());
    QStringList args{"-xzf", "ort.tgz", "--strip-components=1", "--no-same-owner"};
    for (size_t i = 2; i < std::size(files); ++i)
        args << QString("onnxruntime-linux-x64-1.32.0/") + files[i].name;
    tar.start("tar", args);
    if (!tar.waitForFinished(10000) || tar.exitCode() != 0 || tar.exitStatus() != QProcess::NormalExit ||
        !QFile::remove(stage->filePath("ort.tgz")) || !complete(QDir(stage->path()), true))
        return fail("Could not unpack or verify ONNX Runtime.");
    const auto from = QFile::encodeName(stage->path()), to = QFile::encodeName(destination());
    if (QFileInfo::exists(destination())) {
        if (renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_EXCHANGE))
            return fail("Could not replace the ONNX installation.");
    } else {
        if (::rename(from, to))
            return fail("Could not install ONNX Runtime.");
        stage->setAutoRemove(false);
    }
    stage.reset();
}
} // namespace cues
