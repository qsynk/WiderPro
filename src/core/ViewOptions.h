#pragma once

#include "core/Types.h"

#include <QColor>

namespace wp {

struct OnionSkinSettings {
    enum class Mode {
        Wash, // Tinted (red before, green after)
        Outline, // Tinted outlines only
        Original, // Original colours, faded
    };
    enum class MarkFilter {
        All,
        Keys, // Only K drawings
        KeysAndBreakdowns, // K and B drawings
    };

    bool enabled = false;
    int previous = 2; // How many drawings/frames before
    int next = 2; // How many after
    bool byDrawings = true; // Count unique drawings (skip holds) instead of frames
    double opacity = 0.5; // Nearest skin; farther ones fade out
    Mode mode = Mode::Wash;
    MarkFilter markFilter = MarkFilter::All;
    bool allLayers = false; // Onion-skin every visible drawing layer, not just the current one
    QColor previousColor { 230, 60, 60 };
    QColor nextColor { 40, 170, 80 };
};

struct ViewOptions {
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
    bool showSafeAreas = false;
    bool showCameraMask = true; // Dim the stage outside the camera frame
    bool showInvisibleStrokes = false; // "Show Strokes" (K)
    bool showGuides = true;
    bool alignWithGuides = false; // Constrain strokes to the active guides
    bool animateMode = true; // Transform changes create keyframes
    bool autoCreateDrawing = true; // Drawing on an empty cell creates a drawing
    bool showCurrentArtLayerOnly = false;
    bool hideShyLayers = false; // Timeline/Layers panel hide layers marked shy
    Uid soloLayer = 0; // When set, only this layer (and its parents) render in the canvas
};

} // namespace wp
