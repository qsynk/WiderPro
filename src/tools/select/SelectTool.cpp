#include "tools/select/SelectTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/select/SnapCollect.h"
#include "widgets/OptionsForm.h"

#include <QClipboard>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(SelectTool)

namespace {
    constexpr ArtLayer kAllLayers[]
        = { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour, ArtLayer::Underlay };

    bool isIdentity(const QTransform &t)
    {
        return t.isIdentity();
    }
}

SelectTool::SelectTool(QObject *parent)
    : Tool(parent)
{
}

SelectTool::~SelectTool() = default;

// ---------------------------------------------------------------------------
// Helpers

QTransform SelectTool::localToStage() const
{
    if (!document())
        return {};
    Layer *l = document()->currentLayer();
    if (!l)
        return {};
    return l->worldTransform(document()->currentFrame());
}

bool SelectTool::currentIsBitmap() const
{
    if (!document())
        return false;
    Layer *l = document()->currentLayer();
    if (!l || !l->isDrawingLayer())
        return false;
    return sel::currentArtMode(document()) == ArtMode::Bitmap;
}

ArtContent &SelectTool::editArt(DrawingEdit &edit, ArtLayer a) const
{
    // With a sub-layer selected the selection lives in the current art layer's
    // slot and maps to the sub-layer content (edit.art()); other slots are unused.
    if (document()->currentSubLayer()) {
        static ArtContent unused;
        if (a != document()->currentArtLayer()) {
            unused = ArtContent();
            return unused;
        }
        return edit.art();
    }
    return edit.art(a);
}

QVector<ArtLayer> SelectTool::candidateLayers() const
{
    QVector<ArtLayer> out;
    Layer *l = document() ? document()->currentLayer() : nullptr;
    if (!l || !l->isDrawingLayer())
        return out;
    if (document()->currentSubLayer()) {
        if (sel::currentArtMode(document()) == ArtMode::Vector)
            out.push_back(document()->currentArtLayer());
    } else if (m_settings.allArtLayers) {
        for (ArtLayer a : kAllLayers)
            if (l->artMode[size_t(int(a))] == ArtMode::Vector)
                out.push_back(a);
    } else if (l->artMode[size_t(int(document()->currentArtLayer()))] == ArtMode::Vector) {
        out.push_back(document()->currentArtLayer());
    }
    return out;
}

bool SelectTool::hasSelection() const
{
    return currentIsBitmap() ? m_hasRegion : !m_sel.isEmpty();
}

QRectF SelectTool::selectionBounds() const
{
    if (!m_gizmo.isValid())
        return {};
    return m_gizmo.quad().boundingRect();
}

void SelectTool::refreshGizmo(bool resetPivot)
{
    if (!document()) {
        m_gizmo.clear();
        return;
    }
    const bool reset = resetPivot && !m_pivotCustom;
    if (currentIsBitmap()) {
        if (m_hasRegion) {
            const QRectF rect = m_floating ? m_floatRect : m_region.boundingRect();
            const QTransform t = (m_floating ? m_floatXform : QTransform()) * localToStage();
            m_gizmo.setRect(rect, t, reset);
        } else {
            m_gizmo.clear();
        }
    } else {
        QRectF r;
        if (Drawing *d = document()->currentDrawing(); d && !m_sel.isEmpty())
            r = sel::itemsBounds(document(), *d, m_sel);
        if (r.isNull())
            m_gizmo.clear();
        else
            m_gizmo.setRect(r, localToStage(), reset);
    }
    emit optionsChanged();
    requestRepaint();
}

void SelectTool::clearSelection()
{
    if (m_floating)
        dropFloating();
    m_sel.clear();
    m_hasRegion = false;
    m_region = QPainterPath();
    m_pivotCustom = false;
    m_gizmo.clear();
    emit optionsChanged();
    requestRepaint();
}

// ---------------------------------------------------------------------------
// Lifecycle

void SelectTool::activate()
{
    if (!document() || m_connected)
        return;
    m_connected = true;
    Document *d = document();
    connect(d, &Document::currentFrameChanged, this, &SelectTool::onContextChanged);
    connect(d, &Document::currentLayerChanged, this, &SelectTool::onContextChanged);
    connect(d, &Document::currentArtLayerChanged, this, &SelectTool::onContextChanged);
    connect(d, &Document::currentSubLayerChanged, this, &SelectTool::onContextChanged);
    connect(d, &Document::documentReset, this, [this]() {
        m_mode = Mode::Idle;
        if (m_edit.isActive())
            m_edit.cancel();
        m_floating = false;
        m_hasRegion = false;
        m_sel.clear();
        m_gizmo.clear();
        emit optionsChanged();
        requestRepaint();
    });
    connect(d, &Document::drawingChanged, this, &SelectTool::onDrawingChanged);
    connect(d, &Document::layerChanged, this, [this]() { refreshGizmo(true); });
    connect(d, &Document::undoIndexChanged, this, &SelectTool::onUndoIndexChanged);
    refreshGizmo(true);
}

void SelectTool::deactivate()
{
    cancel();
    if (m_floating)
        dropFloating();
    // The vector selection stays (the Perspective tool works on it); it is
    // dropped when the frame or layer changes unless "Permanent" is on. The
    // document connections stay alive so the selection never goes stale. An
    // area of pixels stays as well: a look round with the hand keeps it.
    refreshGizmo(true);
    requestRepaint();
}

