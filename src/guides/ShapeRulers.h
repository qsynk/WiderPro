#pragma once

#include "core/Guide.h"

#include <QTransform>
class QPainter;

namespace wp::guides::shape {
QTransform placement(const Guide &g);
void paint(QPainter &p, const Guide &g, const QTransform &stageToView, const QRectF &view);
QPointF project(const Guide &g, const QPointF &start, const QPointF &current);
} // namespace wp::guides::shape
