#pragma once

#include "app/pen/StrokePredictor.h"
#include "canvas/FrameStore.h"
#include "canvas/LayerRunCache.h"
#include "core/Pages.h"
#include "core/FlipSequence.h"
#include "render/nodes/NodeRender.h"
#include "render/Renderer.h"
#include "tools/Tool.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QPainterPath>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QTransform>
#include <QWidget>

#include <QKeySequence>

#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace wp {

class PagePictures;
class StripControls;
class TouchGestures;

class Document;
class Layer;
class ToolManager;

// The Camera View: shows the stage through a zoomable, rotatable, mirrorable
// view, renders onion skins and drawing aids, and routes mouse/tablet input to
// the active tool.
class CanvasView : public QWidget {
    Q_OBJECT

public:
    explicit CanvasView(Document *doc, QWidget *parent = nullptr);
    ~CanvasView() override;

    void setToolManager(ToolManager *tools);
    Document *document() const { return m_doc; }

    // View transform ------------------------------------------------------
    double zoom() const { return m_zoom; }
    double rotation() const { return m_rotation; }
    bool isMirrored() const { return m_mirror; }
    void setZoom(double zoom); // Around the widget centre
    void setZoomAt(double zoom, const QPointF &viewAnchor);
    void setRotation(double degrees);
    void setMirrored(bool mirrored);
    void zoomIn();
    void zoomOut();
    void resetView(); // Fit the camera frame
    // What one looks at: kept for each open project.
    struct View {
        double zoom = 1;
        double rotation = 0;
        QPointF pan;
        bool mirror = false;
        bool fitted = true;
    };
    View view() const { return { m_zoom, m_rotation, m_pan, m_mirror, m_fitted }; }
    void setView(const View &view);
    void resetRotation();
    void panBy(const QPointF &viewDelta);
    void fitStageRect(const QRectF &stageRect); // Zoom/pan so the rect fills the view
    void frameCurrentDrawing();
    // A webtoon's pages lie below each other: the wheel scrolls the strip, and
    // the page under the pen becomes the edited one.
    bool isScrolled() const;
    void scrollBy(double viewPixels, bool smooth = true); // Down the strip
    void showPage(int index); // Edits this page and brings it into view
    PagePictures *pagePictures() const { return m_pages; }
    // The first and last page of the strip that are seen; -1 without a strip.
    std::pair<int, int> pagesInView() const;
    StripControls *stripControls() const { return m_strip.get(); }
    ToolManager *toolManager() const;
    // For fingers (gestures/TouchGestures): the stroke in the making goes; a
    // move of the view ends; pressure of the finger drawing (-1: none); and the
    // colour under a point becomes the drawing colour.
    void cancelStroke();
    void endNavigation();
    void setFingerPressure(double raw) { m_fingerPressure = raw; }
    void pickColourAt(const QPointF &viewPos);

    QTransform stageToView() const;
    QTransform viewToStage() const;
    QPointF mapToStage(const QPointF &view) const { return viewToStage().map(view); }
    QPointF mapToView(const QPointF &stage) const { return stageToView().map(stage); }
    double viewScale() const { return m_zoom; } // View pixels per stage unit
    QPointF hoverStagePos() const { return m_hoverStage; }
    bool isHovering() const { return m_hovering; }

