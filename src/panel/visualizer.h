#pragma once
#include "visual_settings.h"
#include "visual_history.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QChronoTimer>
#endif
#include <QSet>
#include <QWidget>

class AudioSession;
namespace Viz {
struct Source {
    QString id, label;
    int index;
    QStringList sends;
};
class View;
class Mpris;
class Page final : public QWidget {
  public:
    explicit Page(AudioSession *audio);
    ~Page() override;
    void setSources(QList<Source> available);
    void refreshTheme();
    void returnToTab();
    bool stepVisual(int direction);

  private:
    friend class View;
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool canStepVisual() const;
    void adjustCapture();
    void showView(bool full, QScreen *screen);
    void choose(int index, bool automatic = false);
    void setShuffle(bool enabled);
    void syncShuffle();
    void scheduleShuffle(bool immediate = false);
    void advanceShuffle();
    void changed(bool refresh = false);
    void updateSources(View *origin);
    void trackStyleChanged();
    void updateTracks();
    void present();
    void updateRate();
    void setRate(int fps);
    QPointer<AudioSession> audio;
    Mpris *players;
    Settings settings;
    History history;
    QList<Source> sources;
    QSet<int> offline;
    View *tab;
    View *detached = nullptr;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QChronoTimer refresh;
#else
    QTimer refresh;
#endif
    QTimer persist;
    QTimer shuffleTimer;
    ShuffleBag shuffleBag;
    double displayRate = 0, scheduledRate = 0;
    MeterPerformance performance;
    QElapsedTimer clock;
    double animation = 0;
    QString caption, warning;
    bool active = false;
};
} // namespace Viz
