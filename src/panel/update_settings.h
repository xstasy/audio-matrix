#pragma once

#include "updates.h"
#include <QWidget>

class QAction;
class QLabel;
class QPushButton;

namespace Updates {
void bindUpdateButton(QPushButton *button, Controller &controller);

class Settings : public QWidget {
  public:
    Settings(Controller &controller, QWidget *parent);
    void save();
    bool modified() const;
    void focusCheck();

  private:
    void refresh();
    Controller &controller;
    QLabel *message, *changes, *readOnly;
    QPushButton *check, *action;
    QAction *daily, *beta, *downloads;
};
}
