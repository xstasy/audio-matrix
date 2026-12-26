#pragma once

#include "nodes_graph.h"
#include <QIcon>
#include <QPainterPath>
#include <QWidget>
#include <array>

class AudioSession;
namespace Nodes {
class Canvas : public QWidget {
    Q_OBJECT
  public:
    explicit Canvas(AudioSession *session, QWidget *parent = nullptr);
    void setLayoutData(Layout layout);
    void search(const QString &text);
    void nextMatch();
    void zoom(double ratio, QPointF center);
    void actualSize() { zoom(1. / scale, rect().center()); }
    void fit();
    void resetLayout();
    void disconnectSelection();
    void cancel();
    void setBusy(bool busy);

  signals:
    void edit(Cable connection, Cable previous);
    void zoomChanged(int percent);
    void hintChanged(QString text, bool deletable);

  private:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *) override;
    void updatePaths();
    void updateHint();
    void select(Cable cable);
    void drawCard(QPainter &, const Card &);
    void drawRow(QPainter &, const Node &, QRectF);
    void updateSearch();
    QPointF world(QPointF point) const { return (point - offset) / scale; }
    QPointF anchor(const QString &id, bool input) const;
    QString rowAt(QPointF point, bool inputOnly = false) const;
    int cableAt(QPointF point) const;
    bool connected(const Node &row) const;
    void setScale(double value);
    QRectF bounds() const;

    AudioSession *session;
    Layout layout;
    QMap<QString, QRectF> rows;
    QMap<QString, QIcon> icons;
    QHash<QString, std::array<int, 2>> lastMeterBars;
    QList<QPainterPath> paths;
    QString query;
    QStringList matches;
    int match = -1;
    bool busy = false, autoFit = true;
    double scale = 1;
    QPointF offset;

    enum class Drag { None, Pan, Card, Patch };
    Drag drag = Drag::None;
    QPointF press, start, pointer;
    QString held, hover;
    int hoverCable = -1;
    Cable selected, moving;
};
} // namespace Nodes
