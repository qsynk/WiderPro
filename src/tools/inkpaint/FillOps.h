#pragma once

// Shared machinery of the fill tools (roadmap G36, G37, G117, G125, G189):
// the "Refer to" layers, area scaling, narrow-area fill, targets across a
// range of cels, and a background queue that runs heavy fills on a worker
// thread and applies the result on the GUI thread as one undo step.

#include "core/Document.h"
#include "core/Selection.h"
#include "tools/SelectionOps.h"
#include "tools/inkpaint/PaintOps.h"

#include <QImage>
#include <QObject>
#include <QPainterPath>
#include <QPointer>
#include <QTransform>

#include <array>
#include <atomic>
#include <functional>
#include <memory>

namespace wp::fillops {

using selops::Refer;

// Which drawings a paint or erase action reaches.
enum class ApplyTo {
    Current = 0, // The drawing under the playhead
    CellRange = 1, // Every drawing exposed in the timeline's cell selection
    AllDrawings = 2, // Every exposed drawing of the current layer
    VisibleLayers = 3, // All editable drawing layers at the playhead
};

// One drawing to process, with what it takes to map and edit it.
struct TargetInfo {
    Uid layer = 0;
    QString name; // Empty: the cell has no drawing yet (one is created on commit)
    QTransform toLocal; // Stage -> drawing coordinates at the current frame
    QTransform toStage;
    double stageScale = 1.0; // Stage units per drawing unit
    ArtLayer art = ArtLayer::Line;
    ArtMode mode = ArtMode::Bitmap; // Of the art layer (or sub-layer) `art` / `subLayer`
    std::array<ArtMode, kArtLayerCount> artModes {}; // Of all four art layers of the layer
    Uid subLayer = 0; // Only for the current layer
    bool lockAlpha = false;
    bool wholeDrawing = false; // Lock alpha and the selection do not limit the op (scan ops)
    QRectF wrapTile; // Wrap-around layer (G159): bitmap results are folded into this tile
    bool isCurrent = false;
};

// The drawings an action reaches (the current drawing included). Locked and
// hidden layers are skipped. `allowCreate`: an empty cell of the current
// layer is a target (a drawing is created when the action commits). On
// failure the list is empty and `why` says why.
QVector<TargetInfo> rangeTargets(
    Document &doc, ApplyTo to, bool allowCreate, QString *why = nullptr);
// The current layer's drawing at the playhead followed by the next `count`
// different drawings exposed after it (Speedfill "carry to following drawings").
QVector<TargetInfo> followingTargets(Document &doc, int count, QString *why = nullptr);

// A copy of the scene that can be read on a worker thread while the user keeps editing.
std::unique_ptr<Scene> copyScene(const Scene &scene);
std::shared_ptr<Scene> snapshotScene(const Scene &scene);
// Gives every fill path of the drawing its own data (safe to read on a worker
// while the GUI thread paints the live scene).
void detachDrawingPaths(Drawing &d);
void detachScenePaths(Scene &scene); // All layers of the active timeline

// Strokes of the layers `refer` names as fill boundaries, in the coordinates
// of a drawing (`stageToLocal`). The editing layer's own strokes are not added.
void collectReferBoundaries(const Scene &scene, int frame, Refer refer, const Layer *current,
    const QTransform &stageToLocal, QVector<QPainterPath> &shapes, QVector<QPolygonF> &thin);

// ---- Bitmap regions ---------------------------------------------------------

// Grows (px > 0) or shrinks (px < 0) a mask (Grayscale8, 255 = inside) keeping its size.
QImage scaleMask(const QImage &mask, int px);

// Fills gaps narrower than about `width` px that the region (Grayscale8,
// 255 = filled) skipped: transparent pixels of `image` outside the region
// that form a thin shape within 3 px of it. Returns the region plus those.
QImage narrowFillMask(const QImage &image, const QImage &region, int width);

struct ReferRegion {
    SelectionMask mask; // Stage coordinates
    QString error;
};
// The closed region around `seedStage` in a rendered reference image (one
// pixel per stage unit, top-left at `origin`): similar colour within the
// tolerance, gaps up to `closeGap` px closed, narrow gaps filled, then grown by
// the one pixel that tucks under anti-aliased lines plus `areaScale`.
ReferRegion referRegion(const QImage &image, const QPointF &origin, const QPointF &seedStage,
    int tolerance, int closeGap, int areaScale, int narrow,
    const paintops::RegionOptions &options = { });

// Paints, recolours or erases the bitmap of `art` where `region` (stage) covers it.
// Paint colours go under existing pixels. Returns false when nothing changed.
bool applyRegionToBitmap(ArtContent &art, const SelectionMask &region, const QTransform &toStage,
    paintops::PaintMode mode, const QColor &colour);

// ---- Fill operations over a drawing --------------------------------------------

struct FillSettings {
    paintops::PaintMode mode = paintops::PaintMode::Paint;
    ColorId color = 0;
    double gapStage = 0.0; // Close Gap, stage units
    int tolerance = 24;
    Refer refer = Refer::Editing;
    int areaScale = 0; // Stage px; + grows the fill under the lines
    int narrow = 0; // Also fill gaps narrower than this (px); 0 = off
    double recolourTolStage = 0.0; // Clicking this close to a vector line recolours it
    bool recolourStrokes = true;
    paintops::RegionOptions region;
    QPolygonF frame;
};

// Everything a worker needs; built on the GUI thread, then only read.
struct FillContext {
    PaletteList palettes;
    std::shared_ptr<Scene> scene; // Snapshot, set when `refer` != Editing
    int frame = 0;
    Uid currentLayer = 0;
    Refer refer = Refer::Editing;
    SelectionMask selection; // Empty = none
    QImage referImage; // Rendered by runPrepared()
    QPointF referOrigin;
    std::atomic<bool> *cancel = nullptr;
};

paintops::Result fillAt(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QPointF &stage, const FillSettings &s);
paintops::Result fillLasso(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QVector<QPointF> &stagePolygon, const FillSettings &s);
// Speedfill: fills every closed zone containing one of the points (paint
// mode, never recolours lines); points inside a zone filled earlier are skipped.
paintops::Result fillZonesAt(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QVector<QPointF> &stagePoints, const FillSettings &s);
// Points every `step` along a scribble, ends included.
QVector<QPointF> resamplePolyline(const QVector<QPointF> &points, double step);

// ---- Prepared jobs ---------------------------------------------------------

struct PreparedFill {
    QVector<TargetInfo> targets;
    QVector<Drawing> drawings;
    FillContext ctx;
    QString text;
    quint64 editSerial = 0; // Document::editSerial() when prepared
};
using ItemOp
    = std::function<paintops::Result(Drawing &, const TargetInfo &, const FillContext &)>;

struct FillOutcome {
    paintops::Result total;
    QVector<int> changed; // Indices into PreparedFill::targets
    QVector<Drawing> drawings; // Parallel to `changed`
    QString error; // First error of a drawing that failed
};

// GUI thread: copies the drawings, the palette, the selection and (for refer
// fills) a snapshot of the scene.
std::shared_ptr<PreparedFill> prepareFill(
    Document &doc, const QVector<TargetInfo> &targets, Refer refer, const QString &text);
// Any thread: renders the reference layers, runs `op` on each drawing copy
// and enforces the selection and lock transparent pixels.
FillOutcome runPrepared(PreparedFill &job, const ItemOp &op);
// GUI thread: one undo step for everything. False when nothing was applied
// (`why` says why, e.g. the document changed while the fill ran).
bool commitFill(Document &doc, const PreparedFill &job, const FillOutcome &outcome, QString *why);

// Convenience over the three steps: prepares now (GUI thread) and returns the
// work for AsyncQueue; `done` is called on the GUI thread after the commit.
using DoneFn = std::function<void(bool ok, const FillOutcome &outcome, const QString &why)>;
std::function<std::function<void()>()> makeFillWork(Document &doc,
    const QVector<TargetInfo> &targets, Refer refer, const QString &text, const ItemOp &op,
    const DoneFn &done);
// The same, run right here.
bool runFillSync(Document &doc, const QVector<TargetInfo> &targets, Refer refer,
    const QString &text, const ItemOp &op, FillOutcome *outcome = nullptr, QString *why = nullptr);
// The art content an item op edits for a target.
ArtContent &targetArt(Drawing &d, const TargetInfo &t);

// ---- Background queue ----------------------------------------------------------

// Runs one job at a time on a worker thread. Jobs submitted while one runs
// wait in order (first in, first out; at most kMaxQueued, then the newest is
// refused). `prepare` runs on the GUI thread when the job reaches the head
// and returns the worker function, which returns the function that applies
// the result on the GUI thread.
class AsyncQueue : public QObject {
    Q_OBJECT

public:
    using Apply = std::function<void()>;
    using Work = std::function<Apply()>;
    using Prepare = std::function<Work()>;
    static constexpr int kMaxQueued = 8;

    static AsyncQueue &instance();
    // False when the queue is full.
    bool submit(Prepare prepare);
    bool busy() const { return m_running || !m_pending.isEmpty(); }
    int pending() const { return int(m_pending.size()); }
    // Drops the jobs that have not started; the running one is flagged to
    // stop and its result is discarded.
    void cancelAll();
    std::atomic<bool> *cancelFlag() { return &m_cancel; }
    // Blocks (spinning the event loop) until idle; for tests and shutdown.
    bool waitIdle(int timeoutMs = 30000);

signals:
    void idle();

private:
    explicit AsyncQueue(QObject *parent);
    void startNext();
    void finished();

    QList<Prepare> m_pending;
    bool m_running = false;
    std::atomic<bool> m_cancel { false };
    struct Impl;
    Impl *d = nullptr;
};

} // namespace wp::fillops
