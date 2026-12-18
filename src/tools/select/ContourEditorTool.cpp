#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolRegistry.h"
#include "tools/select/EditTools.h"
#include "widgets/OptionsForm.h"

#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPainterPathStroker>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(ContourEditorTool)

namespace {
    constexpr double kPointHitPx = 7.0;
    constexpr double kStrokeHitPx = 6.0;

    // Positions of the editable points of a fill path (all path elements).
    QPointF elementPos(const QPainterPath &path, int i)
    {
        const QPainterPath::Element e = path.elementAt(i);
        return QPointF(e.x, e.y);
    }

    QPainterPath removeFillElements(const QPainterPath &path, const std::set<int> &remove)
    {
        QPainterPath out;
        out.setFillRule(path.fillRule());
        bool pendingMove = false;
        const int n = path.elementCount();
        for (int i = 0; i < n; ++i) {
            const QPainterPath::Element e = path.elementAt(i);
            switch (e.type) {
            case QPainterPath::MoveToElement:
                if (remove.count(i))
                    pendingMove = true;
                else
                    out.moveTo(e.x, e.y);
                break;
            case QPainterPath::LineToElement:
                if (remove.count(i))
                    break;
                if (pendingMove || out.elementCount() == 0) {
                    out.moveTo(e.x, e.y);
                    pendingMove = false;
                } else {
                    out.lineTo(e.x, e.y);
                }
                break;
            case QPainterPath::CurveToElement:
                if (i + 2 < n) {
                    const QPainterPath::Element c2 = path.elementAt(i + 1);
                    const QPainterPath::Element end = path.elementAt(i + 2);
                    const bool dropEnd = remove.count(i + 2) > 0;
                    const bool dropControl = remove.count(i) > 0 || remove.count(i + 1) > 0;
                    if (dropEnd) {
                        // The curve's end point goes: so does the segment
                        // (the neighbours join, as when a line point goes).
                    } else if (pendingMove || out.elementCount() == 0) {
                        out.moveTo(end.x, end.y);
                        pendingMove = false;
                    } else if (dropControl) {
                        out.lineTo(end.x, end.y); // Without a handle the curve is straight
                    } else {
                        out.cubicTo(QPointF(e.x, e.y), QPointF(c2.x, c2.y), QPointF(end.x, end.y));
                    }
                    i += 2;
                }
                break;
            default:
                break;
            }
        }
        return out;
    }
}

QTransform ContourEditorTool::localToStage() const
{
    return sel::currentLocalToStage(document());
}

bool ContourEditorTool::isVisibleStroke(const VectorStroke &s) const
{
    return s.isValid()
        && (s.type != StrokeType::Invisible || document()->viewOptions().showInvisibleStrokes);
}

void ContourEditorTool::activate()
{
    clearPointSelection();
    // Point references are indices into one drawing: another frame, layer or
    // art layer would make them point at unrelated points.
    if (document() && m_contextLinks.isEmpty()) {
        Document *d = document();
        auto clear = [this]() { clearPointSelection(); };
        m_contextLinks << connect(d, &Document::currentFrameChanged, this, clear)
                       << connect(d, &Document::currentLayerChanged, this, clear)
                       << connect(d, &Document::currentArtLayerChanged, this, clear)
                       << connect(d, &Document::currentSubLayerChanged, this, clear)
                       << connect(d, &Document::editingMaskChanged, this, clear)
                       << connect(d, &Document::documentReset, this, clear);
    }
}

void ContourEditorTool::deactivate()
{
    for (const QMetaObject::Connection &c : std::as_const(m_contextLinks))
        disconnect(c);
    m_contextLinks.clear();
    cancel();
    clearPointSelection();
}

void ContourEditorTool::clearPointSelection()
{
    m_points.clear();
    m_active.clear();
    m_hover = 0;
    requestRepaint();
}

void ContourEditorTool::cancel()
{
    if (m_mode == Mode::Drag && m_edit.isActive())
        m_edit.cancel();
    m_mode = Mode::Idle;
    requestRepaint();
}

