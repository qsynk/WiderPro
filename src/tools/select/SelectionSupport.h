#pragma once

#include "core/Document.h"
#include "core/Drawing.h"

#include <QPainterPath>
#include <QSet>
#include <QStringList>
#include <QTransform>

#include <array>
#include <functional>

class QWidget;


namespace wp::sel {

// Custom clipboard format holding vector art as JSON (stage coordinates).
QString artMimeType();

// Selected strokes/fills, per art layer, referenced by uid.
struct ItemSet {
    std::array<QSet<Uid>, kArtLayerCount> ids;

    bool isEmpty() const;
    int count() const;
    void clear();
    bool contains(ArtLayer layer, Uid uid) const { return ids[size_t(int(layer))].contains(uid); }
    void add(ArtLayer layer, Uid uid) { ids[size_t(int(layer))].insert(uid); }
    void remove(ArtLayer layer, Uid uid) { ids[size_t(int(layer))].remove(uid); }
    void toggle(ArtLayer layer, Uid uid);
    const QSet<Uid> &of(ArtLayer layer) const { return ids[size_t(int(layer))]; }
    // Drops uids that no longer exist in `drawing`.
    void prune(const Drawing &drawing);
    // Same, but resolves slots through the selected sub-layer (see slotArt()).
    void prune(const Document *doc, const Drawing &drawing);
};

// Region a stroke occupies (its outline; a thin band for invisible strokes).
QPainterPath strokeShape(const VectorStroke &stroke);
// Bounds of the selected strokes (including width) and fills; empty rect if none.
QRectF itemsBounds(const ArtContent &art, const QSet<Uid> &ids);
QRectF itemsBounds(const Drawing &drawing, const ItemSet &set);
// Top-most stroke (or fill) at `local`; 0 when nothing is hit.
Uid pickAt(const ArtContent &art, const QPointF &local, double tolerance, bool includeInvisible,
    bool *isFill = nullptr);
// Strokes and fills touched by `area` (drawing coordinates).
QSet<Uid> itemsInPath(const ArtContent &art, const QPainterPath &area, bool includeInvisible);

void transformItems(ArtContent &art, const QSet<Uid> &ids, const QTransform &t);
void removeItems(ArtContent &art, const QSet<Uid> &ids);

// Copies the items into a new ArtContent mapped through `t` (fresh uids not assigned).
ArtContent extractItems(const ArtContent &art, const QSet<Uid> &ids, const QTransform &t);
// Appends `items` mapped through `t` with fresh uids; returns the new uids.
QSet<Uid> appendItems(ArtContent &art, const ArtContent &items, const QTransform &t);

// Clipboard (vector art in stage coordinates).
void writeClipboardArt(const ArtContent &stageArt);
bool clipboardHasArt();
ArtContent readClipboardArt();

// Transform from the current layer's drawing coordinates to stage coordinates.
QTransform currentLocalToStage(const Document *doc);
// The art that edits go to: the current sub-layer's content when one is
// selected, else the current art layer (matches DrawingEdit::art()).
const ArtContent &currentArt(const Document *doc, const Drawing &d);
// Content that selection slot `a` refers to. With a sub-layer selected the
// selection lives in the slot of the current art layer and maps to the
// sub-layer's content; every other slot is empty.
const ArtContent &slotArt(const Document *doc, const Drawing &d, ArtLayer a);
// Art mode of the content edits go to (sub-layer mode when one is selected).
ArtMode currentArtMode(const Document *doc);
QRectF itemsBounds(const Document *doc, const Drawing &drawing, const ItemSet &set);
// Drawing coordinates -> pixel coordinates of a bitmap canvas.
QTransform localToPixel(const BitmapCanvas &bc);

// A row of flat action buttons (text or icon names), calling fn(index).
QWidget *actionRow(QWidget *parent, const QStringList &tooltips, const QStringList &icons,
    const std::function<void(int)> &fn);

// Lasso/marquee helpers
QPainterPath pathFromPolygon(const QPolygonF &poly);

} // namespace wp::sel
