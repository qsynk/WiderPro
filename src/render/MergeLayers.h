#pragma once

#include "core/Document.h"

#include <QString>
#include <QVector>

#include <functional>

namespace wp::merge {

// Layer merging (roadmap G88, G90). The sources are rendered through the real
// compositing path (opacity, blend, masks, clipping, effects, parents) into
// bitmap art, once for every distinct combination of exposed drawings, so the
// timing is kept: frames that show the same drawings share one merged
// drawing. Vector art is rasterised. Every function is one undo step and
// returns an empty string on success, else the message to show the user
// (nothing is changed then).
//
// The merged art goes into the Line art layer of the target; the target's
// own opacity, mask and effects are baked in and reset (its blend mode and
// Clip to Layer Below stay). `progress(done, total)` is called between
// renders and may return false to cancel (nothing is changed then).
using Progress = std::function<bool(int done, int total)>;

// The given layer onto the drawing layer directly below it (same parent).
QString mergeDown(Document &doc, Uid layer, const Progress &progress = {});
// Like mergeDown, but leave the source and its timing ready for new artwork.
QString transferDown(Document &doc, Uid layer, const Progress &progress = {});
// The given drawing layers into the lowest of them.
QString mergeSelected(Document &doc, const QVector<Uid> &layers, const Progress &progress = {});
// Every visible drawing layer into the lowest of them.
QString mergeVisible(Document &doc, const Progress &progress = {});
// Everything visible into one new layer at the top; the sources are kept (G90).
QString mergeVisibleToNewLayer(Document &doc, const Progress &progress = {});
// Everything visible into one layer; all other layers are deleted.
QString flatten(Document &doc, const Progress &progress = {});

// Drawing layers that Merge Visible takes: visible, not draft / correction /
// selection stores (top to bottom).
QVector<Uid> visibleMergeSources(const Document &doc);

} // namespace wp::merge
