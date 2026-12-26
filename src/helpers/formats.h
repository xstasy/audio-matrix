#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <algorithm>

namespace Matrix {
namespace Playback {
struct Format {
    int rate = 0, bits = 0;
    QString name;
    bool valid() const { return rate > 0 && bits > 0; }
};
using Formats = QMap<int, Format>;
Formats usbFormats(const QString &description, int channels);
Formats advertised(const QJsonArray &enumeration, int channels);
Format negotiated(const QJsonObject &format);
bool needsPcmOverride(const Format &desired, const Format &current, const QJsonArray &enumeration, int mix);
Format hardware(const QString &params);
int selectRate(const Formats &supported, int requested);
QString label(int hz);

struct Demand {
    int peak = 0;
    qint64 lastActive = 0;
    int update(int source, qint64 now) {
        if (source) {
            peak = std::max(peak, source);
            lastActive = now;
        } else if (now - lastActive >= 2000)
            peak = 0;
        return peak;
    }
};

struct Node {
    int id = -1;
    QString name, token, type;
    QJsonObject props, controls, format;
    QJsonArray enumeration;
    QJsonArray hardwareSettings;
    bool running = false;
    QMap<QString, int> inputs, outputs;
    int channels() const;
    int driver() const;
    bool application() const;
    bool unity(bool device) const;
    Formats capabilities() const;
    Format active() const;
    QString pcmPath() const;
};
struct Link {
    int id, source, target, from, to;
    bool passive;
};
struct Graph {
    QMap<int, Node> nodes;
    QList<Link> links;
    QMap<int, QString> ports;
    QMap<int, QSet<int>> upstream;
    explicit Graph(const QJsonArray &data);
    const Node *named(const QString &name) const;
    const Node *identified(const QString &token) const;
    QSet<int> sources(int sink) const;
    int demand(const QSet<int> &ancestors) const;
    bool connected(int from, int to) const;
};
QString reservationPath();
QJsonObject reservation();
bool reserved(const QString &name);
} // namespace Playback
int formatsCommand(const QStringList &args);
} // namespace Matrix
