#pragma once
#include "audio_session.h"
#include "music_cues.h"
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>

// Separate from the command socket. One analyzer per requested view of the buses.
class VisualServer : public QObject {
  public:
    explicit VisualServer(AudioSession &session, const QString &path = {});
    ~VisualServer() override;
    static qint64 now();

  private:
    struct Stream {
        Viz::Audio audio;
        std::unique_ptr<MusicCues> cues;
        qint64 sequence = 0, beats = 0;
        float phase = 0;
        void reset();
    };
    struct Subscriber {
        int source = 0;
        QSet<QString> feeds;
    };
    AudioSession &session;
    QLocalServer listener;
    QTimer timer;
    QHash<QLocalSocket *, Subscriber> clients;
    std::array<Stream, 3> streams;
    bool sharing = false;
    void setSharing(bool enabled);
    void accept();
    void subscribe(QLocalSocket *client);
    void refresh();
    void publish();
    void reset(int bus);
};
