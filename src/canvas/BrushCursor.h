#pragma once

#include <QCursor>
#include <QPointF>

class QPainter;

// What follows the pen while a brush tool is chosen (View > Brush Cursor).
namespace wp::brushcursor {

enum class Shape {
    OutlineCross, // The size as a ring, and the system's cross
    Outline, // The ring alone
    OutlineDot, // The ring and a dot in the middle
    Dot,
    Cross,
};

Shape shape(); // Kept in the preferences
void setShape(Shape shape);

// The system pointer that goes with it (it never lags).
QCursor pointer();

// Draws ring and dot at `at`, the ring `radius` wide and squashed and turned
// as the tip is.
void paint(QPainter &p, const QPointF &at, double radius, double squash, double angle);

} // namespace wp::brushcursor
