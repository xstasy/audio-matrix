#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <array>
#include <optional>

class QProcess;

struct MicSwitch {
    std::optional<bool> position;
    // Only an observed release on the *same* connection can clear software mute.
    std::optional<bool> update(std::optional<bool> next) {
        auto old = position;
        position = next;
        if (!next || next == old || (!old && !*next)) return {};
        return next;
    }
};

struct HeadsetRoutes {
    std::array<int, 2> output{-1, -1};
    int input = -1;
    QString inputName;
    static HeadsetRoutes resolve(const QMap<QString, int> &hardware, const QString &a0, const QString &a1);
};

class HeadsetMonitor : public QObject {
    Q_OBJECT
  public:
    HeadsetMonitor();
    ~HeadsetMonitor() override;
    void select(const HeadsetRoutes &next);
    void setWindowVisible(bool visible);
    QJsonObject battery(int slot) const;
    bool locked() const { return mic.position.value_or(false); }
  signals:
    void batteryChanged();
    void switchChanged(bool muted);
    void switchLost();
  private:
    struct Reader {
        QProcess *process = nullptr;
        QElapsedTimer activity;
        QJsonObject status;
        bool microphone = false, visible = false, unsupported = false;
    };
    void reconcile();
    void stop(int card);
    void receive(int card, const QJsonObject &data);
    void launch(int card, Reader &reader);
    void clearSwitch();
    HeadsetRoutes routes;
    QMap<int, Reader> readers;
    MicSwitch mic;
    bool visible = false;
    QTimer timer;
};
