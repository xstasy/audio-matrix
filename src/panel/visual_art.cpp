#include "visual_art.h"
#include <QBuffer>
#include <QEventLoop>
#include <QFile>
#include <QHostInfo>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Viz {
namespace {
constexpr int maxBytes = 8 * 1024 * 1024;

QByteArray localFile(const QUrl &url) {
    const auto path = QFile::encodeName(url.toLocalFile());
    if (!url.authority().isEmpty() || !path.startsWith('/') || path.contains('\0'))
        return {};
    // Open nonblocking first, then check the actual descriptor to exclude pipes and devices.
    const int fd = ::open(path.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
    if (fd < 0)
        return {};
    QFile file;
    if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return {};
    }
    struct stat st{};
    if (::fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > maxBytes)
        return {};
    return file.read(maxBytes + 1);
}

QByteArray inlineData(const QUrl &url) {
    auto data = url.path(QUrl::FullyEncoded).toLatin1();
    const auto comma = data.indexOf(',');
    if (comma < 0 || comma > 128 || data.size() > 3 * maxBytes)
        return {};
    const auto header = data.left(comma).toLower();
    if (!header.startsWith("image/"))
        return {};
    data = QByteArray::fromPercentEncoding(data.mid(comma + 1));
    return header.endsWith(";base64") ? QByteArray::fromBase64(data, QByteArray::AbortOnBase64DecodingErrors)
                                      : data;
}

bool publicAddress(const QHostAddress &ip) {
    if (!ip.isGlobal() || QNetworkInterface::allAddresses().contains(ip))
        return false;
    if (ip.protocol() == QAbstractSocket::IPv6Protocol)
        return ip.isInSubnet(QHostAddress("2000::"), 3) && !ip.isInSubnet(QHostAddress("2001::"), 23) &&
               !ip.isInSubnet(QHostAddress("2001:db8::"), 32) && !ip.isInSubnet(QHostAddress("2002::"), 16);
    // Older Qt versions count private, shared and special-use IPv4 ranges as global.
    for (auto block : {"0.0.0.0/8", "10.0.0.0/8", "100.64.0.0/10", "127.0.0.0/8", "169.254.0.0/16",
                       "172.16.0.0/12", "192.0.0.0/24", "192.0.2.0/24", "192.88.99.0/24", "192.168.0.0/16",
                       "198.18.0.0/15", "198.51.100.0/24", "203.0.113.0/24", "224.0.0.0/3"})
        if (ip.isInSubnet(QHostAddress::parseSubnet(block)))
            return false;
    return true;
}

QByteArray download(QUrl url, QPromise<QImage> &job) {
    const auto host = QUrl::toAce(url.host());
    if (url.port(443) != 443 || url.authority().contains('@') || !host.contains('.') ||
        host.endsWith('.') || host.endsWith(".local") || host.endsWith(".localhost") ||
        !QHostAddress(url.host()).isNull())
        return {};

    QByteArray data;
    QNetworkAccessManager network;
    network.setProxy(QNetworkProxy::NoProxy);
    QEventLoop loop;
    QTimer::singleShot(7000, &loop, &QEventLoop::quit);
    QFutureWatcher<QImage> cancellation;
    QObject::connect(&cancellation, &QFutureWatcher<QImage>::canceled, &loop, &QEventLoop::quit);
    cancellation.setFuture(job.future());
    const int lookup = QHostInfo::lookupHost(host, &loop, [&](const QHostInfo &info) {
        const auto addresses = info.addresses();
        auto address = std::find_if(addresses.cbegin(), addresses.cend(), publicAddress);
        if (address == addresses.cend() || job.isCanceled())
            return loop.quit();

        // Pin the checked address while retaining the original TLS identity and HTTP host.
        url.setHost(address->toString());
        QNetworkRequest request(url);
        request.setPeerVerifyName(host);
        request.setRawHeader("Host", host);
        request.setRawHeader("Accept-Encoding", "identity");
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        auto *reply = network.get(request);
        reply->setReadBufferSize(maxBytes + 1);
        QObject::connect(reply, &QNetworkReply::readyRead, &loop, [reply, &loop] {
            if (reply->bytesAvailable() > maxBytes)
                loop.quit();
        });
        QObject::connect(reply, &QNetworkReply::finished, &loop, [&, reply] {
            if (reply->error() == QNetworkReply::NoError &&
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200 &&
                reply->bytesAvailable() <= maxBytes)
                data = reply->readAll();
            loop.quit();
        });
    });
    if (!job.isCanceled())
        loop.exec();
    QHostInfo::abortHostLookup(lookup);
    return data;
}

QImage decode(QByteArray data) {
    if (data.isEmpty() || data.size() > maxBytes)
        return {};
    // Select only raster codecs by magic bytes. Never let an SVG reach a plugin.
    QByteArray format;
    if (data.startsWith("\x89PNG\r\n\x1a\n"))
        format = "png";
    else if (data.startsWith("\xff\xd8\xff"))
        format = "jpeg";
    else if (data.startsWith("RIFF") && data.mid(8, 4) == "WEBP")
        format = "webp";
    else if (data.startsWith("GIF87a") || data.startsWith("GIF89a"))
        format = "gif";
    else
        return {};
    QBuffer buffer(&data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, format);
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (size.isEmpty() || size.width() > 8192 || size.height() > 8192 ||
        qint64(size.width()) * size.height() > 16 * 1024 * 1024)
        return {};
    if (size.width() > 384 || size.height() > 384)
        reader.setScaledSize(size.scaled(384, 384, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
    return reader.read();
}
} // namespace

CoverArt::CoverArt(QObject *parent) : QObject(parent) {
    connect(&worker, &QFutureWatcher<QImage>::finished, this, [this] {
        const bool stale = worker.isCanceled() || loading != requested;
        loading.clear();
        if (stale)
            return start();
        cover = worker.result();
        if (!cover.isNull())
            emit changed();
    });
}

CoverArt::~CoverArt() { worker.cancel(); }

void CoverArt::setUrl(const QUrl &url) {
    if (requested == url)
        return;
    requested = url;
    // Coalesce rapid track changes into one pending URL behind the active job.
    if (loading.isEmpty())
        start();
    else
        worker.cancel();
    if (!cover.isNull()) {
        cover = {};
        emit changed();
    }
}

void CoverArt::start() {
    if (!requested.isValid() || requested.isEmpty())
        return;
    loading = requested;
    worker.setFuture(QtConcurrent::run([url = loading](QPromise<QImage> &job) {
        QByteArray bytes;
        if (url.isLocalFile())
            bytes = localFile(url);
        else if (url.scheme() == "data")
            bytes = inlineData(url);
        else if (url.scheme() == "https")
            bytes = download(url, job);
        if (!job.isCanceled())
            job.addResult(decode(std::move(bytes)));
    }));
}
} // namespace Viz
