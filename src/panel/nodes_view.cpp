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
        setPlaceholderText("Search nodes or devices");
        setAccessibleName("Search nodes, routes or devices");
        setClearButtonEnabled(true);
        setMaximumWidth(520);
        setMinimumWidth(124);
        setFixedHeight(36);
        setTextMargins(30, 0, 0, 0);
    }
    void paintEvent(QPaintEvent *event) override {
        QLineEdit::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        glyph(p, Glyph::Search, {20, 18}, Nodes::text, 19);
        if (this->text().isEmpty() &&
            width() > fontMetrics().horizontalAdvance(placeholderText()) + 125) {
            const QRectF key(width() - 70, 7, 58, 22);
            p.setPen(QPen(mixerTheme().edge, 1));
            p.setBrush(mixerTheme().window.control);
            p.drawRoundedRect(key, 4, 4);
            p.setPen(Nodes::text);
            fontSize(p, 13);
            p.drawText(key, Qt::AlignCenter, "Ctrl  K");
        }
    }
};
} // namespace

class Status : public QWidget {
  public:
    QColor dot;
    bool showTips = true;
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int y = height() / 2;
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        p.drawEllipse(QPoint(10, y), 6, 6);
        p.setPen(Nodes::text);
        fontSize(p, 14, QFont::DemiBold);
        auto label = p.fontMetrics().elidedText(accessibleName(), Qt::ElideMiddle, width() - 40);
        p.drawText(rect().adjusted(30, 0, -8, 0), Qt::AlignVCenter, label);
        int x = 60 + p.fontMetrics().horizontalAdvance(label);
        if (!showTips || width() - x < 460)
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
    setStyleSheet(R"(
       QPushButton, QLineEdit {border:1px solid #656a73; border-radius:7px;
                                font-size:15px; margin:0; padding:0 13px;}
       QLineEdit {padding:0 8px;placeholder-text-color:#b9c2d0;}
       QLineEdit:focus, QPushButton:hover, QPushButton:focus {border-color:#becae2}
       QPushButton:pressed {padding-top:2px;}
       QPushButton:disabled {color:#8f95a0; border-color:#4b4e56;}
    )");
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto rule = [&] {
        auto line = new QWidget;
        line->setFixedHeight(1);
        line->setStyleSheet("background:rgba(162,176,198,95)");
        root->addWidget(line);
    };
    auto toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(22, 11, 20, 11);
    toolbar->setSpacing(9);
    root->addLayout(toolbar);
    auto title = new QLabel("Routing graph");
    title->setStyleSheet("font-weight:700;font-size:19px");
    toolbar->addWidget(title);
    toolbar->addSpacing(20);
    auto search = new Search;
    toolbar->addWidget(search, 3);
    toolbar->addStretch(2);
    auto focus = new QShortcut(QKeySequence("Ctrl+K"), this);
    connect(focus, &QShortcut::activated, this, [search] {
        search->setFocus();
        search->selectAll();
    });
    connect(search, &QLineEdit::textChanged, canvas, &Canvas::search);
    connect(search, &QLineEdit::returnPressed, canvas, &Canvas::nextMatch);
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), search);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, this, [this, search] {
        search->clear();
        canvas->setFocus();
        canvas->fit();
    });
    auto button = [&](const QString &label, const QString &tip, auto action) {
        auto b = new QPushButton(label);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setFixedHeight(36);
        connect(b, &QPushButton::clicked, this, action);
        toolbar->addWidget(b);
        return b;
    };
    button("−", "Zoom out", [this] {
        canvas->zoom(1 / 1.15, canvas->rect().center());
    })->setFixedWidth(39);
    auto zoom = button("100%", "Actual size", [this] { canvas->actualSize(); });
    zoom->setFixedWidth(79);
    connect(canvas, &Canvas::zoomChanged, this,
            [zoom](int v) { zoom->setText(QString::number(v) + "%"); });
    button("+", "Zoom in", [this] { canvas->zoom(1.15, canvas->rect().center()); })->setFixedWidth(39);
    toolbar->addSpacing(9);
    button("  Fit", "Fit all nodes (F)", [this] { canvas->fit(); })->setIcon(actionIcon(Glyph::Fit));
    toolbar->addSpacing(9);
    button("  Auto arrange", "Reset node positions and fit all nodes", [this] {
        canvas->resetLayout();
    })->setIcon(actionIcon(Glyph::Send));
    rule();
    root->addWidget(canvas, 1);
    rule();
    auto footer = new QHBoxLayout;
    footer->setContentsMargins(23, 10, 20, 10);
    root->addLayout(footer);
    status = new Status;
    footer->addWidget(status, 1);
    disconnectButton = new QPushButton(actionIcon(Glyph::Chain), "  Disconnect");
    disconnectButton->setAccessibleName("Disconnect");
    disconnectButton->setFixedHeight(38);
    disconnectButton->setEnabled(false);
    connect(disconnectButton, &QPushButton::clicked, canvas, &Canvas::disconnectSelection);
    footer->addWidget(disconnectButton);
    connect(canvas, &Canvas::hintChanged, this,
            [this](const QString &label, bool canDelete, QColor dot) {
                hint = label;
                accent = dot;
                disconnectButton->setEnabled(canDelete);
                showStatus();
            });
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
