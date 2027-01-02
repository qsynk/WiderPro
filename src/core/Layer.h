#pragma once

#include "core/Animation.h"
#include "core/Drawing.h"
#include "core/SymbolInstance.h"
#include "core/Types.h"

#include <QColor>
#include <QDate>
#include <QJsonObject>
#include <QMap>
#include <QPainter>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace wp {

class Scene3D;
struct Rig;

// Describes one parameter of an effect or generator so panels can build
// editors generically.
struct ParamSpec {
    enum class Kind {
        Number,
        Color,
        Bool,
        Choice, // QString value, one of `choices`
        Curve, // QVariantList of [x, y] points in 0..1 (core/EffectParams.h), a ResponseCurve
        Layer, // Another layer's uid as a string (picker in the effects UI); "" = none
        ColorMap, // QVariantList of colour override pairs (core/EffectParams.h)
    };
    QString key;
    QString label;
    Kind kind = Kind::Number;
    double min = 0;
    double max = 1;
    int decimals = 0;
    QStringList choices;
    bool choicesAreKeys = false; // true: choices are untranslated keys stored as strings
};

enum class LayerType {
    Drawing, // Holds drawings (cels) exposed over time
    Peg, // Transform-only parent: animates everything under it
    Group, // Folder that groups layers (also has a transform)
    Adjustment, // Applies its effects to everything below it in the same parent
    Generator, // Procedural content: para gradients, light leaks, particles...
    Instance, // One of the project's symbols (core/Symbols.h). Saved as a number: append only
};
QString layerTypeName(LayerType type);

// Settings of a Generator layer (procedural content rendered per frame).
struct GeneratorSettings {
    enum class Type {
        Gradient, // "Para": linear/radial colour gradient overlay. params: color1, color2, angle,
                  // radial, centerX/Y, radius
        Solid, // params: color
        Noise, // Animated value noise. params: scale, contrast, color, seed, speed
        LightLeak, // Soft animated colour blobs. params: color1, color2, intensity, speed, seed
        Particles, // Sparkles/dust/snow/rain/fireworks. params: preset, count, size, speed, color,
                   // seed, spread, gravity
        SpeedLines, // Radial or parallel speed lines. params: mode, count, color, centerX/Y,
                    // innerRadius, thickness, seed
        LensFlare, // params: x, y, color, intensity, rays
        Space3D, // A 3D scene in `space` (core/Scene3D.h), seen by its own camera
        Nature, // Drawn rain, fire, smoke, water (render/Nature.h). params: nature, amount,
                // size, speed, wind, height, tones, color1-3, outline, step, seed
    };
    Type type = Type::Gradient;
    QVariantMap params;
    // Space3D only. Never changed in place: a change makes a new one.
    std::shared_ptr<const Scene3D> space;
    // Values of the 3D scene that change over time, by path ("obj/Cube/rot/y",
    // "cam/fov"; see docs/3D.md).
    QMap<QString, AnimatedValue> tracks;

    static QString typeName(Type t);
    static GeneratorSettings create(Type t); // Sensible defaults
    static QVector<ParamSpec> paramSpecs(Type t);
    static QVector<Type> allTypes();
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
    // Stored by numeric value in .wpro. Append new modes after existing ones.
    LinearBurn,
    Subtract,
    Divide,
    GlowDodge,
    AddGlow,
    VividLight,
    LinearLight,
    PinLight,
    HardMix,
    Hue,
    Saturation,
    Color,
    Brightness,
    DarkerColor,
    LighterColor,
    PassThrough,
};
QPainter::CompositionMode toCompositionMode(BlendMode mode);
QString blendModeName(BlendMode mode);
QStringList blendModeNames();

