#pragma once

#include "core/Document.h"

#include <QHash>
#include <QSet>
#include <QString>

namespace wp::colourops {

// All functions change the scene through Document (undoable). Palette-level
// operations return the new palette uid (0 on failure).

Uid addPalette(Document *doc, const QString &name);
// Same ColorIds: for day/night variants (the higher palette in the list wins).
Uid clonePalette(Document *doc, Uid source, const QString &name = {});
// Same colours, new ColorIds.
Uid duplicatePalette(Document *doc, Uid source, const QString &name = {});
bool renamePalette(Document *doc, Uid uid, const QString &name);
bool deletePalette(Document *doc, Uid uid); // Refuses to delete the last palette
bool movePalette(Document *doc, Uid uid, int delta); // -1 = higher priority
Uid importPalette(Document *doc, const QString &path, QString *error = nullptr);
bool exportPalette(const Document *doc, Uid uid, const QString &path, QString *error = nullptr);

ColorId addSwatch(Document *doc, Uid palette, const QString &name, const QColor &color);
bool renameSwatch(Document *doc, Uid palette, ColorId id, const QString &name);
bool deleteSwatch(Document *doc, Uid palette, ColorId id);
ColorId duplicateSwatch(Document *doc, Uid palette, ColorId id);
bool setSwatchProtected(Document *doc, Uid palette, ColorId id, bool on);
bool moveSwatch(Document *doc, Uid palette, int from, int to);
// Replaces type/colour/stops/angle of swatch `s.id` (keeps name and protection).
bool setSwatchLook(Document *doc, Uid palette, const Swatch &s, const QString &mergeKey);

// --- Order and use -----------------------------------------------------------
// Where a colour is used in the drawings of the open timeline.
struct Usage {
    int objects = 0; // Strokes and fills
    int drawings = 0;
};
QHash<ColorId, Usage> colourUsage(const Scene &scene);

enum class SortBy { Hue, Lightness, Name, Use };
// One undo step; false when the order is already like that.
bool sortPalette(Document *doc, Uid palette, SortBy by);
// Takes `ids` out of `from` and puts them in front of the colour now at `index`
// of `to` (which may be the same palette). One undo step. The last palette
// entry may leave a palette; the colours keep their ids, so drawings follow.
bool moveColours(Document *doc, Uid from, const QVector<ColorId> &ids, Uid to, int index);
bool movePaletteTo(Document *doc, Uid uid, int index);
int deleteSwatches(Document *doc, Uid palette, const QVector<ColorId> &ids);

// --- Tint -------------------------------------------------------------------
struct TintParams {
    QColor tint = Qt::red;
    double amount = 0; // 0..100 %: blend towards `tint`
    double hueShift = 0; // degrees -180..180
    double saturationShift = 0; // -100..100
    double valueShift = 0; // -100..100
    bool isNoop() const
    {
        return amount == 0 && hueShift == 0 && saturationShift == 0 && valueShift == 0;
    }
};
QColor tintColor(const QColor &c, const TintParams &p);
Swatch tintSwatch(const Swatch &s, const TintParams &p);
// Applies to `ids` (empty = every swatch of the palette) in one undo step.
int applyTint(Document *doc, Uid palette, const QSet<ColorId> &ids, const TintParams &p);

// --- Recolour ---------------------------------------------------------------
// Replaces colour `from` by `to` in every stroke and fill of all drawings of all
// drawing layers (or only the current layer). One undo step. Returns the number
// of drawings changed.
int recolourDrawings(Document *doc, ColorId from, ColorId to, bool currentLayerOnly);

// --- Used last --------------------------------------------------------------
// Puts the colour first in the list of recent colours, which is kept between
// sessions (preference "colour/history").
void rememberColour(const QColor &color);

} // namespace wp::colourops
