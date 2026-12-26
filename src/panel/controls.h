#pragma once

#include <QKeySequence>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <functional>

class QWidget;
class QMenu;
class ControlDevices;
class ControlShortcuts;

// A callback is valid only while its strip exists. Bindings outlive callbacks.
// Stable action IDs, never strip indices or display names, cross the hardware boundary.
class Controls : public QObject {
    Q_OBJECT
  public:
    static Controls &instance();
    void addAction(QString id, QString label, std::function<void()> trigger,
                   std::function<bool()> checked = {}, std::function<void()> release = {});
    void addValue(QString id, QString label, int minimum, int maximum, int step, std::function<int()> read,
                  std::function<void(int)> write);
    void remove(QString id);
    void resetActions();
    bool hasBindings(QString idPrefix) const;
    void forgetBindings(QString idPrefix);
    bool dispatch(QString id);
    void attach(QWidget *widget, QString id);
    void attachMenu(QWidget *widget, QString id);
    void menu(QMenu &menu, QString id);
    void settings(QWidget *parent);
    void start(QWidget *mainWindow);

  private:
    friend class ControlShortcuts;
    friend class ControlDevices;
    friend class ControlTests;
    Controls();
    struct Action {
        QString label;
        std::function<void()> trigger;
        std::function<bool()> checked;
        std::function<void()> release;
        int min = 0, max = 1, step = 1;
        std::function<int()> read;
        std::function<void(int)> write;
        std::function<bool()> available;
        bool enabled() const { return !available || available(); }
    };
    QMap<QString, Action> actions;
    QSettings config;
    ControlShortcuts *keys;
    ControlDevices *devices;
    QTimer reconcile;
    bool started = false;

    bool step(const QString &id, int ticks);
    bool setValue(const QString &id, int value);
    void editKey(QWidget *parent, const QString &id);
    void addKeyMenu(QMenu &parent, const QString &id);
    QString setAutostart(bool enabled);
};
