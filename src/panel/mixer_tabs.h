#pragma once
#include "crossfader_bar.h"
#include "mixer_theme.h"
#include "navigation_icons.h"

#include <QEvent>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QTabBar>
#include <QTabWidget>

class MixerTabBar : public QTabBar {
  public:
    MixerTabBar() {
        setIconSize(NavigationIcons::size);
        setUsesScrollButtons(false);
    }

    // Always request the full row so the parent will give the names room to return.
    QSize sizeHint() const override { return {rowWidth(24), tabHeight()}; }
    QSize minimumSizeHint() const override { return {minimumIconWidth(), tabHeight()}; }
    int minimumIconWidth() const { return iconSize().width() + 10; }
    bool compact() const { return width() < rowWidth(16); }

  private:
    static constexpr int iconGap = 6;
    QString title(int index) const { return tabText(index).replace("&&", "&"); }
    int titleWidth(int index) const {
        return tabText(index).isEmpty() ? 0 : fontMetrics().horizontalAdvance(title(index)) + iconGap;
    }
    int tabHeight() const { return qMax(iconSize().height(), fontMetrics().height()) + 20; }
    int rowWidth(int padding) const {
        int total = 0;
        for (int i = 0; i < count(); ++i)
            if (isTabVisible(i) || !tabText(i).isEmpty())
                total += iconSize().width() + padding + titleWidth(i);
        return total;
    }
    QSize tabSizeHint(int index) const override {
        return {iconSize().width() + 24 + (compact() ? 0 : titleWidth(index)), tabHeight()};
    }
    QSize minimumTabSizeHint(int index) const override {
        // While a layout is being rebuilt, even a selected last tab must fit before
        // fitChannels() moves the surplus into the menu. Otherwise Qt pans the bar.
        const int space = width() / qMax(count(), 1);
        return {compact() ? qMin(minimumIconWidth(), space) : minimumIconWidth() + titleWidth(index), tabHeight()};
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool iconsOnly = compact();
        for (int i = 0; i < count(); ++i) {
            auto r = tabRect(i);
            if (!r.intersects(rect())) continue;
            const bool selected = i == currentIndex();
            const auto label = iconsOnly ? QString{} : title(i);
            const auto icon = tabIcon(i);
            const int iconSpace = iconSize().width() + (label.isEmpty() ? 0 : iconGap);
            const int x = r.left() + (r.width() - iconSpace - fontMetrics().horizontalAdvance(label)) / 2;
            const int y = r.top() + (r.height() - iconSize().height()) / 2 - 1;
            icon.paint(&painter, QRect(QPoint(x, y), iconSize()), Qt::AlignCenter,
                       selected && tabText(i).isEmpty() ? QIcon::Selected : QIcon::Normal);
            if (label.isEmpty()) continue;
            painter.setPen(selected ? Qt::white : QColor("#b1b1c0"));
            r.adjust(iconSpace, 0, 0, 0);
            painter.drawText(r.adjusted(0, 0, 0, -2), Qt::AlignCenter, label);
        }
    }
};

class TabRule : public QWidget {
  public:
    QTabBar *bar = nullptr;
    using QWidget::QWidget;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), mixerTheme().highContrast ? mixerTheme().edge : QColor("#36373e"));
        if (bar && bar->currentIndex() >= 0) {
            auto r = bar->tabRect(bar->currentIndex()).intersected(bar->rect());
            const auto accent = mixerTheme().accent;
            p.fillRect(bar->x() + r.left(), 0, r.width(), height(), accent);
        }
    }
};
class MatrixTabs : public QTabWidget {
    TabRule *rule = new TabRule(this);
    MixerTabBar *bar = new MixerTabBar;
    QPushButton *more = nullptr;
    int firstChannel = 0;
    QPointer<CrossfaderBar> crossfader;
    int toolbarMinimum = 0;
    int mixerWidth = 0;

    void fitPage(int index) {
        if (!more || index < 0) return;
        auto *panel = window();
        const bool normal = !panel->isMaximized() && !panel->isFullScreen() && !panel->isMinimized();
        if (index != 0 && normal && !mixerWidth) mixerWidth = panel->width();
        // Apply the new page minimum before restoring a narrower mixer.
        updateGeometry();
        if (panel->layout()) panel->layout()->activate();
        if (index == 0) {
            if (normal && mixerWidth) {
                const int limit = panel->screen()->availableGeometry().width();
                panel->resize(qMin(mixerWidth, limit), panel->height());
            }
            mixerWidth = 0;
        }
    }