// Layer mask (Clip Studio / Photoshop style), also used as a per-effect
// filter mask (G166). `outsideVisible` is the mask's base state (reveal all or
// hide all); the alpha of `art.bitmap` marks where it differs: with a
// reveal-all mask painted pixels hide the target, with a hide-all mask they
// reveal it. Growing the bitmap (transparent pixels) therefore never changes
// what shows. Static over the cut; in the layer's own coordinates when linked
// (it follows the layer's transform), otherwise in stage coordinates. Edited
// with the bitmap tools while Document::editingMask() is on: the brush reveals
// and the eraser hides (DrawingEdit::maskInvertsPaint()).
struct LayerMask {
    ArtContent art; // Only the bitmap is used
    bool enabled = true;
    bool linked = true;
    bool outsideVisible = true;

    // Visibility at a point in mask coordinates (0..1).
    double coverageAt(const QPointF &maskPos) const;
    // Reveals or hides everything (clears the bitmap).
    void fill(bool visible);
    void invert() { outsideVisible = !outsideVisible; }
};

// A per-layer image effect applied when compositing the layer.
struct LayerEffect {
    enum class Type {
        Blur, // params: radius
        Glow, // params: radius, intensity (0..2), color
        DropShadow, // params: offsetX, offsetY, radius, color (with alpha)
        ColorAdjust, // params: brightness (-100..100), contrast (-100..100), saturation
                     // (-100..100), hue (-180..180)
        Tint, // params: color, amount (0..1)
        // Satsuei / compositing effects (render/Effects.cpp)
        Diffusion, // Soft glow (anime "diffusion"). params: radius, intensity, mode (0 screen, 1
                   // lighten), threshold
        Bloom, // Bright-pass glow. params: threshold (0..1), radius, intensity, color
        ChromaticAberration, // params: amount (px), angle
        FilmGrain, // params: amount, size, monochrome, animated
        PaperTexture, // Paper/canvas grain over flat colour. params: amount, scale, seed
        Vignette, // params: amount, softness, color
        MotionBlur, // Directional blur. params: angle, distance
        ColorGrade, // params: lift, gamma, gain (colours), saturation, temperature, tint
        Outline, // Line around the alpha edge. params: width, color
        Posterize, // params: levels
        // Colour adjustments, blurs and scene-driven effects (appended: saved to files)
        ToneCurve, // params: master, red, green, blue (curves)
        Levels, // params: channel (0 RGB, 1 R, 2 G, 3 B), inBlack, inWhite, gamma, outBlack, outWhite
        ColorBalance, // params: shadows/midtones/highlights x CR/MG/YB (-100..100), preserveLuminosity
        RadialBlur, // Zoom blur. params: centerX, centerY (stage), amount (%), quality
        SpinBlur, // params: centerX, centerY (stage), angle (degrees), quality
        MatteTone, // Tone / highlight driven by a matte layer. params: matte (layer uid), mode
                   // (0 tone, 1 highlight), color, opacity, softness
        ColourOverride, // Remaps palette colours while drawing. params: pairs, tolerance
        GradientMap, // Shadows and highlights mapped by luminance
        Binarization,
        InvertColours,
        VolumeLight = 25, // Stage-space point light over alpha or luminance relief
        LiquidShapes = 26, // Soft union of nearby silhouettes
        // From 27 on effects have no name here: see effectInfo() and the list in
        // rust/crates/wp-fx/src/catalog.rs. The numbers are saved in files.
    };
    Type type = Type::Blur;
    bool enabled = true;
    QVariantMap params;
    // Parameters that change over time, by key. Numbers have one track, colours
    // four: "color.r", ".g", ".b" and ".a" (0..255). `params` keeps the value
    // that counts while a track has no keys.
    QMap<QString, AnimatedValue> tracks;
    // Optional per-effect filter mask (G166): limits where this effect applies
    // on the layer. Unset = unmasked (full layer, matching older project files).
    std::optional<LayerMask> mask;

    bool hasActiveMask() const { return mask && mask->enabled; }

