#pragma once

#include "core/Scene.h"
#include "core/ViewOptions.h"

#include <QImage>
#include <QThreadPool>
#include <QPainter>

#include <array>
#include <functional>
#include <optional>

namespace wp {

struct ColorOverrideMap;
class SymbolPictures;
namespace nodes {
    class Cache;
}

// How to draw one drawing (normal, onion skin, light table...).
struct DrawingStyle {
    double opacity = 1.0;
    std::optional<QColor> tint; // Draw everything in this colour (onion-skin wash)
    bool outlineOnly = false; // Skip fills and bitmaps
    bool showInvisible = false; // Show invisible paint-boundary strokes
    std::array<bool, kArtLayerCount> artVisible { true, true, true, true };
    // Remaps palette colours while drawing (Colour Override effect); not owned.
    const ColorOverrideMap *colorOverride = nullptr;
    // Paint check views (G123): which kinds of art are drawn. Fills / strokes /
    // bitmap pixels can be left out, and fills (and bitmap colours) can be drawn
    // each in a distinct flat colour.
    bool skipFills = false;
    bool skipStrokes = false;
    bool skipBitmap = false;
    bool flatFills = false;
    int flatSalt = 0; // Varies the flat colours between art layers
    // Wrap-around canvas (G159): when not null, drawCel repeats the cel around
    // this tile (drawing coordinates), each copy clipped to its own cell. Set
    // for the canvas only; output rendering never tiles.
    QRectF wrapTile;
    // For animated line modifiers. Standalone thumbnails show the finished line.
    const Layer *timingLayer = nullptr;
    int frame = -1;
    int rigFrame = -1;
};

class Renderer {
public:
    struct Options {
        bool drawBackground = true;
        bool showInvisible = false;
        // Light table: layers other than `focusLayer` are drawn at this opacity.
        Uid focusLayer = 0;
        double otherLayersOpacity = 1.0;
        // Solo: layers this turns down are drawn at `unlitOpacity` (null: all as they are).
        std::function<bool(const Layer &)> lit;
        double unlitOpacity = 1.0;
        // Only the current art layer of the focus layer is drawn at full opacity.
        std::optional<ArtLayer> focusArtLayer;
        bool applyEffects = true;
        // Rendering for export: Notes sub-layers are left out, and Rough ones
        // unless includeRoughs is set.
        bool output = false;
        bool includeRoughs = false;
        // Output renders leave director correction layers out (G182) unless set.
        bool includeCorrections = Scene::includeCorrectionsInOutput();
        // Render the layer even when it is hidden (matte layers are usually hidden).
        bool ignoreVisibility = false;
        // Optional filter: return false to skip a drawing layer.
        std::function<bool(const Layer &)> filter;
        // Show this drawing layer at another frame than the one being drawn
        // (filtered playback flips one layer; -1 = off). Serial path only.
        Uid frameOverrideLayer = 0;
        int frameOverride = -1;
        // Paint check view (G123); the drawing modes make drawLayer draw drawing
        // layers through the check path (no effects, blend modes or masks).
        CheckView checkView = CheckView::None;
        // Inside a symbol: the colours of the picture it stands in.
        const PaletteList *palettes = nullptr;
        // Set while a folder with many instances is drawn (render/SymbolPictures.h).
        SymbolPictures *pictures = nullptr;
        // The scene's node graph takes the place of the layer stack (render/nodes).
        bool nodes = true;
        // Canvas only: pictures kept between paints, with the layers' change stamps.
        nodes::Cache *nodeCache = nullptr;
        std::function<quint64(Uid)> layerStamp;
        int viewNode = 0; // Canvas only: show this node's picture
    };

    // The colour of the Ink check view's lines, and of the Gap check's highlight.
    static QColor checkInkColour() { return QColor(0, 0, 0); }
    static QColor checkGapColour() { return QColor(255, 0, 255); }
    // Flat colour of the `index`th fill in the Fill check view.
    static QColor checkFillColour(int index, int salt);
    // Paints the camera area's background for the current check view.
    static void paintCheckBackground(QPainter &p, const QPolygonF &area, CheckView view,
        const QColor &sceneBackground);
    // Pixels (alpha < 8) of a rendered layer that no transparent path connects
    // to the image border: the unpainted areas enclosed by lines or fills.
    // Returns the number of enclosed pixels; with `highlight` they are set to
    // checkGapColour().
    static int markEnclosedGaps(QImage &image, bool highlight);

    // Draws one art layer / drawing in its local coordinates (the painter is
    // already transformed into the drawing's space).
    static void drawArt(QPainter &p, const ArtContent &art, const PaletteList &palettes,
        const DrawingStyle &style = {});
    // Draws a drawing with its layer's sub-layers (each in front of its anchor
    // art layer). `focusArt` dims every other art layer (highlight mode).
    static void drawCel(QPainter &p, const Layer &layer, const Drawing &drawing,
        const PaletteList &palettes, const DrawingStyle &style, bool output = false,
        bool includeRoughs = false, std::optional<ArtLayer> focusArt = {});
    static void drawDrawing(QPainter &p, const Drawing &drawing, const PaletteList &palettes,
        const DrawingStyle &style = {});

    // Draws all visible layers at `frame` in stage coordinates, using the
    // painter's current transform as the stage-to-device mapping.
    static void drawStage(QPainter &p, const Scene &scene, int frame, const Options &options);

    // Draws one layer (and, for containers, its children) in stage coordinates.
    static void drawLayer(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const Options &options, double opacityFactor = 1.0);