void SelectTool::onContextChanged()
{
    if (m_mode == Mode::Transform)
        cancel();
    if (m_floating)
        dropFloating();
    m_hasRegion = false;
    m_region = QPainterPath();
    if (!m_settings.permanent) {
        m_sel.clear();
    } else if (Drawing *d = document() ? document()->currentDrawing() : nullptr) {
        m_sel.prune(document(), *d);
    } else {
        m_sel.clear();
    }
    m_pivotCustom = false;
    refreshGizmo(true);
}

void SelectTool::onDrawingChanged(Uid, const QString &)
{
    if (m_mode == Mode::Transform || m_lifting)
        return;
    if (!currentIsBitmap()) {
        if (Drawing *d = document()->currentDrawing())
            m_sel.prune(document(), *d);
        else
            m_sel.clear();
    }
    refreshGizmo(true);
}

void SelectTool::onUndoIndexChanged()
{
    if (!m_floating || m_committing)
        return;
    // Undo/redo is running: committing now would push a command from inside
    // the stack's indexChanged and wipe the redo history. The undo has already
    // replaced the drawing, so just forget the floating pixels.
    m_floating = false;
    m_edit.abandon();
    m_floatImage = QImage();
    m_hasRegion = false;
    m_region = QPainterPath();
    m_gizmo.clear();
    m_pivotCustom = false;
    if (m_mode == Mode::Transform)
        m_mode = Mode::Idle;
    emit optionsChanged();
    requestRepaint();
}

void SelectTool::cancel()
{
    if (m_mode == Mode::Transform) {
        if (m_floating) {
            m_floatXform = m_floatBase;
        } else if (m_edit.isActive()) {
            m_edit.cancel();
        }
    }
    m_mode = Mode::Idle;
    m_lasso.clear();
    m_snapTargets = {};
    m_snap = {};
    m_delta = QTransform();
    refreshGizmo(true);
}

void SelectTool::setSnapToObjects(bool on)
{
    if (!document() || document()->viewOptions().snapToObjects == on)
        return;
    ViewOptions v = document()->viewOptions();
    v.snapToObjects = on;
    document()->setViewOptions(v);
}

// ---------------------------------------------------------------------------
// Input

void SelectTool::hover(const ToolEvent &e)
{
    if (!canvas())
        return;
    BoxGizmo::Handle h = BoxGizmo::None;
    if (m_gizmo.isValid())
        h = m_gizmo.hit(e.viewPos, canvas()->stageToView());
    canvas()->setCursor(h == BoxGizmo::None ? QCursor(Qt::ArrowCursor) : BoxGizmo::cursorFor(h));
}

void SelectTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    QString why;
    if (!document()->canEditCurrentLayer(&why)) {
        showMessage(why);
        return;
    }
    m_pressStage = e.stagePos;
    m_pressView = e.viewPos;
    m_pressMods = e.modifiers;
    m_delta = QTransform();
    const QTransform s2v = canvas() ? canvas()->stageToView() : QTransform();
    const bool bitmap = currentIsBitmap();

    if (m_gizmo.isValid()) {
        const BoxGizmo::Handle h = m_gizmo.hit(e.viewPos, s2v);
        if (h == BoxGizmo::PivotHandle) {
            m_mode = Mode::Pivot;
            return;
        }
        if (h != BoxGizmo::None) {
            beginTransformDrag(h, e);
            return;
        }
    }

    if (bitmap) {
        if (m_floating)
            dropFloating();
        m_hasRegion = false;
        m_gizmo.clear();
    } else {
        if (pickAndSelect(e)) {
            refreshGizmo(true);
            if (m_gizmo.isValid() && !(e.modifiers & (Qt::ShiftModifier | Qt::ControlModifier))) {
                beginTransformDrag(BoxGizmo::Move, e);
            }
            return;
        }
        if (!(e.modifiers & (Qt::ShiftModifier | Qt::ControlModifier))) {
            m_sel.clear();
            m_gizmo.clear();
            emit optionsChanged();
        }
    }

    m_mode = Mode::Marquee;
    m_useLasso = m_settings.lasso != bool(e.modifiers & Qt::AltModifier);
    m_lasso.clear();
    m_lasso << e.stagePos;
    m_marqueeEnd = e.stagePos;
    requestRepaint();
}

void SelectTool::move(const ToolEvent &e)
{
    switch (m_mode) {
    case Mode::Marquee:
        m_marqueeEnd = e.stagePos;
        if (m_useLasso && (m_lasso.isEmpty() || QLineF(m_lasso.last(), e.stagePos).length() > 1.0))
            m_lasso << e.stagePos;
        requestRepaint();
        break;
    case Mode::Transform:
        updateTransformDrag(e);
        break;
    case Mode::Pivot:
        m_gizmo.setPivot(e.stagePos);
        m_pivotCustom = true;
        requestRepaint();
        break;
    case Mode::Idle:
        break;
    }
}

void SelectTool::release(const ToolEvent &e)
{
    const Mode mode = m_mode;
    m_mode = Mode::Idle;
    switch (mode) {
    case Mode::Marquee: {
        m_marqueeEnd = e.stagePos;
        const QPainterPath area = marqueeStagePath();
        m_lasso.clear();
        const double dragPx = QLineF(m_pressView, e.viewPos).length();
        if (dragPx >= 3.0 || m_useLasso)
            selectInArea(area, m_pressMods);
        requestRepaint();
        break;
    }
    case Mode::Transform:
        m_mode = Mode::Transform;
        updateTransformDrag(e);
        finishTransformDrag();
        m_mode = Mode::Idle;
        break;
    case Mode::Pivot:
        requestRepaint();
        break;
    case Mode::Idle:
        break;
    }
}

