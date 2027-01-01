#pragma once

#include "core/Document.h"

#include <QColor>
#include <QString>
#include <QVector>

#include <optional>
#include <utility>

// What is done with the colours of the art itself: replacing one with another,
// tying freely chosen colours to palette colours, and collecting them.
namespace wp::colourops {

enum class Scope {
    Drawing, // The drawing shown on the current layer
    Layer, // Every drawing of the current layer (of a folder: all inside)
    Scene, // Every drawing of the open timeline
};

// The drawings of a scope, as (layer, drawing name). Locked layers are left
// out unless `withLocked` (for what only reads); `locked` counts those left out.
QVector<std::pair<Uid, QString>> drawingsIn(
    const Document &doc, Scope scope, int *locked = nullptr, bool withLocked = false);

struct Hits {
    int objects = 0; // Lines and fills
    qint64 pixels = 0; // Of painted art
    int drawings = 0;
    bool none() const { return objects == 0 && pixels == 0; }
};

// Changes `from` into `to` in one drawing: lines and fills by their colour,
// painted pixels that are within `tolerance` (0..100) of it. With `dryRun`
// only counts.
struct Replacement {
    ColorId from = 0, to = 0;
    QColor fromColour, toColour;
    int tolerance = 8;
};
Replacement replacement(const Document &doc, ColorId from, ColorId to, int tolerance);
void replaceInDrawing(wp::Drawing &drawing, const Replacement &r, bool dryRun, Hits *hits);

// One undo step.
Hits replaceColour(Document *doc, const Replacement &r, Scope scope);

// Ties art drawn with a free colour to the palette colour that looks the same,
// or (with `only`) to that one colour. Works on the selection when there is one
// (of the shown drawing), else on the current layer. Returns how many lines and
// fills changed; one undo step.
int linkColours(Document *doc, ColorId only = 0);
// The other way round: the art keeps its look and no longer follows the palette.
int unlinkColours(Document *doc, ColorId only = 0);

// The colours of a layer or the scene that no palette has yet: those of lines
// and fills, then the main colours of the painted art.
QVector<QColor> collectColours(const Document &doc, Scope scope);
// Puts them into a new palette; 0 when there is nothing to collect.
Uid collectIntoPalette(Document *doc, Scope scope, const QString &name = {});

// Deletes palette colours. Art drawn with one of them keeps its look as a free
// colour instead of losing it. One undo step.
int removeColours(Document *doc, Uid palette, const QVector<ColorId> &ids);
bool removePalette(Document *doc, Uid palette);

} // namespace wp::colourops
