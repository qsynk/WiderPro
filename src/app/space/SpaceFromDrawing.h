#pragma once

// A drawing made solid: the closed shapes of the current drawing layer pulled
// into depth, or turned round their upright middle (a vase, a lamp, a cup).
// The solid stands where the drawing was, and the drawing is hidden.

#include "app/space/SpaceBeside.h"

#include <QImage>
#include <QString>
#include <QVector>
#include <QPointF>

namespace wp {
class Document;
}

namespace wp::space {

// The outlines of what is drawn, outermost only: all that cannot be reached
// from the edge of the picture counts as inside. Largest first.
struct Shape2D {
    QVector<QPointF> outline; // Pixels of the picture
    QColor colour; // Of a filled shape, else invalid
};
QVector<Shape2D> shapesOf(const QImage &picture);

// `depth`: metres; 0 takes a quarter of the shape's smaller side. Returns the
// number of the object made, 0 with `error`. One undo step.
int pullDrawing(Document &doc, double depth = 0, QString *error = nullptr);
int turnDrawing(Document &doc, QString *error = nullptr);
// Puts what the current drawing layer shows onto the textures of the models
// under it, and clears the drawing. Objects painted, 0 with `error`.
int paintDrawing(Document &doc, QString *error = nullptr);
// The same, and writing the 3D scene of the active layer to a model file, on a
// thread of their own with Cancel.
Cancel paintDrawingLater(const AppContext &ctx, std::function<void(int painted, const QString &error)> done = {});
Cancel exportModelLater(const AppContext &ctx, const QString &path, const QString &options = {},
    std::function<void(const QString &error)> done = {});

} // namespace wp::space