    static bool canAnimate(ParamSpec::Kind kind);
    bool isAnimated() const;
    bool isAnimated(const QString &key) const; // Of a parameter, a colour as a whole
    bool hasKeyAt(const QString &key, int frame) const;
    // The parameters as they are at `frame`.
    QVariantMap paramsAt(double frame) const;
    // The effect standing still as it is at `frame`.
    LayerEffect at(double frame) const;
    // Changes a parameter: its value, or the key at `frame` when it is animated.
    void setParam(const QString &key, const QVariant &value, int frame);
    // Turns the value at `frame` into a key.
    void addKey(const QString &key, int frame);
    void removeKey(const QString &key, int frame); // The last one leaves its value
    void clearKeys(const QString &key, int frame); // Keeps the value at `frame`
    QVector<int> keyFrames(const QString &key = {}) const; // Sorted; empty key: of all

    static QString typeName(Type t);
    static LayerEffect create(Type t); // With sensible default params
    static QVector<ParamSpec> paramSpecs(Type t);
    static QVector<Type> allTypes();
    // Effects that act on a rendered image (everything but the two that need
    // the scene or the drawing itself: MatteTone and ColourOverride).
    static bool isImageEffect(Type t);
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
        ColorizeMask, // Colour key strokes that generate flats on Colour art; never rendered in output
    };

    Uid uid = 0;
    QString name;
    Role role = Role::Normal;
    ArtLayer anchor = ArtLayer::Line;
    ArtMode mode = ArtMode::Bitmap; // New sub-layers are raster; files without "mode" load as vector
    bool visible = true;
    bool locked = false;
    double opacity = 1.0;

    bool editorOnly() const { return role == Role::Notes || role == Role::ColorizeMask; }
    static QString roleName(Role r);
};

// In-between chart (中割りチャート) drawn next to a key drawing: where the
// in-betweens sit between this key and the next one (0 = this key, 1 = next).
struct InbetweenChart {
    QString fromDrawing;
    QString toDrawing;
    QVector<double> ticks; // Positions of in-betweens, 0..1
};

// Director correction layer (G182): marks a drawing layer as a correction
// (retake notes drawn over the animation) by a named reviewer. Drawn in its
// colour on the canvas, left out of output renders unless asked.
struct CorrectionInfo {
    enum class Role {
        AnimationDirector,
        EpisodeDirector,
        ChiefAnimator,
        Custom, // `customRole` names it
    }; // Saved as integers: append only
    Role role = Role::AnimationDirector;
    QString customRole;
    QString author;
    QColor color = QColor(230, 40, 40);
    QDate date; // Invalid = unset

    static QString roleName(Role r);
    QString roleLabel() const; // Custom role text or the role name
};

struct CelPlayback {
    enum class Mode { Normal, Offset, Fixed, Reverse, PingPong };
    Mode mode = Mode::Normal;
    int offset = 0; // Fixed source frame, or offset added to the playhead
    int first = 0;
    int last = -1; // -1 means the last frame of this timeline
    int sourceFrame(int frame, int count) const;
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
    bool shy = false; // Hidden from the timeline when "hide shy layers" is on
    QColor tagColor; // Invalid = no tag
    BlendMode blend = BlendMode::Normal;
    LayerTransform transform;
    std::shared_ptr<const Rig> rig;
    int rigidJoint = -1; // Index in the parent folder rig
    QVector<LayerEffect> effects;
    GeneratorSettings generator; // Generator layers only
    SymbolInstance instance; // Instance layers only

