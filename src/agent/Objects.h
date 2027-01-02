#pragma once

#include "agent/Wpl.h"
#include "core/Scene.h"

namespace wp {
struct BrushPreset;
}

namespace wp::agent {

// ---- Words of the language ----------------------------------------------------------

QColor readColor(const QString &text); // #RGB, #RRGGBB, #RRGGBBAA or a name
QColor mixed(const QColor &a, const QColor &b, double t);

struct Ramp {
    bool radial = false;
    QPointF from, to; // Grid
    QGradientStops stops;
};
// "lin x1 y1 x2 y2 0 #aaa 1 #bbb" or "rad cx cy r 0 #aaa 1 #bbb". Returns what is wrong.
QString readRamp(const QStringList &words, Ramp *ramp);

const BrushPreset *findBrush(const QString &name); // Id, id without "builtin.", or name
QStringList closeBrushes(const QString &name); // A few to suggest
bool setBrushValue(BrushPreset &brush, const QString &key, double value);
QString brushKeys();

// What layer options such as "op=60", "clip" or "in=12" do.
struct LayerChange {
    QVector<std::function<void(Layer &)>> apply;
    Uid in = 0, above = 0, below = 0;
};
bool layerOption(const Document &doc, const QString &word, LayerChange *change, QString *why);
QString moveLayer(Document &doc, Uid uid, const LayerChange &change);

// ---- Changing what is there ------------------------------------------------------------

bool isObjectOperation(const QString &verb);
// The level of a drawing by its name or number (ArtLayer); -1: no such level.
int artLevel(const QString &name);
bool isScriptControl(const QString &verb); // Verbs of control() that may stand in a script
// rm, move, turn, size, paint, width, rep, z, cp, lay, lay-, fx+, fx, fx-.
Reply editObjects(const AppContext &ctx, const QString &line, double grid, Memory &memory,
    QVector<Uid> *made);

// ---- Looking -----------------------------------------------------------------------------

Reply listObjects(Document &doc, const QStringList &words, double grid);
Reply showObject(Document &doc, const QString &id, double grid);
// Counts and extent of what a drawing holds: "2 lines 1 fill box 10 10 300 200".
QString contents(const Drawing &drawing, const QTransform &toGrid);
QTransform gridToLocal(const Scene &scene, const Layer &layer, int frame, double grid);

} // namespace wp::agent