bool SelectTool::wantsKey(const QKeyEvent *e) const
{
    const int k = e->key();
    if (k == Qt::Key_Return || k == Qt::Key_Enter)
        return m_floating;
    if (k == Qt::Key_Escape)
        return m_mode != Mode::Idle || hasSelection();
    if (k == Qt::Key_Backspace)
        return hasSelection();
    return false;
}

bool SelectTool::keyPress(QKeyEvent *e)
{
    if (!document())
        return false;
    const int key = e->key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (m_floating) {
            dropFloating();
            return true;
        }
        return false;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        return deleteSelection();
    }
    if (key == Qt::Key_Escape) {
        if (m_mode != Mode::Idle) {
            cancel();
            return true;
        }
        if (hasSelection()) {
            clearSelection();
            return true;
        }
        return false;
    }
    double dx = 0, dy = 0;
    const double step = (e->modifiers() & Qt::ShiftModifier) ? 10.0 : 1.0;
    switch (key) {
    case Qt::Key_Left:
        dx = -step;
        break;
    case Qt::Key_Right:
        dx = step;
        break;
    case Qt::Key_Up:
        dy = -step;
        break;
    case Qt::Key_Down:
        dy = step;
        break;
    default:
        return false;
    }
    if (!hasSelection())
        return false;
    applyTransform(QTransform::fromTranslate(dx, dy), tr("Nudge Selection"));
    return true;
}

// ---------------------------------------------------------------------------
// Selecting

QPainterPath SelectTool::marqueeStagePath() const
{
    if (m_useLasso)
        return sel::pathFromPolygon(m_lasso);
    QPainterPath p;
    p.addRect(QRectF(m_pressStage, m_marqueeEnd).normalized());
    return p;
}

void SelectTool::selectInArea(const QPainterPath &stageArea, Qt::KeyboardModifiers mods)
{
    if (!document())
        return;
    const QTransform toStage = localToStage();
    bool ok = false;
    const QTransform toLocal = toStage.inverted(&ok);
    if (!ok)
        return;
    const QPainterPath local = toLocal.map(stageArea);
    if (currentIsBitmap()) {
        if (local.boundingRect().width() < 1 || local.boundingRect().height() < 1)
            return;
        m_region = local;
        m_hasRegion = true;
        m_pivotCustom = false;
        refreshGizmo(true);
        return;
    }
    selectByPath(local, mods);
}

void SelectTool::selectByPath(const QPainterPath &localArea, Qt::KeyboardModifiers mods)
{
    Drawing *d = document()->currentDrawing();
    if (!(mods & (Qt::ShiftModifier | Qt::ControlModifier)))
        m_sel.clear();
    if (d) {
        const bool inv = document()->viewOptions().showInvisibleStrokes;
        for (ArtLayer a : candidateLayers()) {
            const QSet<Uid> hit = sel::itemsInPath(sel::slotArt(document(), *d, a), localArea, inv);
            for (Uid uid : hit) {
                if (mods & Qt::ControlModifier)
                    m_sel.toggle(a, uid);
                else
                    m_sel.add(a, uid);
            }
        }
    }
    m_pivotCustom = false;
    refreshGizmo(true);
}

bool SelectTool::pickAndSelect(const ToolEvent &e)
{
    Drawing *d = document()->currentDrawing();
    if (!d)
        return false;
    const QTransform toStage = localToStage();
    bool ok = false;
    const QTransform toLocal = toStage.inverted(&ok);
    if (!ok)
        return false;
    const double stageScale = std::sqrt(std::abs(toStage.determinant()));
    const double vs = canvas() ? canvas()->viewScale() : 1.0;
    const double tol = 4.0 / std::max(1e-6, vs * std::max(1e-6, stageScale));
    const QPointF local = toLocal.map(e.stagePos);
    const bool inv = document()->viewOptions().showInvisibleStrokes;
    for (ArtLayer a : candidateLayers()) {
        const Uid uid = sel::pickAt(sel::slotArt(document(), *d, a), local, tol, inv);
        if (!uid)
            continue;
        if (e.modifiers & Qt::ControlModifier) {
            m_sel.toggle(a, uid);
        } else if (e.modifiers & Qt::ShiftModifier) {
            m_sel.add(a, uid);
        } else if (!m_sel.contains(a, uid)) {
            m_sel.clear();
            m_sel.add(a, uid);
        }
        m_pivotCustom = false;
        return m_sel.contains(a, uid);
    }
    return false;
}

void SelectTool::selectAll()
{
    if (!document())
        return;
    if (currentIsBitmap()) {
        Drawing *d = document()->currentDrawing();
        if (!d)
            return;
        const BitmapCanvas &bc = sel::currentArt(document(), *d).bitmap;
        if (bc.isNull())
            return;
        if (m_floating)
            dropFloating();
        m_region = QPainterPath();
        m_region.addRect(bc.bounds());
        m_hasRegion = true;
        m_pivotCustom = false;
        refreshGizmo(true);
        return;
    }
    Drawing *d = document()->currentDrawing();
    m_sel.clear();
    if (d) {
        const bool inv = document()->viewOptions().showInvisibleStrokes;
        for (ArtLayer a : candidateLayers()) {
            const ArtContent &art = sel::slotArt(document(), *d, a);
            for (const VectorStroke &s : art.strokes)
                if (s.isValid() && (inv || s.type != StrokeType::Invisible))
                    m_sel.add(a, s.uid);
            for (const FillRegion &f : art.fills)
                m_sel.add(a, f.uid);
        }
    }
    m_pivotCustom = false;
    refreshGizmo(true);
}

