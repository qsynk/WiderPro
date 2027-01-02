#pragma once

// Auto-colour in-betweens (roadmap G127): paints the unfilled closed regions of
// in-between drawings with the colour found at the same position in the
// nearest previous / next key drawing (vector fills or bitmap paint). One undo
// step; the report says how many regions were filled and which were left.

#include "core/Document.h"
#include "tools/inkpaint/FillOps.h"

#include <QString>
#include <QStringList>
#include <functional>

namespace wp::autocolour {

struct Report {
    bool applied = false;
    int drawings = 0; // Drawings that received paint
    int filled = 0; // Regions painted
    int left = 0; // Closed unpainted regions that stayed empty
    int skippedDrawings = 0; // In-betweens without a key to sample
    QStringList notes; // One line per drawing: "2: 3 filled, 1 left (...)"
    QString message;
};
using DoneFn = std::function<void(const Report &)>;

// Whether drawing `name` of `layer` is an in-between (marked I, or unmarked
// between two key drawings in the exposure) and its nearest keys; beside a
// marked in-between any drawing that is none counts as a key. The keys are
// drawing names (empty when there is none on that side).
bool inbetweenKeys(const Layer &layer, const QString &name, QString *prevKey, QString *nextKey);

// The colour of a key's paint at `local` (drawing coordinates), if any. `id`
// is the palette id when the paint is a vector fill (or matches a swatch).
struct KeyColour {
    QColor colour;
    ColorId id = 0;
};
std::optional<KeyColour> sampleKeyPaint(
    const Drawing &key, const PaletteList &palettes, const QPointF &local);

Report autoColour(Document &doc, fillops::ApplyTo to);
bool autoColourAsync(Document &doc, fillops::ApplyTo to, const DoneFn &done);

} // namespace wp::autocolour
