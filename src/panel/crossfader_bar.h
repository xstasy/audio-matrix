#pragma once

#include <QHBoxLayout>
#include <QWidget>

// Battery indicators share the row with the fixed-size ChatMix controls.
class CrossfaderBar : public QWidget {
    QHBoxLayout *row = new QHBoxLayout(this);
    QList<QWidget *> controls;

  public:
    CrossfaderBar() { row->setContentsMargins(0, 0, 0, 0); }

    void addControl(QWidget *control) {
        controls.append(control);
        row->addWidget(control);
    }
    void addIndicator(QWidget *indicator) { row->addWidget(indicator); }

    int widthFor(bool showControls) const {
        int total = 0;
        for (int i = 0; i < row->count(); ++i) {
            auto *item = row->itemAt(i)->widget();
            if (controls.contains(item) ? !showControls : item->isHidden()) continue;
            if (total) total += row->spacing();
            total += item->minimumWidth();
        }
        return total;
    }

    void showControls(bool visible) {
        for (auto *control : controls) control->setVisible(visible);
        setVisible(visible || widthFor(false) > 0);
    }
};
