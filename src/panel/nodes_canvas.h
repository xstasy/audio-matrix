#pragma once

#include "nodes_graph.h"
#include "participant_page.h"
#include <QFileSystemWatcher>
#include <QIcon>
#include <QLineF>
#include <QPainterPath>
#include <QPointer>
#include <QSet>
#include <QWidget>
#include <array>
#include <optional>

class AudioSession;
class QSettings;
namespace Nodes {
class Summary;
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
    bool arrangingCards() const { return drag == Drag::Card || !selectedCards.isEmpty(); }

  signals:
    void edit(Cable connection, Cable previous);
    void muteCaller(QString id, bool muted);
    void openCaller(QString id, CallerSection section);
    void visibilityChanged();
    void zoomChanged(int percent);
    void hintChanged(QString text, bool deletable, QColor accent);

  private:
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void refreshVoices();
    bool voiceSwitchAt(const Node &n, QPointF point) const;
    std::optional<CallerSection> voiceBadgeAt(const Node &n, QPointF point) const;
    std::array<int, 2> barsFor(const Node &n) const;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *) override;
    void arrangeCards();
    void applyNames();
    void renameNode(const Node &node, bool reset);
    QRectF summaryRect() const;
    void placeSummary();
    bool occupied(const Card &card) const;
    bool canMoveTo(QPointF position) const;
    int gridSpacing() const;
    QPointF snapPosition(const Card &card, QPointF desired);
    QPointF snapSockets(const Card &card, QPointF desired, QPointF placement);
    std::optional<Card> alignedInput(const Cable &edge) const;
    const Card *columnAt(QPointF point) const;
    void beginCardDrag(const Card &card, bool toggle, bool column = false);
    void finishCardDrag(bool commit);
    void savePosition(const Card &card, QSettings &settings) const;
    void moveCard(const QMouseEvent *event);
    bool highlighted(const Cable &cable) const;
    void updatePaths();
    void revealHeaders();
    void updateHint();
    void select(Cable cable, int bus = -1);
    void drawCard(QPainter &, const Card &);
    void drawRow(QPainter &, const Node &, QRectF);
    void updateSearch();
    QPointF world(QPointF point) const { return (point - offset) / scale; }
    QPointF anchor(const QString &id, bool input) const;
    QString rowAt(QPointF point, bool inputOnly = false) const;
    int cableAt(QPointF point) const;
    bool connected(const Node &row) const;
    void setScale(double value);

    QPointer<AudioSession> session;
    Summary *summary;
    Layout original, layout;
    QMap<QString, QRectF> rows;
    QMap<QString, QPointF> origins;
    QSet<QString> selectedCards;
    QHash<QString, QPointF> dragStarts;
    QSet<QString> movingRows;
    struct Voice {
        bool valid = false, eq = false, warning = false, muted = false;
        std::optional<CallerSection> fx;
    };
    QHash<QString, Voice> voices;
    QFileSystemWatcher voiceFiles;
    QMap<QString, QIcon> icons;
    QHash<QString, std::array<int, 2>> lastMeterBars;
    QList<QPainterPath> paths;
    QRectF graphBounds;
    QSet<int> stageLinks;
    QString query;
    QStringList matches;
    int match = -1;
    bool busy = false, autoFit = true, compact = false;
    bool fittedWithFooter = false;
    int activeBus = 0, pinnedBus = -1;
    double scale = 1;
    QPointF offset;

    enum class Drag { None, Pan, Card, Patch, Switch };
    Drag drag = Drag::None;
    std::optional<CallerSection> pressedBadge;
    QString badgeCaller;
    bool removeOnClick = false, dropBlocked = false, draggingColumn = false;
    qsizetype exchangeIndex = -1;
    QPointF exchangeStart;
    QPointF press, start, pointer;
    QLineF socketGuide;
    QString held, hover, snapTarget;
    int hoverCable = -1;
    Cable selected, moving;
};
} // namespace Nodes
