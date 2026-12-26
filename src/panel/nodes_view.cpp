#include "nodes_view.h"
#include "nodes_canvas.h"
#include "nodes_paint.h"
#include "mixer_theme.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace Nodes {
namespace {
class Search : public QLineEdit {
  public:
    Search() {
        setAccessibleName("Search nodes, routes or devices");
        setToolTip("Search nodes, routes or devices (Ctrl+K)");
        setClearButtonEnabled(true);
        setMaximumWidth(520);
        setMinimumWidth(124);
    }
    void paintEvent(QPaintEvent *event) override {
        QLineEdit::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool small = height() < 36;
        glyph(p, Glyph::Search, {small ? 15. : 20., height() / 2.}, Nodes::text, small ? 16 : 19);
        if (this->text().isEmpty() &&
            width() > fontMetrics().horizontalAdvance(placeholderText()) + 125) {
            const QRectF key = small ? QRectF(width() - 55, 5, 48, 18) : QRectF(width() - 70, 7, 58, 22);
            p.setPen(QPen(mixerTheme().edge, 1));
            p.setBrush(mixerTheme().window.control);
            p.drawRoundedRect(key, 4, 4);
            p.setPen(Nodes::text);
            fontSize(p, small ? 11 : 13);
            p.drawText(key, Qt::AlignCenter, "Ctrl  K");
        }
    }
};
} // namespace

class Status : public QWidget {
  public:
    QColor dot;
    bool showTips = true, compact = false;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int y = height() / 2;
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        const int radius = compact ? 4 : 6;
        p.drawEllipse(QPoint(radius + 3, y), radius, radius);
        p.setPen(Nodes::text);
        fontSize(p, compact ? 12 : 14, QFont::DemiBold);
        const auto area = rect().adjusted(compact ? 20 : 30, 0, -8, 0);
        auto label = p.fontMetrics().elidedText(accessibleName(), Qt::ElideMiddle, area.width());
        p.drawText(area, Qt::AlignVCenter, label);
        int x = 60 + p.fontMetrics().horizontalAdvance(label);
        if (compact || !showTips || width() - x < 460)
            return;
        p.setPen(mixerTheme().edge);
        p.drawLine(x, y - 15, x, y + 15);
        fontSize(p, 14);
        x += 38;
        auto tip = [&](const QString &message) {
            p.setPen(Nodes::text);
            p.drawText(QRectF(x, y - 12, 230, 24), Qt::AlignVCenter, message);
            x += p.fontMetrics().horizontalAdvance(message) + 54;
        };
        if (width() - x > 670) {
            glyph(p, Glyph::Mouse, {double(x), double(y)}, text, 20);
            x += 24;
            tip("Drag a socket to connect");
            glyph(p, Glyph::Mouse, {double(x), double(y)}, text, 20);
            x += 24;
            tip("Drag a node to move");
            if (width() - x >= 455)
                tip("Ctrl+click to select nodes");
        } else {
            tip("Drag a socket to connect");
        }
        if (width() - x < 225)
            return;
        QRectF key(x, y - 11, 34, 22);
        p.setPen(subtle);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(key, 4, 4);
        p.drawText(key, Qt::AlignCenter, "Del");
        x += 46;
        tip("Delete to disconnect");
    }
};

