#pragma once

// Clean-up of bitmap art (roadmap G37, G38): remove dust, fill leftover pixels
// and convert brightness to opacity. The pixel functions are pure; the
// document operations apply them to the current drawing or to every drawing in
// the cell selection as one undo step, clipped to the selection.

#include "core/Document.h"
#include "tools/inkpaint/FillOps.h"

#include <QColor>
#include <QImage>

#include <functional>

namespace wp::cleanup {

// Connected specks (8-connected, alpha > 0) of at most `maxSize` pixels.
int countDust(const QImage &image, int maxSize);
// Clears them; returns how many specks were removed.
int removeDust(QImage &image, int maxSize);

// Transparent regions (alpha < 8) of at most `maxArea` pixels that do not
// touch the image border are filled, opaque, with the paint colour that
// surrounds them most. Returns how many regions were filled.
int fillLeftover(QImage &image, int maxArea);

struct BrightnessOptions {
    int threshold = 255; // Brightness at or above this becomes fully transparent (1..255)
    bool keepColour = false; // Else every pixel gets `colour`
    QColor colour = Qt::black;
};
// Luminance becomes alpha (dark = opaque, white = transparent), multiplied
// with the pixel's own alpha. Returns true when a pixel changed.
bool brightnessToOpacity(QImage &image, const BrightnessOptions &options);

// What an operation over drawings did.
struct Report {
    bool applied = false; // An undo step was recorded
    int items = 0; // Specks removed, regions filled, ...
    int drawings = 0;
    QString message; // Why nothing happened, or the summary
};

// Runs `fn` on the bitmap of the current art layer (or sub-layer) of each
// target drawing; `fn` returns how many items it changed. One undo step.
using BitmapFn = std::function<int(QImage &)>;
Report runOnBitmaps(Document &doc, fillops::ApplyTo to, const QString &text, const BitmapFn &fn);
// The same on a worker thread; `done` is called on the GUI thread.
bool runOnBitmapsAsync(Document &doc, fillops::ApplyTo to, const QString &text, const BitmapFn &fn,
    const std::function<void(const Report &)> &done);

} // namespace wp::cleanup
