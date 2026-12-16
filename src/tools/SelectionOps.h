#pragma once

#include "core/Document.h"
#include "core/Selection.h"

#include <QImage>
#include <QPoint>

namespace wp::selops {

// What the magic wand reads (Clip Studio "Refer to").
enum class Refer {
    Editing = 0, // The current layer (and its sub-layers / children)
    AllVisible = 1, // Every visible layer except draft layers
    Reference = 2, // Layers marked Layer::reference
};

struct WandOptions {
    Refer refer = Refer::Editing;
    int tolerance = 32; // 0..255, as the paint bucket
    int closeGap = 0; // Gaps up to this many px in the lines count as closed
    int areaScale = 0; // Grow (+) or shrink (-) the result by this many px
    bool antialias = true; // Soft one pixel edge
};

// Margin around the camera frame that the wand and layer selections cover.
constexpr double kWorkMargin = 64.0;
QRectF workArea(const Scene &scene);

// Op for the modifier keys: none = Replace, Shift = Add, Alt = Subtract,
// Shift+Alt = Intersect.
SelectionMask::Op opFromModifiers(Qt::KeyboardModifiers mods);

// The layers the wand refers to, drawn at the current frame into a
// transparent image, one pixel per stage unit, covering `area` (integer
// corner). Returns the image; its top-left is `area.topLeft()` floored.
QImage renderRefer(const Document &doc, Refer refer, const QRectF &area);
// The same for any scene (a snapshot can be rendered on a worker thread).
// `current` is the editing layer of that scene (Refer::Editing).
QImage renderReferScene(
    const Scene &scene, int frame, const Layer *current, Refer refer, const QRectF &area);
// The integer pixel grid of a work area: its top-left stage corner.
QPoint areaOrigin(const QRectF &area);

// Pure part of the wand: the region connected to `seed` (image pixel) whose
// colour is within the tolerance, with gaps closed, area scaled and edges
// smoothed. `origin` is the stage position of the image's top-left pixel.
SelectionMask wandFromImage(
    const QImage &image, const QPoint &seed, const WandOptions &options, const QPointF &origin);

// The wand at a stage point (empty mask when outside the work area).
SelectionMask wandAt(const Document &doc, const QPointF &stage, const WandOptions &options);

// Alpha of one layer at `frame` (content, effects and mask) within the work area.
SelectionMask layerAlpha(const Scene &scene, const Layer &layer, int frame);

// Undoable selection operations (one step each). All return false when
// nothing happened.
bool applyWand(Document &doc, const QPointF &stage, const WandOptions &options,
    SelectionMask::Op op);
bool selectFromLayer(Document &doc, Uid layer, SelectionMask::Op op);
bool selectAll(Document &doc);
bool invertSelection(Document &doc);
bool growSelection(Document &doc, int px);
bool shrinkSelection(Document &doc, int px);
bool featherSelection(Document &doc, double radius);
// Current layer's mask becomes "hide all" with the selection as its marks
// (one undo step; replaces an existing mask).
bool maskFromSelection(Document &doc);

} // namespace wp::selops
