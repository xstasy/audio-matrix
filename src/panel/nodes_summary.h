#pragma once
#include "nodes_graph.h"
#include "nodes_meter.h"
#include <QElapsedTimer>
#include <QWidget>

class AudioSession;
class QAbstractButton;
namespace Nodes {
class Summary : public QWidget {
    Q_OBJECT
  public:
    explicit Summary(AudioSession *, QWidget *parent);
    void sync(const Layout &, int bus, bool pinned, const Cable &selected, bool busy);
    void place(QRect rect, bool compact);

  signals:
    void pinChanged(bool);
    void destinationClicked(int slot);

  private:
    void paintEvent(QPaintEvent *) override;
    void hideEvent(QHideEvent *) override;
    void refreshMeters();
    void clearMeters();
    void positionButtons();
    QRectF area(int index) const;
    double scale() const;
    struct Destination {
        QAbstractButton *button = nullptr;
        Node output;
        SendMeter reader;
        int bars = -1;
    };
    std::array<Destination, 3> destinations;
    QAbstractButton *pin;
    QElapsedTimer clock;
    Node bus;
    int count = 0, selectedSlot = -1;
    bool compact = false;
};
} // namespace Nodes
