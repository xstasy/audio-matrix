#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <functional>
#include <memory>

class DeepFilterDownload : public QObject {
public:
    explicit DeepFilterDownload(QObject *parent) : QObject(parent) {}
    ~DeepFilterDownload() override { reset(); }

    static bool supported() {
#if defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
        return true;
#else
        return false;
#endif
    }

    bool installed() const { return QFileInfo(path).isFile(); }
    bool active() const { return reply != nullptr; }
    QString error() const { return errorMessage; }
    std::function<void()> changed;

    void start() {
        if (active() || installed() || !supported())
            return;
        errorMessage.clear();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
            fail("Could not create the DeepFilterNet install directory.");
            return;
        }
        file = std::make_unique<QSaveFile>(path);
        if (!file->open(QIODevice::WriteOnly)) {
            fail(file->errorString());
            return;
        }

        hash.reset();
        downloaded = 0;
        QNetworkRequest request(QUrl(QStringLiteral(
            "https://github.com/Rikorose/DeepFilterNet/releases/download/v0.5.6/"
            "libdeep_filter_ladspa-0.5.6-x86_64-unknown-linux-gnu.so")));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setTransferTimeout(30000);
        reply = network.get(request);
        reply->setReadBufferSize(256 * 1024);
        auto *requestReply = reply;
        connect(requestReply, &QNetworkReply::readyRead, this, [this] { read(); });
        connect(requestReply, &QNetworkReply::finished, this, [this, requestReply] {
            if (reply != requestReply)
                return;
            read();
            if (reply != requestReply)
                return;
            if (reply->error() != QNetworkReply::NoError) {
                fail(reply->errorString());
                return;
            }
            if (downloaded != bytes || hash.result().toHex() !=
                "2ca3205c2911d389604a826a240e745597d50252b5cab81c8248252b335e2236") {
                fail("The download did not match the official DeepFilterNet plugin.");
                return;
            }
            if (!file->commit()) {
                fail(file->errorString());
                return;
            }
            reset();
            notify();
        });
        notify();
    }

    void cancel() {
        reset();
        errorMessage.clear();
        notify();
    }

private:
    static QString installPath() {
        const auto configured = qEnvironmentVariable("AUDIO_MATRIX_DEEP_PATH");
        if (!configured.isEmpty())
            return configured;
        QDir dir(QCoreApplication::applicationDirPath());
        do {
            if (dir.exists("lv2/voice.lv2/manifest.ttl"))
                return dir.filePath("lv2/voice.lv2/deep.so");
        } while (!dir.isRoot() && dir.cdUp());
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
               "/audio-matrix/appimage/deep.so";
    }

    void read() {
        const auto chunk = reply->readAll();
        downloaded += chunk.size();
        if (downloaded > bytes) {
            fail("The DeepFilterNet download was larger than expected.");
            return;
        }
        if (file->write(chunk) != chunk.size()) {
            fail(file->errorString());
            return;
        }
        hash.addData(chunk);
    }

    void fail(const QString &message) {
        reset();
        errorMessage = message;
        notify();
    }

    void notify() {
        if (changed)
            changed();
    }

    void reset() {
        if (reply) {
            auto *old = reply;
            reply = nullptr;
            disconnect(old, nullptr, this, nullptr);
            if (!old->isFinished())
                old->abort();
            old->deleteLater();
        }
        file.reset();
    }

    static constexpr qint64 bytes = 52711472;
    const QString path = installPath();
    QString errorMessage;
    QNetworkAccessManager network;
    QNetworkReply *reply = nullptr;
    std::unique_ptr<QSaveFile> file;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    qint64 downloaded = 0;
};