// ---------------------------------------------------------------------------
// Transform drags

bool SelectTool::beginTransformDrag(BoxGizmo::Handle handle, const ToolEvent &e)
{
    m_handle = handle;
    m_pressStage = e.stagePos;
    m_delta = QTransform();
    m_dragMoved = false;
    m_mode = Mode::Transform;
    m_snap = {};
    m_snapTargets = {};
    if (handle == BoxGizmo::Move && document()->viewOptions().snapToObjects) {
        m_snapBox = m_gizmo.quad().boundingRect();
        m_snapTargets = collectSnapTargets(*document(), m_sel);
        m_snapPoints = currentIsBitmap() ? QVector<QPointF>() : snapPointsOf(*document(), m_sel);
    }
    if (currentIsBitmap()) {
        if (!m_floating && !liftRegion(true)) {
            m_mode = Mode::Idle;
            return false;
        }
        m_floatBase = m_floatXform;
        return true;
    }
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err, false)) {
        if (!err.isEmpty())
            showMessage(err);
        m_mode = Mode::Idle;
        return false;
    }
    if (!m_edit.drawing()) { // Mask editing has no drawing to transform
        m_edit.cancel();
        showMessage(tr("Masks cannot be transformed with this tool."));
        m_mode = Mode::Idle;
        return false;
    }
    m_orig = *m_edit.drawing();
    return true;
}

void SelectTool::updateTransformDrag(const ToolEvent &e)
{
    if (m_mode != Mode::Transform)
        return;
    const QTransform d = m_gizmo.dragTransform(m_handle, m_pressStage, e.stagePos, e.modifiers);
    applyDragDelta(m_handle == BoxGizmo::Move ? snappedMove(d, e.modifiers) : d);
}

QTransform SelectTool::snappedMove(const QTransform &move, Qt::KeyboardModifiers mods)
{
    m_snap = {};
    // Ctrl moves freely. A press that has not moved yet stays where it is.
    if (m_snapTargets.xs.isEmpty() || (mods & Qt::ControlModifier) || move.isIdentity())
        return move;
    const QPointF by(move.dx(), move.dy());
    QVector<QPointF> points = m_snapPoints;
    for (QPointF &p : points)
        p += by;
    const double tolerance = 8.0 / std::max(1e-6, canvas() ? canvas()->viewScale() : 1.0);
    m_snap = snapping::snapMove(m_snapBox.translated(by), points, m_snapTargets, tolerance);
    // Shift holds the move to one direction: nothing may pull it off.
    if (mods & Qt::ShiftModifier) {
        if (std::abs(by.x()) < 1e-9) {
            m_snap.offset.setX(0);
            m_snap.x.reset();
        } else {
            m_snap.offset.setY(0);
            m_snap.y.reset();
        }
    }
    return move * QTransform::fromTranslate(m_snap.offset.x(), m_snap.offset.y());
}

void SelectTool::applyDragDelta(const QTransform &stageDelta)
{
    m_delta = stageDelta;
    m_dragMoved = !isIdentity(stageDelta);
    if (m_floating) {
        const QTransform l2s = localToStage();
        bool ok = false;
        const QTransform s2l = l2s.inverted(&ok);
        if (!ok)
            return;
        m_floatXform = m_floatBase * l2s * stageDelta * s2l;
        requestRepaint();
        return;
    }
    if (!m_edit.isActive() || !m_edit.drawing())
        return;
    const QTransform localD = m_edit.localToStage() * stageDelta * m_edit.stageToLocal();
    *m_edit.drawing() = m_orig;
    for (ArtLayer a : kAllLayers)
        sel::transformItems(editArt(m_edit, a), m_sel.of(a), localD);
    m_edit.touch();
    requestRepaint();
}

void SelectTool::finishTransformDrag()
{
    m_snapTargets = {};
    m_snap = {};
    if (m_floating) {
        refreshGizmo(true);
        return;
    }
    if (!m_edit.isActive())
        return;
    if (!m_dragMoved) {
        m_edit.cancel();
    } else {
        QString text = tr("Transform Selection");
        if (m_handle == BoxGizmo::Move)
            text = tr("Move Selection");
        else if (BoxGizmo::isRotate(m_handle))
            text = tr("Rotate Selection");
        else if (BoxGizmo::isCorner(m_handle) || BoxGizmo::isEdge(m_handle))
            text = (m_pressMods & Qt::ControlModifier) ? tr("Skew Selection")
                                                       : tr("Scale Selection");
        m_edit.commit(text);
    }
    m_delta = QTransform();
    refreshGizmo(true);
}