ContourEditorTool::Hit ContourEditorTool::pointAt(const QPointF &viewPos) const
{
    Hit best;
    Drawing *d = document() ? document()->currentDrawing() : nullptr;
    if (!d)
        return best;
    const QTransform t = localToStage() * (canvas() ? canvas()->stageToView() : QTransform());
    const ArtContent &art = sel::currentArt(document(), *d);
    double bestDist = kPointHitPx;
    for (const VectorStroke &s : art.strokes) {
        if (!isVisibleStroke(s) || !(m_active.contains(s.uid) || s.uid == m_hover))
            continue;
        for (int i = 0; i < s.points.size(); ++i) {
            const double dist = QLineF(t.map(s.points[i].pos), viewPos).length();
            if (dist <= bestDist) {
                bestDist = dist;
                best = { s.uid, i, false };
            }
        }
    }
    for (const FillRegion &f : art.fills) {
        if (!(m_active.contains(f.uid) || f.uid == m_hover))
            continue;
        for (int i = 0; i < f.path.elementCount(); ++i) {
            const double dist = QLineF(t.map(elementPos(f.path, i)), viewPos).length();
            if (dist <= bestDist) {
                bestDist = dist;
                best = { f.uid, i, true };
            }
        }
    }
    return best;
}

Uid ContourEditorTool::strokeAt(const QPointF &stagePos, double stageTol, bool *fill) const
{
    if (fill)
        *fill = false;
    Drawing *d = document() ? document()->currentDrawing() : nullptr;
    if (!d)
        return 0;
    const QTransform l2s = localToStage();
    bool ok = false;
    const QTransform s2l = l2s.inverted(&ok);
    if (!ok)
        return 0;
    const double scale = std::sqrt(std::abs(l2s.determinant()));
    const double tol = stageTol / std::max(1e-6, scale);
    const QPointF local = s2l.map(stagePos);
    const ArtContent &art = sel::currentArt(document(), *d);
    for (int i = art.strokes.size() - 1; i >= 0; --i) {
        if (isVisibleStroke(art.strokes[i]) && geom::hitStroke(art.strokes[i], local, tol))
            return art.strokes[i].uid;
    }
    const QRectF probe(local.x() - tol, local.y() - tol, tol * 2, tol * 2);
    for (int i = art.fills.size() - 1; i >= 0; --i) {
        const QPainterPath &p = art.fills[i].path;
        if (p.intersects(probe) && !p.contains(probe)) {
            if (fill)
                *fill = true;
            return art.fills[i].uid;
        }
    }
    return 0;
}

void ContourEditorTool::hover(const ToolEvent &e)
{
    const double vs = canvas() ? canvas()->viewScale() : 1.0;
    const Uid now = strokeAt(e.stagePos, kStrokeHitPx / std::max(1e-6, vs), nullptr);
    if (now != m_hover) {
        m_hover = now;
        requestRepaint();
    }
}

void ContourEditorTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    QString why;
    if (!document()->canEditCurrentLayer(&why)) {
        showMessage(why);
        return;
    }
    const Layer *curLayer = document()->currentLayer();
    const SubLayerDef *curSub = curLayer->subLayer(document()->currentSubLayer());
    const ArtMode curMode
        = curSub ? curSub->mode : curLayer->artMode[size_t(int(document()->currentArtLayer()))];
    if (curMode != ArtMode::Vector) {
        showMessage(tr("The Contour Editor works on vector art."));
        return;
    }
    m_pressStage = m_endStage = e.stagePos;
    m_pressView = e.viewPos;
    m_mods = e.modifiers;
    const bool shift = e.modifiers & Qt::ShiftModifier;
    const bool ctrl = e.modifiers & Qt::ControlModifier;

    // Make sure the stroke under the pointer is visible even without a hover event.
    const double vs = canvas() ? canvas()->viewScale() : 1.0;
    if (const Uid under = strokeAt(e.stagePos, kStrokeHitPx / std::max(1e-6, vs), nullptr))
        m_hover = under;

    const Hit hit = pointAt(e.viewPos);
    if (hit.index >= 0) {
        const PointRef ref { hit.uid, hit.index };
        if (ctrl) {
            if (!m_points.erase(ref))
                m_points.insert(ref);
        } else if (shift) {
            m_points.insert(ref);
        } else if (!m_points.count(ref)) {
            m_points.clear();
            m_points.insert(ref);
        }
        m_active.insert(hit.uid);
        if (m_points.count(ref)) {
            m_edit.setDocument(document());
            QString err;
            if (m_edit.begin(&err, false)) {
                if (m_edit.drawing()) { // Mask editing has no drawing to drag points in
                    m_orig = *m_edit.drawing();
                    m_mode = Mode::Drag;
                    m_moved = false;
                } else {
                    m_edit.cancel();
                }
            }
        }
        requestRepaint();
        return;
    }

    bool isFill = false;
    const Uid stroke = strokeAt(e.stagePos, kStrokeHitPx / std::max(1e-6, vs), &isFill);
    if (stroke) {
        if (ctrl && !isFill) {
            insertPointAt(e.stagePos, kStrokeHitPx / std::max(1e-6, vs));
            return;
        }
        if (!shift) {
            m_points.clear();
            m_active.clear();
        }
        m_active.insert(stroke);
        requestRepaint();
        return;
    }
    if (!shift) {
        m_points.clear();
        m_active.clear();
    }
    m_mode = Mode::Marquee;
    requestRepaint();
}

