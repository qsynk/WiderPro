#pragma once

#include "core/Document.h"

#include <QTransform>

#include <functional>
#include <optional>

namespace wp {

// Begin/commit helper for tools that edit the current drawing:
//
//   DrawingEdit edit(doc);
//   if (!edit.begin(&err)) { showMessage(err); return; }
//   edit.art().strokes.push_back(...);      // edit in place, repaint as you go
//   edit.commit(tr("Brush Stroke"));        // one undo step (incl. drawing creation)
//
// When the cell is empty a new drawing is created; creation and the edit end
// up in the same undo step. cancel() restores everything.
class DrawingEdit {
public:
    explicit DrawingEdit(Document *doc = nullptr)
        : m_doc(doc)
    {
    }
    ~DrawingEdit();
    DrawingEdit(const DrawingEdit &) = delete;
    DrawingEdit &operator=(const DrawingEdit &) = delete;

    void setDocument(Document *doc) { m_doc = doc; }
    // Painting tools opt in: on wrap-around bitmap layers begin() then pads the
    // edited bitmap with neighbouring tiles and commit() folds it back. Other
    // tools (select, text, close gap...) edit the plain tile.
    void setWrapPadding(bool on) { m_wrapPad = on; }
    // Opt in only for drawing tools. Other edits must not modify an earlier cel.
    void setExtendOnDraw(bool on) { m_extendOnDraw = on; }
    // Starts editing the drawing at the current frame on the current layer.
    bool begin(QString *error = nullptr, bool createIfEmpty = true);
    bool isActive() const { return m_active; }

    Layer *layer() const;
    Drawing *drawing() const;
    ArtContent &art() const; // Current art layer of the drawing
    ArtContent &art(ArtLayer a) const;
    ArtMode artMode() const; // Vector or bitmap for the current art layer
    ArtLayer artLayer() const { return m_artLayer; }
    Uid subLayer() const { return m_subLayer; } // 0 = the art layer itself
    // Editing the current layer's mask (Document::editingMask): art() is the
    // mask's bitmap art and artMode() is Bitmap. With a reveal-all mask the
    // bitmap marks hidden pixels, so the brush must erase (reveal) and the
    // eraser must paint (hide): maskInvertsPaint() says when to swap.
    bool isMaskEdit() const { return m_maskMode; }
    bool maskInvertsPaint() const;
    // The layer keeps each pixel's alpha (Layer::lockAlpha, bitmap art only).
    bool locksAlpha() const;
    // While a selection exists bitmap edits change pixels only inside it.
    // selectionClip() gives the coverage (0..1) at a point in the edited
    // art's local coordinates (empty = no clipping needed: no selection or
    // vector art). A tool that clips live while painting (RasterBrushStroke::
    // setClip) calls setSelectionClippedLive() so commit() does not apply the
    // same soft edge a second time.
    std::function<double(const QPointF &)> selectionClip() const;
    void setSelectionClippedLive(bool on) { m_clippedLive = on; }
    QTransform stageToLocal() const { return m_toLocal; }
    QTransform localToStage() const { return m_toStage; }
    QPointF toLocal(const QPointF &stage) const { return m_toLocal.map(stage); }
    // Scale factor of stage units per drawing unit (for widths).
    double stageScale() const;

    // Notifies the canvas that the drawing changed during the edit (repaint).
    // `area`, in the drawing's units, is all that changed since the last time;
    // without it the whole drawing is redrawn.
    void touch(const QRectF &area = {});
    // A tool that says so tells every place it paints into art().bitmap, with
    // touch(area) or wrote(). Pen down and up then cost as much as the stroke,
    // not as the picture.
    void trackWrites() { m_tracking = true; }
    void wrote(const QRectF &area) { m_written = m_written.united(area); }
    // art().bitmap as it was when the edit began, and back to it.
    const BitmapCanvas &beforeBitmap() const;
    void restoreBitmap();
    // Readies the copy that pen down would otherwise make: call while hovering.
    static void prepare(Document *doc);
    void commit(const QString &text);
    void cancel();
    // Ends the edit without touching the drawing or the undo stack (the scene
    // was changed under us, e.g. by an undo, and the snapshot is stale).
    void abandon();

private:
    void removeCreatedCell();
    void enforceAlphaLock();
    void foldWrap();
    static constexpr int kWrapMargin = 256; // Padding of the edited bitmap on wrap-around layers
    bool m_extendOnDraw = false;
    int m_extendFrom = -1;
    void restoreGap();
    bool m_wrapPad = false;
    QRectF m_wrapTile; // Non-null while editing a wrap-around layer
    void enforceSelection();
    bool m_clippedLive = false;
    bool m_maskMode = false;
    int m_effectMaskIndex = -1; // >= 0 when editing Layer::effects[i].mask (G166)
    LayerMask *activeMask() const;
    std::optional<LayerMask> m_maskBefore;
    Document *m_doc = nullptr;
    bool m_active = false;
    bool shadowedMatches() const; // The canvas still has the size it had
    void keepShadow(const QRect &pixels); // After the edit: the copy follows
    bool m_tracking = false;
    bool m_shadowed = false; // m_before holds a copy of the bitmap, not a share
    QRectF m_written;
    BitmapCanvas m_padded; // The padded bitmap of a wrap-around layer at the start
    bool m_createdCell = false; // begin() created the drawing (not yet on the undo stack)
    int m_createdFrame = -1;
    int m_heldTo = -1; // Last frame of the hold the new drawing takes over
    QVector<QString> m_exposureBefore;
    Uid m_layer = 0;
    QString m_name;
    ArtLayer m_artLayer = ArtLayer::Line;
    Uid m_subLayer = 0;
    std::optional<Drawing> m_before;
    QTransform m_toLocal;
    QTransform m_toStage;
};

// Smooths raw pen input while drawing.
//  Average:     rolling average of the last N samples (low lag).
//  PullString:  the stroke follows the pen on a virtual string; it only moves
//               when the string is taut, giving clean, tremor-free lines.
class Stabilizer {
public:
    enum class Mode {
        None = 0,
        Average = 1,
        PullString = 2,
    };

    void setMode(Mode mode) { m_mode = mode; }
    Mode mode() const { return m_mode; }
    // amount 0..1. Average: window size; PullString: string length (stage units
    // are scaled by `stagePerPixel` so the feel doesn't change with zoom).
    void setAmount(double amount) { m_amount = amount; }
    // Whether finish() draws on to where the pen was lifted (pull string).
    void setCatchUp(bool on) { m_catchUp = on; }
    double amount() const { return m_amount; }

    void begin(const StrokePoint &first, double stagePerPixel);
    // Feeds a raw sample; returns the stabilised points to append (0..n).
    QVector<StrokePoint> add(const StrokePoint &raw);
    // Points that bring the stroke to the pen's final position.
    QVector<StrokePoint> finish();
    StrokePoint lastRaw() const { return m_lastRaw; }
    StrokePoint anchor() const { return m_anchor; }

private:
    Mode m_mode = Mode::Average;
    double m_amount = 0.3;
    std::optional<bool> m_catchUp; // Unset: averaging catches up, the string does not
    double m_stagePerPixel = 1.0;
    QVector<StrokePoint> m_window;
    StrokePoint m_anchor;
    StrokePoint m_lastRaw;
};

// Snaps a stage point to the scene grid if snapping is on.
QPointF snapToGrid(const Document &doc, const QPointF &stage);

} // namespace wp