    // Forces the scene image to be redrawn on the next paint.
    void invalidate();
    // A coarse picture is shown while a setting is dragged elsewhere and the
    // sharp one would not keep up.
    bool isDraft() const { return m_draft; }
    // True while playing shows the frames at half size, because whole ones
    // take longer than a frame lasts (preference "playback/halfWhenSlow").
    bool playsAtHalfSize() const { return m_halfPlay; }
    // True while a pen or button is held on the canvas or the view is moving.
    // Previews elsewhere (navigator, thumbnails) wait: the hand comes first.
    bool isBusy() const;
    static bool anyBusy();
    // While the scene plays, frames to come are made ready in the background.
    void setPlaying(bool playing, int first = 0, int last = 0);
    // The frames held ready at the current view, unsorted.
    QList<int> cachedFrames() const { return m_frames.frames(); }
    qsizetype cachedFrameBytes() const { return m_frames.bytes(); }
    const nodes::Cache &nodeCache() const { return m_nodeCache; }
    void setFrameCacheBudget(qsizetype bytes);
    // The frame cache (tests and debugging; also WIDERPRO_NO_FRAME_CACHE=1).
    static void setFrameCacheEnabled(bool enabled);
    // Safety net for the render caches (also WIDERPRO_VERIFY_CACHES=1): every
    // painted frame is compared with a direct render; differences are
    // reported with qWarning and counted.
    static void setCacheVerification(bool on);
    static int cacheMismatches();
    // Device pixels the last redraw of the current layer rendered (tests).
    qint64 lastRenderedPixels() const { return m_partPixels; }
    // Everything the canvas shows under the overlays, rendered in one serial
    // pass without any cache (onion skins left out).
    QImage renderDirect() const;
    // Transient blend previews use a private snapshot, never the live document.
    void previewBlend(int index);
    void clearBlendPreview();
    // Flip / roll preview (G113): shows the current layer's drawings as
    // paper over the stage while the playhead, the current frame and the
    // Document stay untouched. Painted as an overlay, so no render cache is
    // involved. Leaving flip mode restores the normal view.
    // Flip plays the drawings at settings.fps; roll shows the previous,
    // current and next drawing in turn (setRollOffset, or drag to scrub).
    bool startFlip(const FlipSettings &settings);
    bool startRoll(MarkFilter filter = MarkFilter::All);
    void stopFlip();
    // Filtered playback: draws `layer` at `frame` while the rest of the scene
    // stays at the current frame (uncached render). uid 0 / frame -1 clears.
    void setFrameOverride(Uid layer, int frame);
    // Hold-a-key flipping (G187): while `key` (one key, no modifiers) is held
    // the current layer's drawings flip; releasing it stops the flip. The
    // settings come from `provider` (default: neighbourhood at the scene fps).
    void setHoldFlipKey(const QKeySequence &key);
    void setHoldFlipSettings(std::function<FlipSettings()> provider) { m_holdFlipSettings = std::move(provider); }
    bool holdFlipActive() const { return m_holdFlipActive; }
    bool isFlipping() const { return m_flip.active; }
    bool isRolling() const { return m_flip.active && m_flip.roll; }
    // Frame of the drawing shown by the flip (first frame of its run), -1 none.
    int flipShownFrame() const;
    // Shows the drawing at `index` of the flip's list (wraps or clamps per settings).
    void flipSetIndex(int index);
    void flipAdvance(int delta); // What the flip timer does on each tick
    void setRollOffset(int offset); // -1 previous, 0 current, +1 next
    int flipCount() const { return int(m_flip.frames.size()); }
    int flipIndex() const { return m_flip.index; }

signals:
    void viewChanged();
    void cachedFramesChanged();
    void hoverPositionChanged(const QPointF &stagePos);
    void flipChanged(bool active);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void tabletEvent(QTabletEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    bool event(QEvent *event) override;

private:
    enum class Nav {
        None,
        Pan,
        Rotate,
        Zoom,
        Size, // Of the brush, by dragging
    };

    Tool *tool() const;
    void renderScene();
    bool canSplitAround(const Layer *layer) const;
    void onSceneChanged();
    // Repaints only what a sample changed: the tool's overlay, the brush
    // circle at the pointer and (through onSceneChanged) the painted pixels.
    void repaintOverlay();
    QRectF cursorArea() const;
    void repaintPointer();
    std::optional<int> partSpill() const;
    QRect wholePixels(QRect area) const;
    // Drawing ahead: from the end of the drawn line to the pen and beyond.
    void followPen(const QPointF &viewPos, qint64 timeMs);
    void stopGuessing();
    // A press with a side button or the eraser end: true when it is done with
    // here, false when the tool under the pen takes the press.
    bool penButtonPress(const QTabletEvent &event, const QPointF &pos, Qt::MouseButton &button);
    void restoreTool(); // After a stroke with a borrowed eraser or dropper
    QPolygonF leadLine(double *width = nullptr, QColor *colour = nullptr) const;
    Renderer::Options renderOptions() const;
    std::function<bool(const Layer &)> soloShows() const;
    std::function<bool(const Layer &)> soloFilter() const;
    // The drawing layer shown at another frame (flip playback or a pinned cel).
    std::pair<Uid, int> shownOverride() const;
    void drawOnion(QPainter &p, const Scene &scene, int frame, const Layer *current) const;
    QImage renderPreview(double scale = 1.0) const;
    void verifyShown(const QImage &shown);
    // The view moved (pan/zoom/rotate/mirror): show the cached images moved
    // along at once, and render properly once the view rests.
    void viewMoved();
    void fitCamera();
    void paintPaper(QPainter &p, const Scene &scene, int frame) const;
    bool symbolDoubleClick(const QPointF &view);
    void pageSwitched(); // Keeps what is on screen in its place
    void placePages();
    // Before a tool gets a press: goes to the page there. True when the press
    // was for the strip itself (its button for a new page).
    bool enterPage(const QPointF &viewPos);
    QRectF newPageButton() const; // In the view; empty when there is none
    void paintNewPageButton(QPainter &p) const;
    void paintCameraFrame(QPainter &p);
    void paintSelection(QPainter &p);
    void paintGrid(QPainter &p);
    ToolEvent makeEvent(const QPointF &viewPos, Qt::MouseButton button, Qt::MouseButtons buttons,
        Qt::KeyboardModifiers mods) const;
    bool startNavigation(const QPointF &pos, Qt::MouseButton button, Qt::KeyboardModifiers mods);
    void updateCursor();
    void setHover(const QPointF &viewPos);
    void cancelGesture();

    Document *m_doc;
    QPointer<ToolManager> m_tools;
    PagePictures *m_pages;
    QVector<pages::Place> m_places; // Where the pages lay before a switch
    std::unique_ptr<StripControls> m_strip;
    TouchGestures *m_touch = nullptr;
    double m_fingerPressure = -1;
    bool m_overStrip = false;
    double m_scrollRest = 0; // Still to scroll
    QTimer m_scrollTimer;

    double m_zoom = 0.5;
    double m_rotation = 0.0;
    bool m_mirror = false;
    QPointF m_pan; // Offset of the stage origin from the widget centre

    // The stage is cached in three images so that while drawing only the
    // current layer is re-rendered: everything behind it, the current layer
    // (with its onion skins), and everything in front of it. When the scene
    // can't be split (adjustment layers, effects on parents), m_current holds
    // the whole stage and the others are empty.
    QImage m_below;
    QImage m_current;
    QImage m_above;
    QSize m_lastSize;
    bool m_fitted = false; // The camera frame fills the view: keep it so on resize
    QTransform m_renderedXf; // stageToView() the cached images were made with
    bool m_viewMoved = false; // Cached images are from an older view
    QTimer m_refineTimer; // Renders properly once the view rests

    // Final pictures of frames rendered because the frame changed, for
    // scrubbing and playback. Cleared on any change to content, view,
    // options or current layer, so every entry shows the current state.
    FrameStore m_frames;
    bool m_draft = false;
    double m_fullMs = 0; // What the last whole render took
    QTimer m_draftTimer; // Runs only while the picture is coarse
    bool m_playing = false;
    bool m_halfPlay = false;
    int m_playFirst = 0, m_playLast = 0;
    quint64 m_cacheGeneration = 0; // Frames made for an older one are dropped
    bool m_prefetching = false;
    QThreadPool m_prefetchPool; // One thread, beside the interface
    void prefetch();
    bool m_frameChanged = false; // The pending render is for a new frame
    void clearFrameCache();
    void storeFrame(int frame);
    std::shared_ptr<Scene> m_blendPreview;
    Uid m_overrideLayer = 0;
    int m_overrideFrame = -1;
    std::pair<Uid, int> m_renderedOverride { 0, -1 }; // Override in the cached images
    LayerRunCache m_runCache; // Runs of layers that are the same on every frame
    // Pictures of the node graph (docs/NODES.md); shares the frames' memory.
    mutable nodes::Cache m_nodeCache;
    qsizetype m_frameMemory = 0;
    void cacheNodes(Renderer::Options &options) const;
    bool m_dirty = true; // Re-render all three
    bool m_dirtyCurrent = false; // Re-render the current layer only
    QRect m_dirtyRect; // ... and only there (view pixels); empty: all of it
    bool m_renderedAll = false; // The last renderScene() redrew everything
    int m_spill = 0; // How far beyond m_dirtyRect its effects look
    qint64 m_partPixels = 0;
    QString m_borrowedFrom; // The tool chosen before such a stroke
    Qt::KeyboardModifiers m_eaten; // Held keys that mean something else for this stroke
    double m_navSizeStart = 0;
    bool m_penSwallow = false; // The rest of this press has nothing to do
    StrokePredictor m_predictor;
    QPointF m_penAt; // The newest sample of the running stroke
    bool m_leading = false; // A stroke is running that may be drawn ahead
    QTimer m_restTimer; // No samples: the pen rests, and the guess goes
    QRect m_overlayRect; // Where overlay and brush circle were last asked for
    bool m_split = false; // Last render used the split caches
    Uid m_splitLayer = 0; // Current layer when the caches were made

    // Marching ants: the selection outline, rebuilt on selectionChanged and
    // mapped to the view only when the view moved.
    QPainterPath m_antsStage;
    QPainterPath m_antsView;
    QTransform m_antsXf;

    struct FlipState {
        bool active = false;
        bool roll = false;
        Uid layer = 0;
        FlipSettings settings;
        QVector<int> frames; // First frame of each drawing shown, in order
        int index = 0;
        int direction = 1; // Ping-pong
        bool scrubbing = false;
        double scrubStartX = 0;
        int scrubStartIndex = 0;
    } m_flip;
    QTimer m_flipTimer;
    int m_holdFlipKey = 0; // Qt::Key (+ modifiers) of the hold-to-flip key, 0 = off
    bool m_holdFlipActive = false;
    std::function<FlipSettings()> m_holdFlipSettings;
    void paintFlip(QPainter &p);

    // Input state
    bool m_toolPressed = false;
    bool m_tabletDown = false;
    bool m_spaceDown = false;
    Nav m_nav = Nav::None;
    QPointF m_navStart;
    QPointF m_navPanStart;
    double m_navRotationStart = 0;
    double m_navZoomStart = 1;
    double m_navAngleStart = 0;
    QPointF m_hoverStage;
    QPointF m_hoverView;
    bool m_hovering = false;
    bool m_initialView = false;
};

} // namespace wp
