#pragma once

#include "core/Drawing.h"

#include <functional>
#include <memory>
#include <optional>

struct WpPatch;

namespace wp {

// The pixels of `canvas` that `area` (drawing units) touches, with a margin.
QRect pixelsTouched(const BitmapCanvas &canvas, const QRectF &area);

// The area where two images of the same size and format differ. Empty when
// they are equal; the whole of `b` when they cannot be compared pixel by pixel.
QRect changedPixels(const QImage &a, const QImage &b);

// Copies `piece` over the pixels of `image` at `at`.
void pastePixels(QImage &image, const QImage &piece, const QPoint &at);

// True when both drawings use the same artwork data and settings. Never looks
// at pixels or points, so it costs about the same for any drawing. Edited
// artwork always has new data while a copy of the old drawing exists.
bool sameArtwork(const Drawing &a, const Drawing &b);

// The before and after of one drawing for undo. Painted bitmaps are not kept as
// pictures: only the tiles that changed, compressed, and the oldest of them on
// disk when all together get too large (rust/crates/wp-undo).
class DrawingDelta {
public:
    DrawingDelta() = default;
    // `changed`, in drawing units, holds every pixel that differs, when the
    // editor knows it (a stroke): only there are the pictures compared.
    DrawingDelta(std::optional<Drawing> before, std::optional<Drawing> after, const QRectF &changed = {});

    // The drawing before (undo) or after (redo) the edit. `current` is the
    // drawing in the scene now; the unchanged pixels come from it.
    std::optional<Drawing> before(const Drawing *current) const;
    std::optional<Drawing> after(const Drawing *current) const;
    qint64 imageBytes() const; // Of the pixels held by this delta, compressed
    // The pictures it keeps whole.
    void visitPixels(const std::function<void(Pixels &)> &visit);

    // Memory that all deltas of the program may use for pixels.
    static void setMemoryLimit(qint64 bytes);
    static qint64 memoryUsed();
    static qint64 diskUsed();

private:
    struct Patch {
        bool sub = false; // A sub-layer (key = its uid) or an art layer (key = index)
        Uid key = 0;
        std::shared_ptr<WpPatch> pixels;
        // The two pictures in the area that holds both. They differ when the
        // canvas grew; empty when there was no picture.
        QRect before, after;
        QSize area;
        QRect part; // Of the area: what the patch covers
        QImage::Format format = QImage::Format_ARGB32_Premultiplied;
    };
    void pack(bool sub, Uid key, const QRectF &changed);
    std::optional<Drawing> restore(
        const std::optional<Drawing> &side, const Drawing *current, bool redo) const;

    std::optional<Drawing> m_before, m_after;
    QVector<Patch> m_patches;
};

} // namespace wp