    // Measure the proposed row independently of the current visibility of both
    // optional groups. Toggling either one must not move its own cutoff.
    int cornerWidth(bool withControls, bool withMenu) const {
        auto *row = cornerWidget()->layout();
        const auto margins = row->contentsMargins();
        int total = 0;
        for (int i = 0; i < row->count(); ++i) {
            auto *item = row->itemAt(i);
            int w = item->sizeHint().width();
            if (item->widget() == more)
                w = withMenu ? qBound(more->minimumWidth(), more->sizeHint().width(), more->maximumWidth()) : 0;
            else if (crossfader && item->widget() == crossfader)
                w = crossfader->widthFor(withControls);
            if (!w) continue;
            if (total && !item->spacerItem()) total += row->spacing();
            total += w;
        }
        return total + margins.left() + margins.right();
    }

  public:
    MatrixTabs() {
        setTabBar(bar);
        bar->setExpanding(false);
        tabBar()->installEventFilter(this);
        rule->bar = tabBar();
        connect(this, &QTabWidget::currentChanged, rule, [this] { rule->update(); });
        rule->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    QSize minimumSizeHint() const override {
        auto size = QTabWidget::minimumSizeHint();
        if (more && currentWidget()) {
            // The stacked widget normally combines the minima of *all* pages.
            const auto *page = currentWidget();
            const int content = qMax(page->minimumWidth(), page->minimumSizeHint().width());
            size.setWidth(qMax(content, toolbarMinimum));
        }
        return size;
    }

    void setCrossfader(CrossfaderBar *bar) { crossfader = bar; }

    void setChannelMenu(QPushButton *button, int first) {
        firstChannel = first;
        more = button;
        connect(this, &QTabWidget::currentChanged, this, &MatrixTabs::fitPage);
        more->hide();
        connect(more, &QPushButton::clicked, this, [this] {
            QMenu menu(more);
            for (int i = firstChannel; i < count() - 1; ++i) {
                auto *action = menu.addAction(tabIcon(i), tabText(i));
                action->setData(i);
                action->setCheckable(true);
                action->setChecked(i == currentIndex());
            }
            if (auto *action = menu.exec(more->mapToGlobal(QPoint(0, more->height())))) {
                const int index = action->data().toInt();
                setTabVisible(index, true);
                setCurrentIndex(index);
                fitChannels();
            }
        });
        fitChannels();
    }
    void setNavigationVisible(int index, bool visible) {
        if (isTabVisible(index) == visible) return;
        if (!visible && currentIndex() == index)
            setCurrentIndex(0);
        setTabVisible(index, visible);
        fitChannels();
    }
    void fitChannels() {
        if (!more) return;
        int hidden = 0;
        for (int i = 0; i < firstChannel; ++i)
            if (!isTabVisible(i)) ++hidden;
        const int icons = (count() - hidden) * bar->minimumIconWidth();
        // Reserve navigation, Mic and at least one playback tab if the menu is needed.
        const int required = (firstChannel - hidden + 2) * bar->minimumIconWidth();
        const int minimum = qMin(icons + cornerWidth(false, false), required + cornerWidth(false, true));
        if (toolbarMinimum != minimum) {
            toolbarMinimum = minimum;
            updateGeometry();
        }
        const bool showControls = icons + cornerWidth(true, false) <= width();
        const bool overflow = !showControls && icons + cornerWidth(false, false) > width();
        if (crossfader) crossfader->showControls(showControls);
        more->setEnabled(overflow);
        more->setVisible(overflow);
        const int available = width() - cornerWidth(showControls, overflow);
        const int capacity = available / bar->minimumIconWidth() + hidden;
        // Leave navigation and Mic visible, plus the current channel if opened from the menu.
        const int mic = count() - 1;
        int end = qMax(firstChannel + 1, capacity - 1);
        if (currentIndex() >= end && currentIndex() < mic) --end;
        for (int i = firstChannel; i < mic; ++i) {
            const bool visible = !overflow || i < end || i == currentIndex();
            if (isTabVisible(i) != visible) setTabVisible(i, visible);
        }
        rule->update();
    }
    bool eventFilter(QObject *obj, QEvent *e) override {
        if (obj == tabBar() && (e->type() == QEvent::Resize || e->type() == QEvent::Move))
            alignRule();
        return QTabWidget::eventFilter(obj, e);
    }
    void resizeEvent(QResizeEvent *e) override {
        fitChannels();
        QTabWidget::resizeEvent(e);
        alignRule();
    }
    void alignRule() {
        rule->setGeometry(0, tabBar()->geometry().bottom() - 1, width(), 2);
        rule->raise();
    }
};
