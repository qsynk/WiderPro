#pragma once

// Rain, fire, smoke and water as drawn animation: flat shapes in a few tones
// from rust/crates/wp-nature, coloured and outlined here.

#include "core/Layer.h"

#include <QColor>
#include <QPainterPath>
#include <QSize>
#include <QVector>

class QPainter;

namespace wp {

// One of the ready ones. Names are translated with "wp::Nature".
struct NatureKind {
    const char *id;
    const char *name;
    double ground; // Where base, ground or water lies, 0..1 from the top
    QRgb colours[3]; // From the outer or far tone to the nearest
    bool outline;
};
const QVector<NatureKind> &natureKinds();
int natureKind(const QString &id); // -1: none
QString natureName(int kind);
GeneratorSettings natureSettings(const QString &id);

struct NatureShape {
    int tone = 0;
    bool outline = false;
    double width = 0; // 0: filled
    double alpha = 1;
    QPolygonF points; // Origin at the middle of the picture
};
// The shapes of a frame; the same in any order and on any thread.
QVector<NatureShape> natureShapes(const GeneratorSettings &g, int frame, double fps, const QSize &camera);
QColor natureColour(const GeneratorSettings &g, int tone);
QColor natureLine(const GeneratorSettings &g);
double natureLineWidth(const QSize &camera);

// In camera coordinates, as a generator layer shows it.
void drawNature(QPainter &p, const GeneratorSettings &g, int frame, double fps, const QSize &camera);

} // namespace wp