bool SelectTool::applyTransform(const QTransform &stageDelta, const QString &undoText)
{
    if (!document() || !hasSelection())
        return false;
    QString err;
    if (!document()->canEditCurrentLayer(&err)) {
        showMessage(err);
        return false;
    }
    bool ok = false;
    const QTransform l2s = localToStage();
    const QTransform s2l = l2s.inverted(&ok);
    if (!ok)
        return false;
    const QTransform localD = l2s * stageDelta * s2l;
    if (currentIsBitmap()) {
        if (!m_floating && !liftRegion(true))
            return false;
        m_floatXform = m_floatXform * localD;
        refreshGizmo(true);
        return true;
    }
    DrawingEdit edit(document());
    if (!edit.begin(&err, false)) {
        showMessage(err);
        return false;
    }
    int touched = 0;
    for (ArtLayer a : kAllLayers) {
        const QSet<Uid> &ids = m_sel.of(a);
        if (ids.isEmpty())
            continue;
        ArtContent &art = editArt(edit, a);
        for (const VectorStroke &s : art.strokes)
            touched += ids.contains(s.uid) ? 1 : 0;
        for (const FillRegion &f : art.fills)
            touched += ids.contains(f.uid) ? 1 : 0;
        sel::transformItems(art, ids, edit.localToStage() * stageDelta * edit.stageToLocal());
    }
    if (touched == 0) {
        edit.cancel();
        return false;
    }
    edit.commit(undoText);
    refreshGizmo(true);
    return true;
}

bool SelectTool::flip(bool horizontal)
{
    if (!m_gizmo.isValid())
        return false;
    const QPointF c = m_gizmo.center();
    return applyTransform(horizontal ? scaleAbout(c, -1, 1) : scaleAbout(c, 1, -1),
        horizontal ? tr("Flip Horizontal") : tr("Flip Vertical"));
}

bool SelectTool::rotate90(bool clockwise)
{
    if (!m_gizmo.isValid())
        return false;
    return applyTransform(rotationAbout(m_gizmo.center(), clockwise ? 90.0 : -90.0),
        clockwise ? tr("Rotate 90° CW") : tr("Rotate 90° CCW"));
}

bool SelectTool::setGeometry(double x, double y, double w, double h)
{
    const QRectF r = selectionBounds();
    if (r.isNull() || w <= 0.01 || h <= 0.01 || r.width() < 1e-6 || r.height() < 1e-6)
        return false;
    QTransform t;
    t.translate(x, y);
    t.scale(w / r.width(), h / r.height());
    t.translate(-r.x(), -r.y());
    return applyTransform(t, tr("Set Selection Geometry"));
}

// ---------------------------------------------------------------------------
// Edit actions

bool SelectTool::handleEditAction(EditAction action)
{
    if (!document())
        return false;
    switch (action) {
    case EditAction::Delete:
        return deleteSelection();
    case EditAction::Cut:
        return cutSelection();
    case EditAction::Copy:
        return copySelection();
    case EditAction::Paste:
        return paste();
    case EditAction::SelectAll:
        selectAll();
        return true;
    case EditAction::Deselect:
        clearSelection();
        return true;
    case EditAction::FlipHorizontal:
        return flip(true);
    case EditAction::FlipVertical:
        return flip(false);
    case EditAction::Rotate90CW:
        return rotate90(true);
    case EditAction::Rotate90CCW:
        return rotate90(false);
    }
    return false;
}

bool SelectTool::deleteSelection()
{
    if (!document() || !hasSelection())
        return false;
    QString err;
    if (!document()->canEditCurrentLayer(&err)) {
        showMessage(err);
        return true;
    }
    if (currentIsBitmap())
        return deleteBitmapRegion();
    DrawingEdit edit(document());
    if (!edit.begin(&err, false)) {
        showMessage(err);
        return true;
    }
    for (ArtLayer a : kAllLayers)
        sel::removeItems(editArt(edit, a), m_sel.of(a));
    edit.commit(tr("Delete"));
    m_sel.clear();
    m_pivotCustom = false;
    refreshGizmo(true);
    return true;
}

bool SelectTool::copySelection()
{
    if (!document() || !hasSelection())
        return false;
    if (currentIsBitmap()) {
        QRectF rect;
        const QImage img = regionImage(&rect);
        if (img.isNull())
            return true;
        QGuiApplication::clipboard()->setImage(img);
        return true;
    }
    Drawing *d = document()->currentDrawing();
    if (!d)
        return false;
    const QTransform toStage = localToStage();
    ArtContent out;
    for (ArtLayer a : candidateLayers()) {
        const ArtContent items = sel::extractItems(sel::slotArt(document(), *d, a), m_sel.of(a), toStage);
        out.fills += items.fills;
        out.strokes += items.strokes;
    }
    // Layers that aren't "candidates" any more (e.g. option toggled) are covered too.
    for (ArtLayer a : kAllLayers) {
        if (candidateLayers().contains(a) || m_sel.of(a).isEmpty())
            continue;
        const ArtContent items = sel::extractItems(sel::slotArt(document(), *d, a), m_sel.of(a), toStage);
        out.fills += items.fills;
        out.strokes += items.strokes;
    }
    if (out.fills.isEmpty() && out.strokes.isEmpty())
        return false;
    sel::writeClipboardArt(out);
    return true;
}

bool SelectTool::cutSelection()
{
    if (!copySelection())
        return hasSelection();
    return deleteSelection();
}

