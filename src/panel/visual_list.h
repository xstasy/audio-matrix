#pragma once
#include <QListWidget>
#include <QTimer>

namespace Viz {
class Settings;
class VisualList final : public QListWidget {
    Q_OBJECT
  public:
    VisualList(Settings &state, QWidget *parent);
    void populate(const QString &query, const QString &category, bool keepScroll);
    const QList<int> &fullOrder() const { return order; }

  signals:
    void favoritesChanged();

  private:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void hideEvent(QHideEvent *) override;
    void cancelGesture();
    void updateDrop();
    bool onStar(QPoint pos) const;

    Settings &state;
    QList<int> order;
    QStringList favorites;
    QTimer scroll;
    QPoint press, pointer;
    int pressed = -1, insertion = -1;
    bool starPressed = false;
};
} // namespace Viz
