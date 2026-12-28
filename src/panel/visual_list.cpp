#include "visual_list.h"
#include "mixer_theme.h"
#include "visual_settings.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <cmath>
#include <utility>

namespace Viz {
namespace {
constexpr int starWidth = 30;
QPolygonF starShape() {
    QPolygonF star;
    for (int i = 0; i < 10; ++i) {
        const auto angle = i * M_PI / 5;
        const auto radius = i % 2 ? 3.6 : 7.6;
        star << QPointF(radius * std::sin(angle), -radius * std::cos(angle));
    }
    return star;
}
} // namespace

VisualList::VisualList(Settings &settings, QWidget *parent) : QListWidget(parent), state(settings) {
    setObjectName("visualList");
    setAccessibleName("Visuals");
    setAccessibleDescription("Space toggles a favorite. Alt+Up and Alt+Down move a favorite.");
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setTextElideMode(Qt::ElideRight);
    setMouseTracking(true);
    scroll.setInterval(35);
    connect(&scroll, &QTimer::timeout, this, [this] {
        auto bar = verticalScrollBar();
        bar->setValue(bar->value() + (pointer.y() < viewport()->height() / 2 ? -9 : 9));
        updateDrop();
    });
}

void VisualList::populate(const QString &query, const QString &category, bool keepScroll) {
    cancelGesture();
    QSignalBlocker freeze(this);
    const int offset = verticalScrollBar()->value();
    clear();
    order.clear();
    favorites.clear();
    const auto &visuals = catalog();
    auto append = [&](int index, bool favorite) {
        order.append(index);
        const auto &v = visuals.at(index);
        if (!category.isEmpty() && category != v.category)
            return;
        if (!query.isEmpty() && !(v.name + " " + v.category).contains(query, Qt::CaseInsensitive))
            return;
        if (favorite)
            favorites.append(v.name);
        auto entry = new QListWidgetItem(v.name, this);
        entry->setData(Qt::UserRole, index);
        const QString hint =
            favorite ? "Remove star to unfavorite · Drag to reorder" : "Click the star to add to favorites";
        entry->setToolTip(v.category + " · " + v.name + "\n" + hint);
        entry->setData(Qt::AccessibleDescriptionRole, favorite ? "Favorite" : "Not a favorite");
        if (index == state.index())
            setCurrentItem(entry);
    };
    for (const auto &name : std::as_const(state.favorites))
        append(findVisual(name), true);
    for (int i = 0; i < visuals.size(); ++i)
        if (!state.favorites.contains(visuals.at(i).name))
            append(i, false);
    if (keepScroll) {
        doItemsLayout();
        verticalScrollBar()->setValue(offset);
    } else if (!favorites.isEmpty())
        scrollToTop();
}

bool VisualList::onStar(QPoint pos) const {
    return pos.x() >= viewport()->width() - starWidth;
}

void VisualList::paintEvent(QPaintEvent *event) {
    QListWidget::paintEvent(event);
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    const auto &theme = mixerTheme();
    const QColor accent = theme.highContrast ? QColor(Qt::white) : theme.accent;
    static const auto star = starShape();
    const auto hover = viewport()->mapFromGlobal(QCursor::pos());
    const int first = indexAt(QPoint(1, 0)).row();
    for (int i = first; i >= 0 && i < count(); ++i) {
        const auto rect = visualItemRect(item(i));
        if (rect.top() > event->rect().bottom())
            break;
        if (!event->rect().intersects(rect))
            continue;
        const bool favorite = i < favorites.size();
        const int y = rect.center().y();
        painter.save();
        painter.setPen(Qt::NoPen);
        if (favorite) {
            painter.setBrush(theme.icon);
            for (int x : {13, 18})
                for (int dy : {-5, 0, 5})
                    painter.drawEllipse(QPointF(x, y + dy), 1.25, 1.25);
            if (i + 1 == favorites.size() && i + 1 < count())
                painter.fillRect(7, rect.bottom(), rect.width() - 14, 1, theme.edge);
        } else {
            const int index = item(i)->data(Qt::UserRole).toInt();
            const auto color = catalog().at(index).presets.first().color;
            for (int j = 0; j < 4; ++j) {
                const int height = 4 + ((index * 3 + j * 5) % 10);
                painter.setBrush(color.lighter(90 + 12 * j));
                painter.drawRoundedRect(8 + 4 * j, y - height / 2, 3, height, 1, 1);
            }
        }
        const bool hot = rect.contains(hover) && onStar(hover);
        QColor outline = theme.icon;
        if (!theme.highContrast)
            outline.setAlpha(148);
        painter.translate(viewport()->width() - starWidth / 2, y);
        painter.setPen(QPen(favorite || hot ? accent : outline, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(favorite ? QBrush(accent) : Qt::NoBrush);
        painter.drawPolygon(star);
        painter.restore();
        if (insertion >= 0 && i == pressed) {
            auto shade = accent;
            shade.setAlpha(45);
            painter.fillRect(rect, shade);
        }
    }
    if (insertion >= 0) {
        const int y = insertion ? visualItemRect(item(insertion - 1)).bottom() : visualItemRect(item(0)).top();
        painter.fillRect(2, y, viewport()->width() - 4, 2, accent);
    }
}

void VisualList::mousePressEvent(QMouseEvent *event) {
    const auto pos = event->position().toPoint();
    const auto row = indexAt(pos).row();
    if (event->button() != Qt::LeftButton || row < 0 || (!onStar(pos) && row >= favorites.size())) {
        QListWidget::mousePressEvent(event);
        return;
    }
    // Defer selection until release so dragging never switches the running visual.
    press = pos;
    pressed = row;
    starPressed = onStar(pos);
}

void VisualList::mouseDoubleClickEvent(QMouseEvent *event) {
    const auto pos = event->position().toPoint();
    if (event->button() == Qt::LeftButton) {
        if (onStar(pos))
            return;
        const auto row = indexAt(pos).row();
        if (row >= 0 && row < favorites.size()) {
            setCurrentRow(row);
            emit itemActivated(currentItem());
            return;
        }
    }
    QListWidget::mouseDoubleClickEvent(event);
}

void VisualList::mouseMoveEvent(QMouseEvent *event) {
    pointer = event->position().toPoint();
    if (pressed < 0) {
        const auto row = indexAt(pointer).row();
        if (row >= 0 && onStar(pointer))
            viewport()->setCursor(Qt::PointingHandCursor);
        else if (row >= 0 && row < favorites.size())
            viewport()->setCursor(Qt::OpenHandCursor);
        else
            viewport()->unsetCursor();
        QListWidget::mouseMoveEvent(event);
    } else if (!starPressed &&
               (insertion >= 0 || (pointer - press).manhattanLength() >= QApplication::startDragDistance())) {
        viewport()->setCursor(Qt::ClosedHandCursor);
        updateDrop();
    }
}

void VisualList::updateDrop() {
    const auto row = indexAt(pointer).row();
    if (pointer.y() < 0)
        insertion = 0;
    else if (row < 0 || row >= favorites.size())
        insertion = favorites.size();
    else
        insertion = row + (pointer.y() > visualItemRect(item(row)).center().y());
    const bool up = pointer.y() < 22 && verticalScrollBar()->value() > 0;
    const bool down = pointer.y() >= viewport()->height() - 22 &&
                      visualItemRect(item(favorites.size() - 1)).bottom() >= viewport()->height();
    if ((up || down) && !scroll.isActive())
        scroll.start();
    else if (!up && !down)
        scroll.stop();
    viewport()->update();
}

void VisualList::mouseReleaseEvent(QMouseEvent *event) {
    if (pressed < 0 || event->button() != Qt::LeftButton) {
        QListWidget::mouseReleaseEvent(event);
        return;
    }
    pointer = event->position().toPoint();
    if (insertion >= 0)
        updateDrop();
    const int from = pressed, target = insertion - (insertion > pressed);
    const bool toggle = starPressed;
    cancelGesture();
    if (!viewport()->rect().contains(pointer))
        return;
    if (target >= 0) {
        if (target == from)
            return;
        state.moveFavorite(favorites, from, target);
    } else if (from == indexAt(pointer).row() && toggle == onStar(pointer)) {
        if (!toggle) {
            setCurrentRow(from);
            return;
        }
        state.toggleFavorite(item(from)->text());
    } else
        return;
    emit favoritesChanged();
}

void VisualList::cancelGesture() {
    scroll.stop();
    pressed = insertion = -1;
    starPressed = false;
    viewport()->unsetCursor();
    viewport()->update();
}

void VisualList::hideEvent(QHideEvent *event) {
    cancelGesture();
    QListWidget::hideEvent(event);
}

void VisualList::keyPressEvent(QKeyEvent *event) {
    if (pressed >= 0) {
        if (event->key() == Qt::Key_Escape)
            cancelGesture();
        return;
    }
    const int from = currentRow();
    if (from >= 0 && event->key() == Qt::Key_Space && event->modifiers() == Qt::NoModifier) {
        if (event->isAutoRepeat())
            return;
        state.toggleFavorite(currentItem()->text());
    } else if (from >= 0 && from < favorites.size() && event->modifiers() == Qt::AltModifier &&
               (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        const int to = from + (event->key() == Qt::Key_Up ? -1 : 1);
        if (to < 0 || to >= favorites.size())
            return;
        state.moveFavorite(favorites, from, to);
    } else {
        QListWidget::keyPressEvent(event);
        return;
    }
    emit favoritesChanged();
    scrollToItem(currentItem());
}
} // namespace Viz