bool SelectTool::paste()
{
    if (!document())
        return false;
    QString err;
    if (!document()->canEditCurrentLayer(&err)) {
        showMessage(err);
        return true;
    }
    const bool bitmap = currentIsBitmap();
    if (bitmap) {
        const QImage img = QGuiApplication::clipboard()->image();
        if (img.isNull()) {
            showMessage(tr("The clipboard holds no image for this bitmap layer."));
            return true;
        }
        startFloatingPaste(img);
        return true;
    }
    if (!sel::clipboardHasArt()) {
        showMessage(tr("The clipboard holds no drawing art."));
        return false;
    }
    const ArtContent clip = sel::readClipboardArt();
    if (clip.fills.isEmpty() && clip.strokes.isEmpty())
        return false;
    DrawingEdit edit(document());
    if (!edit.begin(&err)) {
        showMessage(err);
        return true;
    }
    if (edit.artMode() != ArtMode::Vector) {
        edit.cancel();
        return true;
    }
    const QSet<Uid> added = sel::appendItems(edit.art(), clip, edit.stageToLocal());
    const ArtLayer layer = edit.artLayer();
    edit.commit(tr("Paste"));
    m_sel.clear();
    for (Uid uid : added)
        m_sel.add(layer, uid);
    m_pivotCustom = false;
    refreshGizmo(true);
    return true;
}

// ---------------------------------------------------------------------------
// Bitmap regions

QTransform SelectTool::localToPixel(const BitmapCanvas &bc) const
{
    QTransform t;
    t.scale(1.0 / bc.scale, 1.0 / bc.scale);
    t.translate(-bc.origin.x(), -bc.origin.y());
    return t;
}

QImage SelectTool::regionImage(QRectF *localRect) const
{
    if (m_floating) {
        if (localRect)
            *localRect = m_floatRect;
        return m_floatImage;
    }
    Drawing *d = document() ? document()->currentDrawing() : nullptr;
    if (!d || !m_hasRegion)
        return {};
    const BitmapCanvas &bc = sel::currentArt(document(), *d).bitmap;
    if (bc.isNull())
        return {};
    const QTransform l2p = localToPixel(bc);
    const QPainterPath px = l2p.map(m_region);
    const QRect box = px.boundingRect().toAlignedRect().intersected(bc.image.rect());
    if (box.isEmpty())
        return {};
    QImage sub = bc.image.copy(box).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage mask(box.size(), QImage::Format_ARGB32_Premultiplied);
    mask.fill(Qt::transparent);
    {
        QPainter mp(&mask);
        mp.translate(-box.topLeft());
        mp.fillPath(px, Qt::white);
    }
    {
        QPainter sp(&sub);
        sp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        sp.drawImage(0, 0, mask);
    }
    if (localRect)
        *localRect
            = QRectF(bc.toLocal(box.topLeft()), bc.toLocal(box.bottomRight() + QPoint(1, 1)));
    return sub;
}

bool SelectTool::liftRegion(bool clearPixels)
{
    if (!m_hasRegion || !document())
        return false;
    QRectF rect;
    const QImage img = regionImage(&rect);
    if (img.isNull()) {
        showMessage(tr("There are no pixels in the selected area."));
        return false;
    }
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err, false)) {
        showMessage(err);
        return false;
    }
    m_lifting = true;
    if (clearPixels) {
        BitmapCanvas &bc = m_edit.art().bitmap;
        const QPainterPath px = localToPixel(bc).map(m_region);
        QPainter p(&bc.image);
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.fillPath(px, Qt::black);
        p.end();
        m_edit.touch();
    }
    m_lifting = false;
    m_floatImage = img;
    m_floatRect = rect;
    m_floatXform = QTransform();
    m_floatBase = QTransform();
    m_floating = true;
    return true;
}

void SelectTool::commitFloating(const QString &text)
{
    if (!m_floating)
        return;
    m_floating = false;
    if (m_edit.isActive()) {
        BitmapCanvas &bc = m_edit.art().bitmap;
        const QRectF mapped = m_floatXform.mapRect(m_floatRect);
        bc.ensureCovers(mapped.adjusted(-2, -2, 2, 2));
        if (!bc.isNull()) {
            QPainter p(&bc.image);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setTransform(m_floatXform * localToPixel(bc));
            p.drawImage(m_floatRect, m_floatImage);
        }
        m_committing = true;
        m_lifting = true;
        m_edit.commit(text);
        m_lifting = false;
        m_committing = false;
    }
    m_floatImage = QImage();
    m_hasRegion = false;
    m_region = QPainterPath();
    m_gizmo.clear();
    m_pivotCustom = false;
    emit optionsChanged();
    requestRepaint();
}

void SelectTool::dropFloating()
{
    commitFloating(tr("Move Selection"));
}

void SelectTool::startFloatingPaste(const QImage &image)
{
    if (m_floating)
        dropFloating();
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err)) {
        showMessage(err);
        return;
    }
    if (m_edit.artMode() != ArtMode::Bitmap) {
        m_edit.cancel();
        return;
    }
    const double scale
        = std::max(1e-6, m_edit.art().bitmap.isNull() ? 1.0 : m_edit.art().bitmap.scale);
    const QSizeF size(image.width() * scale, image.height() * scale);
    const QPointF centre = m_edit.toLocal(QPointF(0, 0));
    m_floatRect = QRectF(centre - QPointF(size.width() / 2, size.height() / 2), size);
    m_floatImage = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    m_floatXform = QTransform();
    m_floatBase = QTransform();
    m_region = QPainterPath();
    m_region.addRect(m_floatRect);
    m_hasRegion = true;
    m_floating = true;
    m_pivotCustom = false;
    refreshGizmo(true);
}

