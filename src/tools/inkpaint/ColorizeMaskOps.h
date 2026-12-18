#pragma once

// Colorize Mask (roadmap G165): Krita-style flatting from colour scribbles on
// rough/gappy bitmap (and vector) lines.
//
// Editable colour key strokes and transparent-background strokes live on a
// dedicated SubLayerDef::Role::ColorizeMask sub-layer (shown while editing,
// excluded from final renders/exports and persisted in .wpro files). Updating
// runs a gap-closing multi-label geodesic solver and writes the resulting flats
// to ArtLayer::Colour.bitmap as a single undo step.

#include "core/Document.h"
#include "tools/inkpaint/FillOps.h"

#include <QColor>
#include <QImage>
#include <QString>
#include <QVector>

namespace wp::colorizemask {

struct Options {
    fillops::ApplyTo applyTo = fillops::ApplyTo::Current;
    fillops::Refer refer = fillops::Refer::Editing; // Extra line-art layers to respect
    int gapClose = 4; // Morphological gap-closing radius in pixels (0..24)
    int lineThreshold = 28; // Minimum barrier strength (1..255) treated as a line
    int edgeGrow = 1; // Tuck flats under rough lines (-2..6 px)
    bool cleanUpSpeckles = true; // Remove isolated 1 px noise speckles
    bool limitToLineBounds = true; // Keep output within padded line-art bounds
    bool autoExteriorTransparent = true; // Keep unseeded exterior transparent automatically
    bool includeRoughSubLayers = true; // Include visible Rough sub-layers as line barriers
};

struct Result {
    bool applied = false;
    int drawingsUpdated = 0; // Distinct drawings updated (held cels counted once)
    int regionsColoured = 0; // Distinct colour labels applied across drawings
    QString error;
    QString message;
};

// Finds the ColorizeMask sub-layer uid of `layer`, or 0 if none exists yet.
Uid findMaskSubLayer(const Layer &layer);

// Ensures `layerUid` has a ColorizeMask sub-layer (anchored on Overlay, Vector,
// Role::ColorizeMask) and returns its uid (0 if the layer cannot hold one).
Uid ensureMaskSubLayer(Document &doc, Uid layerUid);

// Toggles or sets visibility of `layerUid`'s ColorizeMask sub-layer (undoable).
bool setKeyStrokesVisible(Document &doc, Uid layerUid, bool visible);

// Creates a transparent (background) key stroke from drawing-local points.
VectorStroke makeTransparentStroke(const QVector<QPointF> &localPoints, double width);

// True when `stroke` is a Colorize Mask transparent-region key stroke.
inline bool isTransparentKeyStroke(const VectorStroke &stroke)
{
    return stroke.type == StrokeType::Invisible || stroke.color == 0;
}

// Low-level solver exposed for direct unit testing: computes flat colour bitmap
// from a line-art ARGB32 image and a seed label image (0 = empty, 1 = transparent,
// 2+ = index into `paletteColors` starting at index 0 -> label 2).
QImage solveFlats(const QImage &lineImage, const QVector<uint16_t> &seedLabels,
    const QVector<QColor> &paletteColors, const Options &options);

// Updates the flats on ArtLayer::Colour.bitmap from the Colorize Mask key
// strokes for the target drawing(s) as one undo step.
Result updateColorizeMask(Document &doc, const Options &options = {});

// Updates the flats (if any key strokes exist) and removes the Colorize Mask
// sub-layer from the current layer in one undo step, leaving clean flat paint.
Result bakeAndRemoveMask(Document &doc, const Options &options = {});

} // namespace wp::colorizemask
