#pragma once
#include "visual_settings.h"
#include "visual_history.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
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
class Page final : public QWidget {
  public:
    explicit Page(AudioSession *audio);
    ~Page() override;
    void setSources(QList<Source> available);
    void refreshTheme();
    void returnToTab();

  private:
    friend class View;
    void adjustCapture();
    void showView(bool full, QScreen *screen);
    void choose(int index);
    void changed(bool refresh = false);
    void updateSources(View *origin);
    void present();
    QPointer<AudioSession> audio;
    Settings settings;
    History history;
    QList<Source> sources;
    QSet<int> offline;
    View *tab;
    View *detached = nullptr;
    QTimer refresh, persist;
    QElapsedTimer clock;
    double animation = 0;
    QString caption, warning;
    bool active = false;
};
} // namespace Viz