bool SelectTool::deleteBitmapRegion()
{
    if (m_floating) {
        // Discard the floating pixels: they were already cleared from the canvas.
        m_floating = false;
        m_floatImage = QImage();
        if (m_edit.isActive()) {
            m_committing = true;
            m_edit.commit(tr("Delete"));
            m_committing = false;
        }
        m_hasRegion = false;
        m_gizmo.clear();
        emit optionsChanged();
        requestRepaint();
        return true;
    }
    DrawingEdit edit(document());
    QString err;
    if (!edit.begin(&err, false)) {
        showMessage(err);
        return true;
    }
    BitmapCanvas &bc = edit.art().bitmap;
    if (!bc.isNull()) {
        QPainter p(&bc.image);
        p.setCompositionMode(QPainter::CompositionMode_Clear);
        p.fillPath(localToPixel(bc).map(m_region), Qt::black);
    }
    edit.commit(tr("Delete"));
    return true;
}

// ---------------------------------------------------------------------------
// Painting

void SelectTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!document())
        return;
    const ThemeColors &c = Theme::colors();
    const QTransform s2v = view.stageToView();
    const QTransform l2s = localToStage();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    QPen outline(c.accent, 1.0, Qt::DashLine);
    outline.setCosmetic(true);
    // Light under the dashes, so that they show on dark art as well.
    const auto outlined = [&p, &outline](const QPainterPath &path) {
        p.setPen(QPen(QColor(255, 255, 255, 190), 3.0));
        p.drawPath(path);
        p.setPen(outline);
        p.drawPath(path);
    };

    if (m_floating && !m_floatImage.isNull()) {
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(m_floatXform * l2s * s2v);
        p.drawImage(m_floatRect, m_floatImage);
        p.restore();
    }

    if (currentIsBitmap()) {
        if (m_hasRegion) {
            p.setBrush(Qt::NoBrush);
            const QTransform t = (m_floating ? m_floatXform : QTransform()) * l2s * s2v;
            outlined(t.map(m_region));
        }
    } else if (Drawing *d = document()->currentDrawing(); d && !m_sel.isEmpty()) {
        p.setBrush(Qt::NoBrush);
        const QTransform t = l2s * s2v;
        const bool detailed = m_sel.count() <= 300;
        for (ArtLayer a : kAllLayers) {
            const QSet<Uid> &ids = m_sel.of(a);
            if (ids.isEmpty())
                continue;
            const ArtContent &art = sel::slotArt(document(), *d, a);
            for (const VectorStroke &s : art.strokes) {
                if (!ids.contains(s.uid))
                    continue;
                if (detailed) {
                    outlined(t.map(sel::strokeShape(s)));
                } else {
                    p.setPen(outline);
                    p.drawRect(t.mapRect(s.bounds()));
                }
            }
            for (const FillRegion &f : art.fills)
                if (ids.contains(f.uid)) {
                    if (detailed) {
                        outlined(t.map(f.path));
                    } else {
                        p.setPen(outline);
                        p.drawPath(t.map(f.path));
                    }
                }
        }
    }

    if (m_mode == Mode::Marquee) {
        QColor fill = c.accent;
        fill.setAlpha(28);
        p.setBrush(fill);
        p.setPen(outline);
        p.drawPath(s2v.map(marqueeStagePath()));
    }

    if (m_mode == Mode::Transform)
        paintSnap(p, m_snap, s2v, QRectF(view.rect()));

    if (m_gizmo.isValid())
        m_gizmo.paint(p, s2v, m_mode == Mode::Transform ? m_delta : QTransform());
    p.restore();
}

// ---------------------------------------------------------------------------
// Options

