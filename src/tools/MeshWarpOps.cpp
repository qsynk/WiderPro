#include "tools/MeshWarpOps.h"

#include "tools/select/SelectionSupport.h"

#include <algorithm>

namespace wp::meshwarp {

QRectF defaultRect(const Document &doc)
{
    const Drawing *d = doc.currentDrawing();
    if (!d)
        return {};
    const QTransform toStage = sel::currentLocalToStage(&doc);
    const ArtContent &art = sel::currentArt(&doc, *d);
    if (doc.hasSelection() && !doc.selection().outsideSelected) {
        bool ok = false;
        const QTransform toLocal = toStage.inverted(&ok);
        const QRectF b = doc.selection().bounds();
        if (ok && !b.isEmpty())
            return toLocal.mapRect(b);
    }
    QRectF b = art.bounds();
    if (b.isEmpty())
        return {};
    return b.adjusted(-2, -2, 2, 2);
}

bool apply(DrawingEdit &edit, const ArtContent &original, const geom::MeshGrid &grid,
    geom::Sampling sampling, int previewFactor)
{
    ArtContent result = original;
    if (!grid.isValid() || grid.isIdentity()) {
        edit.art() = original;
        edit.touch();
        return true;
    }
    if (!original.bitmap.isNull()) {
        BitmapCanvas src = original.bitmap;
        if (previewFactor > 1) {
            src.image = src.image.scaled(std::max(1, src.image.width() / previewFactor),
                std::max(1, src.image.height() / previewFactor), Qt::IgnoreAspectRatio,
                Qt::SmoothTransformation);
            src.scale = original.bitmap.scale * previewFactor;
        }
        BitmapCanvas out;
        if (!geom::warpBitmap(src, grid, sampling, out, edit.selectionClip())) {
            edit.art() = original;
            edit.touch();
            return false;
        }
        result.bitmap = out;
    }
    geom::warpVector(result, grid);
    edit.art() = result;
    edit.touch();
    return true;
}

} // namespace wp::meshwarp
