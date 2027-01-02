#pragma once

// Looks through drawings for what clean-up leaves behind (G139): gaps in the
// line art, specks and small or forgotten unpainted areas. What is safe to
// repair says so: a gap in vector lines gets an invisible closing line, a
// speck goes, a pinhole gets the paint around it. Everything is in drawing
// units.

#include "core/Document.h"

#include <QRectF>
#include <QString>
#include <QVector>

namespace wp::cleancheck {

struct Settings {
    bool gaps = true, specks = true, holes = true;
    double gap = 12; // Open ends this close to another line
    double speck = 6; // Marks no larger than this, away from everything else
    double hole = 12; // Unpainted areas up to this wide are repaired
};

enum class Kind { Gap, Speck, Hole };

struct Finding {
    Uid layer = 0;
    QString drawing;
    int frame = 0; // The first that shows it
    Kind kind = Kind::Gap;
    QRectF box; // Where, in drawing units
    QPointF from, to; // Gap: the two points to join
    bool bitmap = false; // Found in pixels
    bool safe = false; // Can be repaired without guessing
};

QString kindName(Kind kind);

// Of one drawing (its art layers; sub-layers hold notes and roughs).
QVector<Finding> checkDrawing(const Drawing &drawing, const PaletteList &palettes, const Settings &settings);

// The drawings to look through: of that layer, or of every drawing layer (0),
// each once, in the order they are first shown.
struct Cel {
    Uid layer = 0;
    QString drawing;
    int frame = 0;
};
QVector<Cel> cels(const Scene &scene, Uid layer = 0);
// All of one cel, with its frame filled in.
QVector<Finding> checkCel(const Scene &scene, const Cel &cel, const Settings &settings);
// All at once.
QVector<Finding> check(const Scene &scene, const Settings &settings, Uid layer = 0);

// Repairs the safe ones among `findings` as one undo step; returns how many.
// Drawings on locked layers are left alone.
int repair(Document &doc, const QVector<Finding> &findings);

} // namespace wp::cleancheck
