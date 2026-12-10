#pragma once

#include "core/Document.h"

#include <QFont>
#include <QString>
#include <QVector>

namespace wp::noteart {

// Colours the notes use (swatches added to the first palette on demand).
enum class NoteColour {
    Red, // Annotation pen
    Layout, // Layout paper lines and text
};
// Id of the swatch "Note Red" / "Layout Blue"; created when missing (one undo step).
ColorId ensureColour(Document *doc, NoteColour colour);

// The Notes sub-layer of the layer (role Notes, anchor Overlay, vector); created on demand.
// `name` is only used when it has to be created. Returns 0 for non-drawing layers.
Uid ensureNotesSubLayer(Document *doc, Uid layerUid, const QString &name = {});

// Positions 0..1 of the key drawings and `inbetweens` in-betweens along a
// spacing chart (inbetweens + 2 values, first 0 and last 1). ease: 0 linear,
// 1 slow in (starts slowly), 2 slow out (stops slowly), 3 slow in and out.
QVector<double> spacingPositions(int inbetweens, int ease);

VectorStroke makeStroke(const QVector<QPointF> &points, ColorId color, double width, bool smooth);
// Arrow from a to b: shaft and head (three strokes' worth of lines).
QVector<VectorStroke> arrowStrokes(
    const QPointF &a, const QPointF &b, ColorId color, double width, double headSize);
// Arrow head at the end of a path, aligned with its last tangent.
VectorStroke arrowHead(const QVector<QPointF> &path, ColorId color, double width, double headSize);
// Spacing chart: the line a-b with a tick at every position.
QVector<VectorStroke> spacingChartStrokes(const QPointF &a, const QPointF &b, int inbetweens,
    int ease, ColorId color, double width, double tickLength);
// Text as a filled outline whose baseline starts at `pos`.
FillRegion textFill(const QPointF &pos, const QString &text, double pixelSize, ColorId color,
    bool bold = false);

} // namespace wp::noteart
