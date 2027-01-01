#pragma once

#include "updates.h"
#include <QWidget>

class QAction;
class QLabel;
class QPushButton;

namespace Updates {
void bindUpdateButton(QPushButton *button, Controller &controller);

class Settings : public QWidget {
    Q_OBJECT
  public:
    Settings(Controller &controller, QWidget *parent);
    void save();
    bool modified() const;
    void focusCheck();

  signals:
    void restartRequested();

  private:
    void refresh();
    Controller &controller;
    QLabel *message, *changes, *readOnly;
    QPushButton *check, *action;
    QAction *daily, *beta, *downloads;
};
}