void ContourEditorTool::move(const ToolEvent &e)
{
    m_endStage = e.stagePos;
    if (m_mode == Mode::Drag)
        applyDrag(e.stagePos);
    else if (m_mode == Mode::Marquee)
        requestRepaint();
}

void ContourEditorTool::applyDrag(const QPointF &stageNow)
{
    if (!m_edit.isActive() || !m_edit.drawing())
        return;
    const QPointF delta = m_edit.toLocal(stageNow) - m_edit.toLocal(m_pressStage);
    *m_edit.drawing() = m_orig;
    ArtContent &art = m_edit.art();
    for (const PointRef &ref : m_points) {
        if (VectorStroke *s = art.findStroke(ref.first)) {
            if (ref.second >= 0 && ref.second < s->points.size())
                s->points[ref.second].pos += delta;
        } else if (FillRegion *f = art.findFill(ref.first)) {
            if (ref.second >= 0 && ref.second < f->path.elementCount()) {
                const QPointF p = elementPos(f->path, ref.second) + delta;
                f->textSource = {};
                f->path.setElementPositionAt(ref.second, p.x(), p.y());
            }
        }
    }
    m_moved = !qFuzzyIsNull(delta.x()) || !qFuzzyIsNull(delta.y());
    m_edit.touch();
    requestRepaint();
}

void ContourEditorTool::release(const ToolEvent &e)
{
    const Mode mode = m_mode;
    m_mode = Mode::Idle;
    if (mode == Mode::Drag) {
        applyDrag(e.stagePos);
        if (m_moved)
            m_edit.commit(tr("Move Points"));
        else
            m_edit.cancel();
    } else if (mode == Mode::Marquee) {
        QPainterPath area;
        area.addRect(QRectF(m_pressStage, e.stagePos).normalized());
        selectPointsInArea(area, true);
    }
    requestRepaint();
}

void ContourEditorTool::selectPointsInArea(const QPainterPath &stageArea, bool add)
{
    if (!document())
        return;
    Drawing *d = document()->currentDrawing();
    if (!d)
        return;
    bool ok = false;
    const QTransform s2l = localToStage().inverted(&ok);
    if (!ok)
        return;
    if (!add) {
        m_points.clear();
        m_active.clear();
    }
    const QPainterPath area = s2l.map(stageArea);
    const ArtContent &art = sel::currentArt(document(), *d);
    for (const VectorStroke &s : art.strokes) {
        if (!isVisibleStroke(s))
            continue;
        for (int i = 0; i < s.points.size(); ++i) {
            if (area.contains(s.points[i].pos)) {
                m_points.insert({ s.uid, i });
                m_active.insert(s.uid);
            }
        }
    }
    for (const FillRegion &f : art.fills) {
        for (int i = 0; i < f.path.elementCount(); ++i) {
            if (area.contains(elementPos(f.path, i))) {
                m_points.insert({ f.uid, i });
                m_active.insert(f.uid);
            }
        }
    }
    requestRepaint();
}

