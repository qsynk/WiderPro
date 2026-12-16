#pragma once

#include "core/Layer.h"

#include <QVector>

namespace wp {

// Which drawings of a layer a flip / roll preview (G113, G114) shows. Pure
// functions over the exposure sheet: nothing here touches the Document.
struct FlipSettings {
    enum class Source {
        Neighbourhood, // `before` drawings before, the current one, `after` after
        Range, // Every drawing in [rangeFrom, rangeTo]
    };
    Source source = Source::Neighbourhood;
    int before = 2;
    int after = 2;
    int rangeFrom = -1;
    int rangeTo = -1;
    double fps = 12.0; // Flip speed, drawings per second
    bool loop = true;
    bool pingPong = false; // Forward then backward
    MarkFilter filter = MarkFilter::All;
};

// First frame of every run of the same drawing in [from, to] (a run that
// starts before `from` counts from `from`) whose drawing passes `filter`.
QVector<int> drawingRunStarts(const Layer &layer, int from, int to, MarkFilter filter);

// Frames (one per drawing, the first frame of its run) a flip of `layer` shows
// around `currentFrame`. The current drawing is always part of a
// neighbourhood flip, whatever its mark.
QVector<int> flipFrames(const Layer &layer, int currentFrame, const FlipSettings &settings);

// The drawing `offset` runs away from the one at `currentFrame` that passes the
// filter (-1 = previous, +1 = next; 0 = the current run), as the first frame of
// its run; -1 when there is none.
int rollFrame(const Layer &layer, int currentFrame, int offset, MarkFilter filter);

// Frames of the n-th (1-based) drawing marked Key on the layer; -1 when there
// are fewer. "Keys for the non-drawing hand": K1..K9.
int keyDrawingFrame(const Layer &layer, int n);

// The frame playback should show for `frame` when only drawings passing
// `filter` are flipped: the last passing drawing at or before `frame`
// (within [first, frame]); `frame` itself when none or when filter is All.
int filteredPlaybackFrame(const Layer &layer, int frame, int first, MarkFilter filter);

} // namespace wp
