#pragma once

#include "core/Types.h"
#include "lettering/Typeset.h"

#include <QPointF>
#include <QSizeF>
#include <QTransform>
#include <QVector>

namespace wp::lettering {

// Stored by name in project files.
enum class Shape { Oval, Round, Box, Cloud, Burst, Wavy, Whisper, None };
QString shapeId(Shape shape);
Shape shapeFromId(const QString &id, bool *ok = nullptr);
QString shapeName(Shape shape); // For the user

// What gives way when the words do not fit.
enum class Fit { Off, Balloon, Text };

struct Tail {
    QPointF tip; // From the middle of the balloon
    double bend = 0; // How far the middle of the tail swings aside
    double width = 30; // Where it leaves the outline
};

// Everything a balloon is made from. Places are relative to its middle; the
// shapes are made again from this whenever something changes.
struct Balloon {
    QString id;
    QString link; // Balloons with the same one have one outline around them
    Shape shape = Shape::Oval;
    QSizeF size { 240, 160 }; // Of the body as drawn; Fit::Balloon may grow it
    double padding = 12;
    double lineWidth = 3;
    ColorId fill = 0; // 0: none
    ColorId line = 0;
    ColorId ink = 0; // The letters
    ColorId edgeInk = 0; // Their outline
    Fit fit = Fit::Balloon;
    double smallest = 12; // Text size that Fit::Text stops at
    QVector<Tail> tails;
    QString text;
    TextStyle style;
};

// The shapes of a balloon, relative to its middle.
struct Made {
    QPainterPath body; // Outline with its tails, to be filled
    QPainterPath line; // The drawn outline, as a shape
    QPainterPath edge; // Around the letters
    QPainterPath letters;
    QSizeF size; // Of the body as it came out
    double textSize = 0; // As it came out
    bool overflow = false;
    QString missing;
};

// The body and tails alone.
QPainterPath bodyPath(Shape shape, const QSizeF &size, const QVector<Tail> &tails);
// Where words may go in a body of this size.
Region textRegion(const Balloon &balloon, const QSizeF &size);
// The size and text size that the words end up with.
void fitted(const Balloon &balloon, QSizeF *size, double *textSize);
Made make(const Balloon &balloon);
// The drawn outline of a shape.
QPainterPath outlineOf(const QPainterPath &body, Shape shape, double width);

} // namespace wp::lettering