void ContourEditorTool::selectAllPoints()
{
    if (!document())
        return;
    QPainterPath all;
    all.addRect(QRectF(-1e7, -1e7, 2e7, 2e7));
    selectPointsInArea(all, false);
}

bool ContourEditorTool::deleteSelectedPoints()
{
    if (!document() || m_points.empty())
        return false;
    DrawingEdit edit(document());
    QString err;
    if (!edit.begin(&err, false)) {
        showMessage(err);
        return false;
    }
    ArtContent &art = edit.art();
    QSet<Uid> removeStrokes;
    bool changed = false;
    for (VectorStroke &s : art.strokes) {
        std::set<int> del;
        for (const PointRef &ref : m_points)
            if (ref.first == s.uid)
                del.insert(ref.second);
        if (del.empty())
            continue;
        changed = true;
        QVector<StrokePoint> keep;
        for (int i = 0; i < s.points.size(); ++i)
            if (!del.count(i))
                keep.push_back(s.points[i]);
        if (keep.size() < 2)
            removeStrokes.insert(s.uid);
        else {
            s.points = keep;
            if (keep.size() < 3)
                s.closed = false;
        }
    }
    for (FillRegion &f : art.fills) {
        std::set<int> del;
        for (const PointRef &ref : m_points)
            if (ref.first == f.uid)
                del.insert(ref.second);
        if (!del.empty()) {
            changed = true;
            f.textSource = {};
            f.path = removeFillElements(f.path, del);
        }
    }
    if (!changed) { // Stale references: nothing to delete, no undo step
        edit.cancel();
        m_points.clear();
        requestRepaint();
        return false;
    }
    sel::removeItems(art, removeStrokes);
    // Drop fills whose outline has collapsed.
    art.fills.erase(std::remove_if(art.fills.begin(), art.fills.end(),
                        [](const FillRegion &f) { return f.path.elementCount() < 3; }),
        art.fills.end());
    edit.commit(tr("Delete Points"));
    m_points.clear();
    Drawing *d = document()->currentDrawing();
    if (d) {
        QSet<Uid> alive;
        const ArtContent &a = sel::currentArt(document(), *d);
        for (const VectorStroke &s : a.strokes)
            alive.insert(s.uid);
        for (const FillRegion &f : a.fills)
            alive.insert(f.uid);
        m_active.intersect(alive);
    }
    requestRepaint();
    return true;
}

bool ContourEditorTool::insertPointAt(const QPointF &stagePos, double stageTol)
{
    if (!document())
        return false;
    DrawingEdit edit(document());
    QString err;
    if (!edit.begin(&err, false)) {
        showMessage(err);
        return false;
    }
    const QPointF p = edit.toLocal(stagePos);
    const double tol = stageTol / std::max(1e-6, edit.stageScale());
    ArtContent &art = edit.art();
    VectorStroke *best = nullptr;
    int bestSeg = -1;
    double bestT = 0, bestDist = 1e30;
    for (int si = art.strokes.size() - 1; si >= 0; --si) {
        VectorStroke &s = art.strokes[si];
        if (!isVisibleStroke(s) || s.points.size() < 2)
            continue;
        const int segs
            = s.closed && s.points.size() > 2 ? int(s.points.size()) : int(s.points.size()) - 1;
        for (int i = 0; i < segs; ++i) {
            const QPointF a = s.points[i].pos;
            const QPointF b = s.points[(i + 1) % s.points.size()].pos;
            const QPointF ab = b - a;
            const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
            double t
                = len2 > 1e-12 ? ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2 : 0;
            t = std::clamp(t, 0.0, 1.0);
            const double dist = QLineF(p, a + ab * t).length();
            if (dist < bestDist) {
                bestDist = dist;
                best = &s;
                bestSeg = i;
                bestT = t;
            }
        }
        if (best && bestDist <= s.width / 2.0 + tol)
            break;
    }
    if (!best || bestDist > best->width / 2.0 + tol) {
        edit.cancel();
        return false;
    }
    const StrokePoint &a = best->points[bestSeg];
    const StrokePoint &b = best->points[(bestSeg + 1) % best->points.size()];
    StrokePoint np;
    np.pos = a.pos + (b.pos - a.pos) * bestT;
    np.pressure = float(a.pressure + (b.pressure - a.pressure) * bestT);
    np.tiltX = float(a.tiltX + (b.tiltX - a.tiltX) * bestT);
    np.tiltY = float(a.tiltY + (b.tiltY - a.tiltY) * bestT);
    best->points.insert(bestSeg + 1, np);
    const Uid uid = best->uid;
    const int index = bestSeg + 1;
    edit.commit(tr("Insert Point"));
    m_points.clear();
    m_points.insert({ uid, index });
    m_active.insert(uid);
    requestRepaint();
    return true;
}

