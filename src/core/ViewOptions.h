#pragma once

#include <QImage>

#include "core/Types.h"

#include <QColor>
#include <QPointF>
#include <QVector>

namespace wp {

struct OnionSkinSettings {
    enum class Mode {
        Wash, // Tinted (red before, green after)
        Outline, // Tinted outlines only
        Original, // Original colours, faded
        KeyColours, // Every drawing gets its own colour from a palette of 6
    };
    using MarkFilter = wp::MarkFilter;

    bool enabled = false;
    int previous = 2; // How many drawings/frames before
    int next = 2; // How many after
    bool registered = false; // Show neighbouring drawings at the current pose.
    QImage previousCut, nextCut; // Session-only adjacent cut frames
    bool byDrawings = true; // Count unique drawings (skip holds) instead of frames
    bool cycle = false; // Wrap neighbouring frames across the scene boundary.
    double opacity = 0.5; // Nearest skin; farther ones fade out
    Mode mode = Mode::Wash;
    MarkFilter markFilter = MarkFilter::All;
    bool allLayers = false; // Onion-skin every visible drawing layer, not just the current one
    QColor previousColor { 230, 60, 60 };
    QColor nextColor { 40, 170, 80 };
    // Opacity per offset (index 0 = nearest drawing/frame), 0..1. Used instead
    // of `opacity` and the automatic fade when an entry exists for the offset.
    QVector<double> previousOpacities;
    QVector<double> nextOpacities;
    // How much farther skins fade: 0 = all as strong as the nearest, 1 = evenly down.
    double falloff = 1.0;
    bool behind = false; // Under the current drawing instead of over it
    // A skin moved aside (off the pegs), in stage coordinates, by offset.
    QVector<QPointF> previousShifts;
    QVector<QPointF> nextShifts;

    QPointF shift(bool before, int distance) const
    {
        const QVector<QPointF> &v = before ? previousShifts : nextShifts;
        return distance >= 1 && distance <= v.size() ? v[distance - 1] : QPointF();
    }
    void setShift(bool before, int distance, const QPointF &by)
    {
        QVector<QPointF> &v = before ? previousShifts : nextShifts;
        if (distance < 1)
            return;
        if (v.size() < distance)
            v.resize(distance);
        v[distance - 1] = by;
    }

    // Palette of the KeyColours mode: red, blue, green, orange, purple, teal.
    static constexpr int kKeyColourCount = 6;
    static QColor keyColour(int index)
    {
        static const int rgb[kKeyColourCount][3] = { { 230, 60, 60 }, { 60, 120, 235 },
            { 50, 175, 90 }, { 240, 150, 40 }, { 160, 90, 220 }, { 30, 175, 175 } };
        const int i = ((index % kKeyColourCount) + kKeyColourCount) % kKeyColourCount;
        return QColor(rgb[i][0], rgb[i][1], rgb[i][2]);
    }
};

// Paint check views (G123): view-only render modes that never change the document.
enum class CheckView {
    None,
    Gap, // Unpainted transparent pixels enclosed by lines or between fills
    Fill, // Every fill in its own flat colour
    Ink, // Lines only, in one colour
    Paint, // Fills only
    Transparency, // Transparent pixels shown as a checkerboard
    BlackBackground,
};

struct ViewOptions {
    int viewNode = 0; // The canvas shows this node's picture (core/nodes)
    enum class GridType {
        Square,
        Field12, // Classic 12-field chart
        Field16, // 16-field chart
    };

    bool lightTable = false; // Fade layers other than the current one
    double lightTableOpacity = 0.35;
    bool showGrid = false;
    GridType gridType = GridType::Square;
    double gridSpacing = 50.0;
    bool snapToGrid = false;
    bool snapToObjects = false; // Moved selections and shape corners catch what is around
    bool showSafeAreas = false;
    bool showCameraMask = true; // Dim the stage outside the camera frame
    bool showInvisibleStrokes = false; // "Show Strokes" (K)
    bool showGuides = true;
    bool alignWithGuides = false; // Constrain strokes to the active guides
    bool animateMode = true; // Transform changes create keyframes
    // true: a new drawing made on an occupied cell overwrites that cell (the
    // exposure fills in place); false: it is inserted and later cells move down.
    bool overwriteCells = true;
    bool autoCreateDrawing = true; // Drawing on an empty cell creates a drawing
    int newDrawingLength = 1; // Frames a new drawing takes, as far as they are empty
    bool newDrawingOnHold = false; // Drawing on a held frame starts a new drawing
    // Edit the drawings around the playhead together (not saved).
    bool multiFrame = false;
    int multiBefore = 4;
    int multiAfter = 4;
    bool showCurrentArtLayerOnly = false;
    bool hideShyLayers = false; // Timeline/Layers panel hide layers marked shy
    CheckView checkView = CheckView::None; // Paint check view (not saved)
    Uid soloLayer = 0; // When set, only this layer (and its parents) render in the canvas
    QVector<Uid> soloAlso; // More layers shown with `soloLayer`
    double soloDim = 0.0; // Opacity of the other layers while soloing; 0 hides them
};

} // namespace wp