QWidget *SelectTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Mode"));
    f->addButtonRow(tr("Shape"), { tr("Marquee"), tr("Lasso") }, m_settings.lasso ? 1 : 0,
        [this](int i) { m_settings.lasso = (i == 1); });
    f->addCheck(
        tr("All art layers"), m_settings.allArtLayers,
        [this](bool v) { m_settings.allArtLayers = v; },
        tr("Select strokes and fills on every vector art layer of the drawing."));
    f->addCheck(
        tr("Permanent selection"), m_settings.permanent,
        [this](bool v) { m_settings.permanent = v; },
        tr("Keep the selection when the frame or layer changes."));
    f->addCheck(
        tr("Snap to objects"), document() && document()->viewOptions().snapToObjects,
        [this](bool v) { setSnapToObjects(v); },
        tr("A moved selection catches edges, middles, line ends and equal gaps. Hold Ctrl to "
           "move freely."));

    f->addSection(tr("Selection"));
    auto makeSpin = [f](double min, double max, const QString &suffix) {
        auto *s = new QDoubleSpinBox(f);
        s->setRange(min, max);
        s->setDecimals(1);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        return s;
    };
    auto *sx = makeSpin(-100000, 100000, tr(" px"));
    auto *sy = makeSpin(-100000, 100000, tr(" px"));
    auto *sw = makeSpin(0.1, 100000, tr(" px"));
    auto *sh = makeSpin(0.1, 100000, tr(" px"));
    auto *sa = makeSpin(-360, 360, QStringLiteral("°"));
    f->addWidget(tr("X"), sx);
    f->addWidget(tr("Y"), sy);
    f->addWidget(tr("Width"), sw);
    f->addWidget(tr("Height"), sh);
    f->addWidget(tr("Rotate"), sa);
    auto refresh = [this, sx, sy, sw, sh, sa]() {
        const QRectF r = selectionBounds();
        const bool has = !r.isNull();
        for (QDoubleSpinBox *s : { sx, sy, sw, sh, sa }) {
            s->blockSignals(true);
            s->setEnabled(has);
        }
        if (has) {
            sx->setValue(r.x());
            sy->setValue(r.y());
            sw->setValue(std::max(0.1, r.width()));
            sh->setValue(std::max(0.1, r.height()));
        } else {
            sx->setValue(0);
            sy->setValue(0);
            sw->setValue(0.1);
            sh->setValue(0.1);
        }
        sa->setValue(0);
        for (QDoubleSpinBox *s : { sx, sy, sw, sh, sa })
            s->blockSignals(false);
    };
    auto geometry = [this, sx, sy, sw, sh]() {
        setGeometry(sx->value(), sy->value(), sw->value(), sh->value());
    };
    connect(sx, &QDoubleSpinBox::valueChanged, f, geometry);
    connect(sy, &QDoubleSpinBox::valueChanged, f, geometry);
    connect(sw, &QDoubleSpinBox::valueChanged, f, geometry);
    connect(sh, &QDoubleSpinBox::valueChanged, f, geometry);
    connect(sa, &QDoubleSpinBox::valueChanged, f, [this, sa](double v) {
        if (m_gizmo.isValid() && std::abs(v) > 1e-9)
            applyTransform(rotationAbout(m_gizmo.pivot(), v), tr("Rotate Selection"));
    });
    connect(this, &Tool::optionsChanged, f, refresh);
    refresh();

    f->addSection(tr("Transform"));
    f->addFullWidthWidget(sel::actionRow(f,
        { tr("Flip horizontally"), tr("Flip vertically"), tr("Rotate 90° clockwise"),
            tr("Rotate 90° counter-clockwise") },
        { QStringLiteral("actions/mirror"), QStringLiteral("actions/mirror"),
            QStringLiteral("actions/rotate"), QStringLiteral("actions/rotate") },
        [this](int i) {
            switch (i) {
            case 0:
                flip(true);
                break;
            case 1:
                flip(false);
                break;
            case 2:
                rotate90(true);
                break;
            default:
                rotate90(false);
                break;
            }
        }));
    f->addNote(tr("Shift: add. Ctrl: toggle. Alt: lasso. Arrow keys nudge (Shift = 10 px)."));
    f->addStretch();
    return f;
}

QWidget *SelectTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    h->addWidget(makeBarCombo(tr("Shape"), { tr("Marquee"), tr("Lasso") }, m_settings.lasso ? 1 : 0,
        [this](int i) { m_settings.lasso = (i == 1); }, nullptr, w));
    h->addWidget(bar::toggle(w, QStringLiteral("linepaint/art-layers"),
        tr("Select on every vector art layer of the drawing"), m_settings.allArtLayers,
        [this](bool v) { m_settings.allArtLayers = v; }));
    h->addWidget(bar::toggle(w, QStringLiteral("actions/lock"),
        tr("Keep the selection when the frame or layer changes"), m_settings.permanent,
        [this](bool v) { m_settings.permanent = v; }));
    QToolButton *snap = bar::toggle(w, QStringLiteral("actions/snap-objects"),
        tr("Snap to objects (hold Ctrl to move freely)"),
        document() && document()->viewOptions().snapToObjects,
        [this](bool v) { setSnapToObjects(v); });
    if (document())
        connect(document(), &Document::viewOptionsChanged, snap, [this, snap] {
            snap->setChecked(document()->viewOptions().snapToObjects);
        });
    h->addWidget(snap);
    h->addWidget(makeBarSeparator(w));
    const QRectF r = selectionBounds();
    const bool has = !r.isNull();
    auto field = [&](const QString &label, double value, double min) {
        QWidget *f = bar::spin(w, label, min, 100000, has ? value : 0, 1, QString(), 64,
            [this, w](double) {
                // Read all four boxes so one edit applies a consistent geometry.
                const auto boxes = w->findChildren<QDoubleSpinBox *>();
                if (boxes.size() >= 4)
                    setGeometry(boxes[0]->value(), boxes[1]->value(), std::max(0.1, boxes[2]->value()),
                        std::max(0.1, boxes[3]->value()));
            });
        f->setEnabled(has);
        return f;
    };
    h->addWidget(field(tr("X"), r.x(), -100000));
    h->addWidget(field(tr("Y"), r.y(), -100000));
    h->addWidget(field(tr("W"), r.width(), 0.1));
    h->addWidget(field(tr("H"), r.height(), 0.1));
    return w;
}

void SelectTool::saveSettings(QSettings &s) const
{
    s.setValue("lasso", m_settings.lasso);
    s.setValue("allArtLayers", m_settings.allArtLayers);
    s.setValue("permanent", m_settings.permanent);
}

void SelectTool::loadSettings(QSettings &s)
{
    m_settings.lasso = s.value("lasso", m_settings.lasso).toBool();
    m_settings.allArtLayers = s.value("allArtLayers", m_settings.allArtLayers).toBool();
    m_settings.permanent = s.value("permanent", m_settings.permanent).toBool();
}

} // namespace wp