bool ContourEditorTool::wantsKey(const QKeyEvent *e) const
{
    const bool hasPoints = !m_points.empty() || !m_active.isEmpty();
    return hasPoints && (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Backspace);
}

bool ContourEditorTool::keyPress(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace)
        return deleteSelectedPoints();
    if (e->key() == Qt::Key_Escape && (!m_points.empty() || !m_active.isEmpty())) {
        clearPointSelection();
        return true;
    }
    return false;
}

bool ContourEditorTool::handleEditAction(EditAction action)
{
    switch (action) {
    case EditAction::Delete:
        return deleteSelectedPoints();
    case EditAction::SelectAll:
        selectAllPoints();
        return true;
    case EditAction::Deselect:
        clearPointSelection();
        return true;
    default:
        return false;
    }
}

void ContourEditorTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!document())
        return;
    Drawing *d = document()->currentDrawing();
    if (!d)
        return;
    const ThemeColors &c = Theme::colors();
    const QTransform t = localToStage() * view.stageToView();
    const ArtContent &art = sel::currentArt(document(), *d);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen thin(c.accent, 1.0);
    thin.setCosmetic(true);
    auto square = [&](const QPointF &v, bool selected) {
        const double r = 3.2;
        p.setPen(QPen(c.accent, 1.2));
        p.setBrush(selected ? c.accent : c.panel);
        p.drawRect(QRectF(v.x() - r, v.y() - r, 2 * r, 2 * r));
    };
    for (const VectorStroke &s : art.strokes) {
        if (!isVisibleStroke(s) || !(m_active.contains(s.uid) || s.uid == m_hover))
            continue;
        QColor line = c.accent;
        line.setAlpha(150);
        p.setPen(QPen(line, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(t.map(geom::centerlinePath(s.points, s.closed, s.smooth)));
        for (int i = 0; i < s.points.size(); ++i)
            square(t.map(s.points[i].pos), m_points.count({ s.uid, i }) > 0);
    }
    for (const FillRegion &f : art.fills) {
        if (!(m_active.contains(f.uid) || f.uid == m_hover))
            continue;
        QColor line = c.accent;
        line.setAlpha(150);
        p.setPen(QPen(line, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(t.map(f.path));
        for (int i = 0; i < f.path.elementCount(); ++i)
            square(t.map(elementPos(f.path, i)), m_points.count({ f.uid, i }) > 0);
    }
    if (m_mode == Mode::Marquee) {
        QColor fill = c.accent;
        fill.setAlpha(28);
        QPen dash(c.accent, 1.0, Qt::DashLine);
        dash.setCosmetic(true);
        p.setPen(dash);
        p.setBrush(fill);
        p.drawRect(QRectF(view.stageToView().map(m_pressStage), view.stageToView().map(m_endStage))
                       .normalized());
    }
    p.restore();
}

QWidget *ContourEditorTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Points"));
    f->addFullWidthWidget(
        sel::actionRow(f, { tr("Select all"), tr("Delete points") }, {}, [this](int i) {
            if (i == 0)
                selectAllPoints();
            else
                deleteSelectedPoints();
        }));
    f->addNote(tr("Hover a stroke to show its points. Click or drag a marquee to select points, "
                  "drag to move them. Ctrl+click on a stroke inserts a point."));
    f->addStretch();
    return f;
}

} // namespace wp
