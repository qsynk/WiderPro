#pragma once

// Colour model sheet (roadmap G124): picking the palette swatch nearest to a
// colour of the model, and building a palette from the sheet.

#include "core/Document.h"

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QVector>

namespace wp::colourmodel {

// The solid swatch whose colour is nearest to `colour` (perceptual weighted
// RGB distance; the first palette wins when ids repeat). 0 when the palettes
// have no solid swatch. `distance` receives the distance (0 = identical, 255
// scale).
ColorId nearestSwatch(const PaletteList &palettes, const QColor &colour, double *distance = nullptr);

// Colour of the model at a pixel; an invalid colour for transparent pixels or
// positions outside the image.
QColor modelColourAt(const QImage &model, const QPointF &imagePos);

// Sets the document's current colour to the swatch nearest to the model's
// colour at `imagePos` (a palette id, not just an RGB value). Returns the id
// (0 when nothing could be picked).
ColorId pickFromModel(Document &doc, const QPointF &imagePos, double *distance = nullptr);

enum class Method { KMeans, UniqueColours };
constexpr int kMaxModelColours = 64;
// The main colours of an image (at most `maxColours`, capped at kMaxModelColours),
// most used first. Transparent pixels are ignored.
QVector<QColor> extractColours(const QImage &image, Method method, int maxColours);

// Adds a palette named `name` with the extracted colours as solid swatches (one
// undo step). Returns the palette uid, 0 when the model has no colours.
Uid createPaletteFromModel(Document &doc, Method method, int maxColours, const QString &name);

} // namespace wp::colourmodel
