#pragma once

#include "core/Drawing.h"

#include <optional>

namespace wp {

// The area where two images of the same size and format differ. Empty when
// they are equal; the whole of `b` when they cannot be compared pixel by pixel.
QRect changedPixels(const QImage &a, const QImage &b);

// Copies `piece` over the pixels of `image` at `at`.
void pastePixels(QImage &image, const QImage &piece, const QPoint &at);

// True when both drawings use the same artwork data and settings. Never looks
// at pixels or points, so it costs about the same for any drawing. Edited
// artwork always has new data while a copy of the old drawing exists.
bool sameArtwork(const Drawing &a, const Drawing &b);

// The before and after of one drawing for undo. A painted bitmap keeps only
// the rectangle that changed instead of two full images.
class DrawingDelta {
public:
    DrawingDelta() = default;
    DrawingDelta(std::optional<Drawing> before, std::optional<Drawing> after);

    // The drawing before (undo) or after (redo) the edit. `current` is the
    // drawing in the scene now; the unchanged pixels come from it.
    std::optional<Drawing> before(const Drawing *current) const;
    std::optional<Drawing> after(const Drawing *current) const;
    qint64 imageBytes() const; // Pixels held only by this delta

private:
    struct Patch {
        bool sub = false; // A sub-layer (key = its uid) or an art layer (key = index)
        Uid key = 0;
        QPoint at;
        QImage before, after;
    };
    std::optional<Drawing> restore(
        const std::optional<Drawing> &side, const Drawing *current, bool redo) const;

    std::optional<Drawing> m_before, m_after;
    QVector<Patch> m_patches;
};

} // namespace wp
