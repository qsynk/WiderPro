#pragma once

#include "core/Animation.h"
#include "core/Drawing.h"
#include "core/Types.h"

#include <QColor>
#include <QMap>
#include <QPainter>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace wp {

enum class LayerType {
    Drawing, // Holds drawings (cels) exposed over time
    Peg, // Transform-only parent: animates everything under it
    Group, // Folder that groups layers (also has a transform)
};

enum class BlendMode {
    Normal,
    Multiply,
    Screen,
    Overlay,
    Darken,
    Lighten,
    ColorDodge,
    ColorBurn,
    HardLight,
    SoftLight,
    Difference,
    Exclusion,
    Add,
};
QPainter::CompositionMode toCompositionMode(BlendMode mode);
QString blendModeName(BlendMode mode);
QStringList blendModeNames();

// A per-layer image effect applied when compositing the layer.
struct LayerEffect {
    enum class Type {
        Blur, // params: radius
        Glow, // params: radius, intensity (0..2), color
        DropShadow, // params: offsetX, offsetY, radius, color (with alpha)
        ColorAdjust, // params: brightness (-100..100), contrast (-100..100), saturation
                     // (-100..100), hue (-180..180)
        Tint, // params: color, amount (0..1)
    };
    Type type = Type::Blur;
    bool enabled = true;
    QVariantMap params;

    static QString typeName(Type t);
    static LayerEffect create(Type t); // With sensible default params
};

// An extra named layer inside every drawing (cel) of a drawing layer, like a
// layer in an animation folder: rough, clean-up, colour-trace lines, notes...
// Defined once per layer so hiding "Rough" hides the roughs of every cel.
// It renders just in front of its anchor art layer.
struct SubLayerDef {
    enum class Role {
        Normal,
        Rough, // Sketch; left out of final renders unless asked
        ColourTrace, // Colour separation lines (red = highlight, blue = shadow, green...)
        Notes, // Instructions/annotations; never rendered in output
    };

    Uid uid = 0;
    QString name;
    Role role = Role::Normal;
    ArtLayer anchor = ArtLayer::Line;
    ArtMode mode = ArtMode::Vector;
    bool visible = true;
    bool locked = false;
    double opacity = 1.0;

    static QString roleName(Role r);
};

// In-between chart (中割りチャート) drawn next to a key drawing: where the
// in-betweens sit between this key and the next one (0 = this key, 1 = next).
struct InbetweenChart {
    QString fromDrawing;
    QString toDrawing;
    QVector<double> ticks; // Positions of in-betweens, 0..1
};

class Layer {
public:
    explicit Layer(LayerType type = LayerType::Drawing, const QString &name = {});
    ~Layer();
    Layer(const Layer &) = delete;
    Layer &operator=(const Layer &) = delete;

    Uid uid = 0;
    QString name;
    LayerType type = LayerType::Drawing;
    bool visible = true;
    bool locked = false;
    bool expanded = true; // Tree state in the timeline
    QColor tagColor; // Invalid = no tag
    BlendMode blend = BlendMode::Normal;
    LayerTransform transform;
    QVector<LayerEffect> effects;

    // --- Drawing layers --------------------------------------------------
    std::array<ArtMode, kArtLayerCount> artMode { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector,
        ArtMode::Vector };
    QVector<SubLayerDef> subLayers; // Extra sub-layers of every drawing, back to front
    QMap<int, QString> cellNotes; // Timesheet action-column notes by frame (mouth shapes, marks)
    QVector<InbetweenChart> charts; // In-between charts of key drawings
    std::map<QString, Drawing> drawings; // All cels of this element, by name
    QVector<QString> exposure; // Drawing name per frame ("" = empty cell)

    // --- Tree --------------------------------------------------------------
    Layer *parent = nullptr;
    // Children, front to back (index 0 is drawn on top, as in the timeline).
    std::vector<std::unique_ptr<Layer>> children;

    bool isContainer() const { return type != LayerType::Drawing; }
    bool isDrawingLayer() const { return type == LayerType::Drawing; }
    int indexInParent() const;
    int depth() const; // 0 for top-level layers
    bool isAncestorOf(const Layer *other) const;
    bool isEffectivelyVisible() const; // Self and all parents visible
    bool isEffectivelyLocked() const; // Self or any parent locked

    Layer *addChild(std::unique_ptr<Layer> child, int index = -1);
    std::unique_ptr<Layer> takeChild(int index);

    // Maps drawing coordinates of this layer to scene (stage) coordinates.
    QTransform worldTransform(double frame) const;
    double worldOpacity(double frame) const;

    // --- Exposure helpers -----------------------------------------------------
    QString drawingNameAt(int frame) const;
    Drawing *drawingAt(int frame);
    const Drawing *drawingAt(int frame) const;
    Drawing *findDrawing(const QString &name);
    const Drawing *findDrawing(const QString &name) const;
    QStringList drawingNames() const; // Natural order: 1, 2, 10, a, b
    QString nextDrawingName() const; // Highest number + 1
    // First frame of the hold that contains `frame` and its length.
    int exposureStart(int frame) const;
    int exposureLength(int frame) const;
    void resizeExposure(int frameCount);
    // Drawings that are exposed, in order of first appearance.
    QList<int> drawingChangeFrames() const;

    // Deep copy. With newUids every layer gets a new uid (for duplication).
    std::unique_ptr<Layer> clone(bool newUids) const;

    const SubLayerDef *subLayer(Uid uid) const;
    SubLayerDef *subLayer(Uid uid);
};

} // namespace wp