    // One turn of the loop that draws a folder: `parent`'s child at `index`
    // laid onto what the painter holds, with its clip group. An adjustment
    // layer changes `accumulator`, the image the painter paints on.
    static void drawChild(QPainter &p, const Scene &scene, const Layer &parent, size_t index,
        int frame, const Options &options, double opacityFactor, QImage *accumulator);
    // Runs the enabled effects of `owner` over an image, as a layer's own.
    static void applyEffectsOf(QImage &image, const Layer &owner, const Scene &scene, int frame,
        const Options &options, const QTransform &stageToDevice, QPainter::RenderHints hints,
        double pixelsPerUnit)
    {
        applyLayerEffects(image, owner, scene, frame, options, stageToDevice, hints, pixelsPerUnit);
    }

    // Onion skins of `layer` around `frame` (stage coordinates).
    static void drawOnionSkins(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const OnionSkinSettings &settings);

    // Parallel rendering. True when every layer `options` would draw can be
    // rasterised in independent horizontal bands: drawing layers and plain
    // containers only. Effects, blend modes, adjustment layers and
    // generators composite through full-frame offscreens (and blurs need
    // neighbouring pixels), so they keep the serial path.
    // Drops the per-thread caches (recoloured bitmaps) of every render thread, each
    // one the next time it renders. Call when the scene is replaced.
    static void clearThreadCaches();
    // Multiplies `img` by the layer's mask (a no-op without an active mask).
    // `stageToDevice` maps stage coordinates to the pixels of `img`.
    static void applyLayerMask(QImage &img, const Layer &layer, int frame,
        const QTransform &stageToDevice);
    static bool canRenderInBands(const Scene &scene, const Options &options);
    // The same for what lies under one layer.
    static bool canRenderInBands(const Layer &layer, const Options &options);

    // Fills `image` by calling `paint` once per horizontal band on the render
    // thread pool, each with a painter clipped to its band; the bands split
    // the pixels exactly, so the result equals one call on the whole image.
    // `scene` at `frame` is what `paint` draws (used to skip, per band, what
    // the band does not cover); `drawnLayers`, if given, says which layers
    // `paint` draws (the others are not measured). `paint` must only read shared state and must
    // not change the clip. Returns false (and paints nothing) when the image
    // cannot be banded.
    static bool renderInBands(QImage &image, const Scene &scene, int frame,
        const std::function<void(QPainter &)> &paint,
        const std::function<bool(const Layer &)> &drawnLayers = {});
    // The pool parallel renders run on (threads never expire).
    static QThreadPool *renderThreadPool();

    // Final image of `frame` seen through the camera. `scale` resizes the output.
    static QImage renderFrame(
        const Scene &scene, int frame, double scale = 1.0, bool transparent = false);

    // Small preview of a drawing (thumbnails), fitted into `size`. Draws the
    // visible sub-layers of `layer` in the same order as the canvas (drawCel).
    static QImage renderThumbnail(const Layer &layer, const Drawing &drawing,
        const PaletteList &palettes,
        const QSize &size, const QColor &background = Qt::white, int frame = 0);

    // Applies a layer effect to an image (premultiplied ARGB, device pixels).
    // `pixelsPerUnit` converts effect sizes from scene units to pixels.
    // `stageToPixel` maps stage units to image pixels (blur centres); without
    // it the stage origin is the image centre. MatteTone and ColourOverride
    // need the scene and the drawing, so they are not applied here.
    // `keepAlpha` stops effects that paint over the whole image (vignette, film
    // grain) from adding coverage where the image is transparent.
    static void applyEffect(QImage &image, const LayerEffect &effect, double pixelsPerUnit,
        int frame = 0, const QTransform *stageToPixel = nullptr, bool keepAlpha = false,
        double fps = 24.0);
    static void boxBlur(QImage &image, int radius);

    // `layer` drawn alone onto a transparent image the size of the painter's
    // device: content, effects and mask, without its own opacity and blend
    // mode. Null when it draws nothing or the device cannot composite.
    static QImage renderIsolated(
        QPainter &p, const Scene &scene, const Layer &layer, int frame, const Options &options);

private:
    // Runs the enabled effects of `owner` over `image` (its own rendering, or
    // the picture an adjustment layer applies to). `stageToDevice` is the
    // painter transform the image was rendered with.
    static void applyLayerEffects(QImage &image, const Layer &owner, const Scene &scene, int frame,
        const Options &options, const QTransform &stageToDevice, QPainter::RenderHints hints,
        double pixelsPerUnit);
    // Draws a base layer and the layers clipped to it (Layer::clipToBelow).
    static void drawClipGroup(QPainter &p, const Scene &scene, const Layer &parent,
        size_t baseIndex, int frame, const Options &options, double opacityFactor);
    // Draws a container's children back to front, with clip groups and (when
    // `accumulator` is the image `p` paints on) adjustment layers.
    static void drawChildren(QPainter &p, const Scene &scene, const Layer &parent, int frame,
        const Options &options, double opacityFactor, QImage *accumulator);
    static void drawContainer(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const Options &options, double opacityFactor);
    // What an instance shows, in the painter's coordinates as its symbol's own.
    static void drawSymbol(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const Options &options);
    static void drawInstance(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const Options &options, double opacityFactor);
    static void drawInstanceSkins(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const OnionSkinSettings &settings);
    static void drawGenerator(QPainter &p, const Scene &scene, const Layer &layer, int frame,
        const Options &options, double opacityFactor);
};

} // namespace wp