View::View(AudioSession *session) : canvas(new Canvas(session, this)) {
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto rule = [&] {
        auto line = new QWidget;
        line->setFixedHeight(1);
        line->setStyleSheet("background:rgba(162,176,198,95)");
        root->addWidget(line);
    };
    toolbar = new QHBoxLayout;
    root->addLayout(toolbar);
    title = new QLabel("Routing graph");
    toolbar->addWidget(title);
    toolbar->addSpacing(10);
    search = new Search;
    toolbar->addWidget(search, 3);
    toolbar->addStretch(1);
    auto focus = new QShortcut(QKeySequence("Ctrl+K"), this);
    connect(focus, &QShortcut::activated, this, [this] {
        search->setFocus();
        search->selectAll();
    });
    connect(search, &QLineEdit::textChanged, canvas, &Canvas::search);
    connect(search, &QLineEdit::returnPressed, canvas, &Canvas::nextMatch);
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), search);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, this, [this] {
        search->clear();
        canvas->setFocus();
        canvas->fit();
    });
    auto button = [&](const QString &label, const QString &tip, auto action) {
        auto b = new QPushButton(label);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        connect(b, &QPushButton::clicked, this, action);
        toolbar->addWidget(b);
        return b;
    };
    zoomOut = button("−", "Zoom out", [this] { canvas->zoom(1 / 1.15, canvas->rect().center()); });
    zoomLevel = button("100%", "Actual size", [this] { canvas->actualSize(); });
    connect(canvas, &Canvas::zoomChanged, this,
            [this](int v) { zoomLevel->setText(QString::number(v) + "%"); });
    zoomIn = button("+", "Zoom in", [this] { canvas->zoom(1.15, canvas->rect().center()); });
    toolbar->addSpacing(6);
    fitButton = button("  Fit", "Fit all nodes (F)", [this] { canvas->fit(); });
    fitButton->setIcon(actionIcon(Glyph::Fit));
    arrangeButton = button("  Auto arrange", "Reset node positions and fit all nodes",
                     [this] { canvas->resetLayout(); });
    arrangeButton->setIcon(actionIcon(Glyph::Send));
    rule();
    root->addWidget(canvas, 1);
    rule();
    footer = new QHBoxLayout;
    root->addLayout(footer);
    status = new Status;
    footer->addWidget(status, 1);
    disconnectButton = new QPushButton(actionIcon(Glyph::Chain), "  Disconnect");
    disconnectButton->setAccessibleName("Disconnect");
    disconnectButton->setEnabled(false);
    connect(disconnectButton, &QPushButton::clicked, canvas, &Canvas::disconnectSelection);
    footer->addWidget(disconnectButton);
    sizeControls(true);
    connect(canvas, &Canvas::hintChanged, this,
            [this](const QString &label, bool canDelete, QColor dot) {
                hint = label;
                accent = dot;
                disconnectButton->setEnabled(canDelete);
                showStatus();
            });
}

void View::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    const bool small = width() < 1100 || height() < 620;
    if (small != compact)
        sizeControls(small);
}

void View::sizeControls(bool small) {
    compact = status->compact = small;
    toolbar->setContentsMargins(small ? QMargins(12, 6, 12, 6) : QMargins(22, 11, 20, 11));
    toolbar->setSpacing(small ? 6 : 9);
    footer->setContentsMargins(small ? QMargins(12, 5, 12, 5) : QMargins(23, 10, 20, 10));
    title->setStyleSheet(QString("font-weight:700;font-size:%1px").arg(small ? 15 : 19));
    search->setPlaceholderText(small ? "Search nodes" : "Search nodes or devices");
    search->setTextMargins(small ? 21 : 30, 0, 0, 0);
    search->setFixedHeight(small ? 28 : 36);
    for (auto *b : {zoomOut, zoomLevel, zoomIn, fitButton, arrangeButton, disconnectButton}) {
        b->setFixedHeight(small ? 28 : (b == disconnectButton ? 38 : 36));
        b->setIconSize(small ? QSize(14, 14) : QSize(16, 16));
    }
    zoomIn->setFixedWidth(small ? 30 : 39);
    zoomOut->setFixedWidth(zoomIn->width());
    zoomLevel->setFixedWidth(small ? 58 : 79);
    setStyleSheet(QString(R"(
       QPushButton, QLineEdit {border:1px solid #656a73; border-radius:%1px;
                                font-size:%2px; margin:0; padding:0 %3px;}
       QLineEdit {padding:0 8px;placeholder-text-color:#b9c2d0;}
       QLineEdit:focus, QPushButton:hover, QPushButton:focus {border-color:#becae2}
       QPushButton:pressed {padding-top:2px;}
       QPushButton:disabled {color:#8f95a0; border-color:#4b4e56;}
    )").arg(small ? 5 : 7).arg(small ? 12 : 15).arg(small ? 8 : 13));
}

void View::showStatus() {
    QString message = failure.isEmpty() ? warning : failure;
    status->showTips = !canvas->arrangingCards();
    status->dot = !failure.isEmpty()   ? QColor("#ff8e8a")
                  : !warning.isEmpty() ? amber
                  : accent.isValid()   ? accent
                                       : subtle;
    if (message.isEmpty())
        message = hint;
    else if (disconnectButton->isEnabled())
        message += "    ·    " + hint;
    status->setAccessibleName(message);
    status->setToolTip(message.toHtmlEscaped());
    status->update();
}
} // namespace Nodes
