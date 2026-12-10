#pragma once

#include "core/Document.h"

#include <QRectF>
#include <QVector>

namespace wp::sel {
struct ItemSet;
}

namespace wp::layout {

// Name of the layout paper layer.
QString templateLayerName();

// The Japanese layout paper (レイアウト用紙) as art in stage coordinates: paper
// frame, standard frame (標準フレーム = camera), 110 frame, centre marks and
// the TITLE / NO. / S. / C. / TIME boxes filled from the cut information and
// the scene length.
ArtContent buildTemplateArt(const Scene &scene);

// Creates (or refreshes) the locked "LO template" drawing layer at the bottom
// of the stack: one drawing exposed on every frame with the paper in a
// Notes-role sub-layer. One undo step; the current layer is kept. Returns the
// layer uid (0 on failure).
Uid createTemplateLayer(Document *doc);

// Closed rectangles drawn in the current drawing (Line art, Notes and other
// sub-layers), in stage coordinates, in drawing order. When `selection` is
// given, only its strokes count.
QVector<QRectF> findFrameRectangles(const Document &doc, const sel::ItemSet *selection = nullptr);

// Camera pan and zoom that make the camera frame show `rect` (stage units).
struct CameraPose {
    double x = 0, y = 0, scale = 1;
};
CameraPose cameraPoseFor(const Scene &scene, const QRectF &rect);

// Keys the camera so it moves through the rectangles: rects[i] at frames[i]
// (as many as both lists hold, at least two). One undo step.
bool keyCameraFrames(Document *doc, const QVector<QRectF> &rects, const QVector<int> &frames);

} // namespace wp::layout