    // --- Clip Studio-style layer settings --------------------------------
    std::optional<LayerMask> mask;
    // Clipped to the nearest layer below in the same parent that is not
    // itself clipped (the base): drawn only where the base has pixels, with
    // the base's opacity and blend mode applied to the whole clip group.
    bool clipToBelow = false;
    bool lockAlpha = false; // Bitmap painting keeps each pixel's alpha
    // Fill, magic wand and anti-overflow read the lines of reference layers.
    bool reference = false;
    bool draft = false; // Shown while working; left out of exports and fills
    QColor tint; // Invalid = none: the art is drawn in its own colours
    double tintAmount = 0.5; // 0..1, how far towards `tint`
    bool followLength = false; // The last drawing is held when the scene gets longer
    // Hidden drawing layer that stores a saved selection (G12): its bitmap
    // alpha is the selection, in stage coordinates. Never rendered.
    bool selectionStore = false;
    bool selectionOutside = false; // The saved selection also covers everything outside its bitmap
    // Director correction layer (G182); null = an ordinary layer.
    std::optional<CorrectionInfo> correction;
    QString fileSource; // External image/PSD with an embedded fallback drawing
    QString fileDrawing;
    double fileScale = 1.0; // Stage resolution relative to the linked source
    bool monochrome = false; // Threshold the rendered cel before effects, preserving the artwork.
    // Wrap-around canvas (G159): the layer's bitmap is shown tiled around
    // itself on the canvas and bitmap edits that cross a tile edge wrap to the
    // opposite side. The tile is wrapTileWidth x wrapTileHeight drawing units
    // centred on the drawing's origin; 0 means the camera size. Exports ignore it.
    bool wrapAround = false;
    int wrapTileWidth = 0;
    int wrapTileHeight = 0;
    // What a comic tool keeps editable about this layer: a panel's frame
    // ("panel", "panelBorder"), a screentone ("tone"), effect lines ("lines").
    QJsonObject comic;

    // --- Drawing layers --------------------------------------------------
    // New drawing layers are raster (bitmap) by default. Projects saved before
    // this default changed always store their modes, and files without the
    // "artMode" key load as vector (ProjectIO), so old work opens unchanged.
    std::array<ArtMode, kArtLayerCount> artMode { ArtMode::Bitmap, ArtMode::Bitmap, ArtMode::Bitmap,
        ArtMode::Bitmap };
    QVector<SubLayerDef> subLayers; // Extra sub-layers of every drawing, back to front
    QMap<int, QString> cellNotes; // Timesheet action-column notes by frame (mouth shapes, marks)
    QVector<InbetweenChart> charts; // In-between charts of key drawings
    std::map<QString, Drawing> drawings; // All cels of this element, by name
    CelPlayback playback;
    int sourceFrame(int frame) const { return playback.sourceFrame(frame, int(exposure.size())); }
    QVector<QString> exposure; // Drawing name per frame ("" = empty cell)

    // --- Tree --------------------------------------------------------------
    Layer *parent = nullptr;
    // Set on the root only: the scene whose camera gives layers their depth.
    const class Scene *stage = nullptr;
    // Children, front to back (index 0 is drawn on top, as in the timeline).
    std::vector<std::unique_ptr<Layer>> children;

    bool isContainer() const { return type == LayerType::Peg || type == LayerType::Group; }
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
    // Holds the last drawing to the end of the exposure.
    static void holdLastDrawing(QVector<QString> &exposure);
    // The effects as they are rendered: `effects`, then the layer's tint.
    QVector<LayerEffect> shownEffects() const;
    // Drawings that are exposed, in order of first appearance.
    QList<int> drawingChangeFrames() const;

    // Deep copy. With newUids every layer gets a new uid (for duplication).
    std::unique_ptr<Layer> clone(bool newUids) const;
    // Copy with the same uids that holds only the drawings shown at `frame`
    // (exposures are complete). Cheap however many cels the layer has.
    std::unique_ptr<Layer> cloneForFrame(int frame) const;

    const SubLayerDef *subLayer(Uid uid) const;
    SubLayerDef *subLayer(Uid uid);

    // --- Clipping ---------------------------------------------------------
    // The base this layer is clipped to (null when not clipped or when no
    // layer below can serve as a base: then it draws unclipped).
    const Layer *clipBase() const;
    // True when the sibling directly above is clipped onto this layer.
    bool isClipBase() const;
    // True when `l` must be drawn to show this layer on its own (solo, "refer
    // to the editing layer"): the layer itself, anything inside it, and the
    // other members of its clip group (its base and the layers clipped to it).
    bool soloIncludes(const Layer *l) const;
    bool hasActiveMask() const { return mask && mask->enabled; }
};

} // namespace wp
