#pragma once
#include "nodes_graph.h"
#include <QIcon>
#include <QPainter>

namespace Nodes {
inline const QColor text("#f4f6fb"), subtle("#b9c2d0"), amber("#ffc450");
QColor blend(QColor a, QColor b, qreal k);
void fontSize(QPainter &, int px, QFont::Weight weight = QFont::Medium);
void glyph(QPainter &, Glyph, QPointF center, QColor ink, double size = 20);
void outputGlyph(QPainter &, const Node &, QPointF center, double size);
QIcon actionIcon(Glyph);
void badge(QPainter &, const Node &, QRectF);
void segments(QPainter &, QRectF, QColor, int count);
void slotTag(QPainter &, QPointF center, int slot);
void offline(QPainter &, QPointF center);
void surface(QPainter &, QRectF, QColor border, bool selected = false);
} // namespace Nodes
