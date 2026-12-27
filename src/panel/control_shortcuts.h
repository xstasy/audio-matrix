#pragma once

#include "controls.h"
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QSet>

class PortalSession;

class ControlShortcuts : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.xstasy.AudioMatrix")
  public:
    ControlShortcuts(Controls &controls);
    ~ControlShortcuts() override;
    void start();
    void refresh();
    void forget(const QString &id);
    QString display(const QString &id) const;
    QString backendName() const;
    QKeySequence shortcut(const QString &id) const;
    QString assign(const QString &id, QKeySequence seq, QWidget *parent);
    QString conflict(const QString &id, const QKeySequence &seq) const;
    bool gnome() const { return backend == Gnome; }
    bool editing = false;
    static QString triggerName(const QKeySequence &key, bool gtk);
    static QKeySequence gtkSequence(QString accelerator);

  public slots:
    bool Trigger(QString id);

  private:
    friend class ControlTests;
    friend class PortalSession;
    enum Backend { Local, Kde, Gnome, Portal } backend = Local;
    Controls &c;
    QMap<QString, QStringList> kdeActions;
    QString kdeComponentPath;
    bool kdeOnline = false, kdeModernSignals = false;
    QMap<QString, QString> actual, warnings;
    QMap<int, QString> held;
    QSet<QString> initialized;
    PortalSession *session = nullptr;
    QDBusConnection dbus{QString{}};
    QTimer checkDesktop;
    QString testId;
    bool testPassed = false;
    QString gnomeBind(const QString &id, const QKeySequence &seq, QWidget *parent);
    void startKde();
    bool watchKdeComponent();
    QString kdeConflict(const QString &id, const QKeySequence &seq) const;
    QString kdeBind(const QString &id, const QKeySequence &seq, bool startup);
    QString portalBind(const QString &id, const QKeySequence &seq, QWidget *parent);
    void remember(const QString &id, const QKeySequence &seq);
    bool eventFilter(QObject *object, QEvent *event) override;
    void keyEvent(const QString &id, bool pressed);

  private slots:
    void kdeKeyEvent(const QDBusMessage &message);
    void kdeBindingChanged(const QDBusMessage &message);
};
