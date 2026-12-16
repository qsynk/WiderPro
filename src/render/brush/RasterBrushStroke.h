#pragma once

#include "core/BrushPreset.h"
#include "core/Drawing.h"

#include <QColor>
#include <QRectF>

#include <functional>
#include <memory>

namespace wp {

// Paints one stroke of a brush preset into a BitmapCanvas (the art being
// edited), dab by dab:
// - The canvas always shows the stroke so far (live display needs nothing
//   else), so the tool only has to repaint changedRect().
// - Normal/Behind/Erase strokes keep a coverage buffer for the stroke, so
//   the preset's opacity is a ceiling however many dabs overlap (flow builds
//   up inside it); a new stroke builds on top of the previous ones.
// - Paper texture is sampled in canvas space (repeated strokes rub into the
//   same grain); Smudge and Blur work on the canvas pixels.
// - The canvas may grow while painting (BitmapCanvas::ensureCovers).
class RasterBrushStroke {
public:
    // Preset sizes are in stage pixels; `unitsPerStagePixel` converts them to
    // drawing units (1 / DrawingEdit::stageScale()).
    RasterBrushStroke(const BrushPreset &preset, const QColor &color, double unitsPerStagePixel);
    ~RasterBrushStroke();
    RasterBrushStroke(const RasterBrushStroke &) = delete;
    RasterBrushStroke &operator=(const RasterBrushStroke &) = delete;

    void setRandomSeed(quint32 seed); // Deterministic scatter/jitter (tests, previews)
    // Lock transparent pixels: the stroke never changes a pixel's alpha (set
    // before begin()).
    void setLockAlpha(bool lock);
    // Selection: coverage (0..1) at a point in canvas (drawing) coordinates.
    // After each dab the pixels are blended back toward the canvas as it was
    // when the stroke began, by 1 - coverage (set before begin()).
    void setClip(std::function<double(const QPointF &)> coverage);

    void begin(BitmapCanvas &canvas, const PenSample &first);
    void add(const PenSample &sample);
    void end();
    bool isActive() const;

    // Area changed since the last call (drawing units); empty when nothing changed.
    QRectF takeChangedRect();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace wp
