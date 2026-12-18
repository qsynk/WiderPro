// Cutter, Smooth Editor, Drawing Pivot and Rotate View.

#include "app/Theme.h"
#include "core/TextSource.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolRegistry.h"
#include "tools/select/EditTools.h"
#include "widgets/OptionsForm.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(CutterTool)
WP_REGISTER_TOOL(SmoothEditorTool)
WP_REGISTER_TOOL(DrawingPivotTool)
WP_REGISTER_TOOL(RotateViewTool)

// ===========================================================================
// Cutter

QPainterPath CutterTool::currentShape() const
{
    QPainterPath p;
    if (m_rect)
        p.addRect(QRectF(m_start, m_end).normalized());
    else if (m_lasso.size() >= 3)
        p = sel::pathFromPolygon(m_lasso);
    return p;
}

void CutterTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    QString why;
    if (!document()->canEditCurrentLayer(&why)) {
        showMessage(why);
        return;
    }
    m_active = true;
    m_rect = bool(e.modifiers & Qt::AltModifier);
    m_start = m_end = e.stagePos;
    m_lasso.clear();
    m_lasso << e.stagePos;
    requestRepaint();
}

void CutterTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_end = e.stagePos;
    if (!m_rect && QLineF(m_lasso.last(), e.stagePos).length() > 1.0)
        m_lasso << e.stagePos;
    requestRepaint();
}

void CutterTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_end = e.stagePos;
    const QPainterPath shape = currentShape();
    m_active = false;
    m_lasso.clear();
    requestRepaint();
    if (shape.isEmpty() || shape.boundingRect().width() < 2 || shape.boundingRect().height() < 2)
        return;
    cutArea(shape);
}

void CutterTool::cancel()
{
    m_active = false;
    m_lasso.clear();
    requestRepaint();
}

void CutterTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active)
        return;
    const ThemeColors &c = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(c.accent, 1.2, Qt::DashLine);
    pen.setCosmetic(true);
    p.setPen(pen);
    QColor fill = c.accent;
    fill.setAlpha(m_settings.keepInside ? 14 : 36);
    p.setBrush(fill);
    QPainterPath shape = currentShape();
    if (shape.isEmpty() && !m_rect) {
        QPainterPath open;
        open.addPolygon(m_lasso);
        shape = open;
    }
    p.drawPath(view.stageToView().map(shape));
    p.restore();
}

bool CutterTool::cutArea(const QPainterPath &stageArea)
{
    if (!document())
        return false;
    DrawingEdit edit(document());
    QString err;
    if (!edit.begin(&err, false)) {
        showMessage(err);
        return false;
    }
    const QPainterPath area = edit.stageToLocal().map(stageArea);
    ArtContent &art = edit.art();
    const bool keepIn = m_settings.keepInside;

    if (edit.artMode() == ArtMode::Bitmap) {
        BitmapCanvas &bc = art.bitmap;
        if (bc.isNull()) {
            edit.cancel();
            return false;
        }
        const QTransform l2p = sel::localToPixel(bc);
        QPainterPath removed = l2p.map(area);
        if (keepIn) {
            QPainterPath whole;
            whole.addRect(QRectF(bc.image.rect()));
            removed = whole.subtracted(removed);
        }
        const QRect box = removed.boundingRect().toAlignedRect().intersected(bc.image.rect());
        if (box.isEmpty()) {
            edit.cancel();
            return false;
        }
        QImage sub = bc.image.copy(box).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QImage mask(box.size(), QImage::Format_ARGB32_Premultiplied);
        mask.fill(Qt::transparent);
        {
            QPainter mp(&mask);
            mp.translate(-box.topLeft());
            mp.fillPath(removed, Qt::white);
        }
        {
            QPainter sp(&sub);
            sp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            sp.drawImage(0, 0, mask);
        }
        {
            QPainter p(&bc.image);
            p.setCompositionMode(QPainter::CompositionMode_Clear);
            p.fillPath(removed, Qt::black);
        }
        if (QClipboard *cb = QGuiApplication::clipboard())
            cb->setImage(sub);
        edit.commit(tr("Cut"));
        return true;
    }

    QVector<VectorStroke> keptStrokes;
    QVector<FillRegion> keptFills;
    ArtContent removed;
    bool changed = false;
    for (const VectorStroke &s : art.strokes) {
        if (!s.isValid()) {
            keptStrokes.push_back(s);
            continue;
        }
        const QVector<VectorStroke> out = geom::clipStroke(s, area, !keepIn);
        if (out.isEmpty()) {
            keptStrokes.push_back(s);
            continue;
        }
        changed = true;
        removed.strokes += out;
        keptStrokes += geom::clipStroke(s, area, keepIn);
    }
    for (const FillRegion &f : art.fills) {
        const QPainterPath inside = f.path.intersected(area);
        const QPainterPath outside = f.path.subtracted(area);
        const QPainterPath &gone = keepIn ? outside : inside;
        QPainterPath keep = keepIn ? inside : outside;
        if (gone.elementCount() == 0 || gone.boundingRect().isEmpty()) {
            keptFills.push_back(f);
            continue;
        }
        changed = true;
        FillRegion r = f;
        r.uid = newUid();
        r.path = gone;
        if (!keep.isEmpty())
            r.textSource = {};
        removed.fills.push_back(r);
        if (keep.elementCount() > 0 && !keep.boundingRect().isEmpty()) {
            FillRegion k = f;
            k.path = keep;
            k.textSource = {};
            keptFills.push_back(k);
        }
    }
    if (!changed) {
        edit.cancel();
        showMessage(tr("There is no art inside the selection."));
        return false;
    }
    art.strokes = keptStrokes;
    art.fills = keptFills;
    // Clipboard: removed art in stage coordinates.
    ArtContent stageArt;
    for (const VectorStroke &s : removed.strokes)
        stageArt.strokes.push_back(geom::transformedStroke(s, edit.localToStage()));
    for (const FillRegion &f : removed.fills) {
        FillRegion c = f;
        typeset::transform(c, edit.localToStage());
        stageArt.fills.push_back(c);
    }
    sel::writeClipboardArt(stageArt);
    edit.commit(tr("Cut"));
    return true;
}

QWidget *CutterTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Cutter"));
    f->addCheck(
        tr("Keep inside"), m_settings.keepInside, [this](bool v) { m_settings.keepInside = v; },
        tr("Keep only the art inside the shape and cut away everything outside."));
    f->addNote(tr("Draw a lasso (hold Alt for a rectangle). The cut art is copied to the "
                  "clipboard so it can be pasted with the Select tool."));
    f->addStretch();
    return f;
}

void CutterTool::saveSettings(QSettings &s) const
{
    s.setValue("keepInside", m_settings.keepInside);
}

void CutterTool::loadSettings(QSettings &s)
{
    m_settings.keepInside = s.value("keepInside", m_settings.keepInside).toBool();
}

// ===========================================================================
// Smooth Editor

// Pinch by distance along the line, so a nearby crossing or another stroke
// inside the cursor does not move. Measure in stage space under scaled pegs.
bool SmoothEditorTool::beginPinch()
{
    const auto &lines = std::as_const(m_edit.art().strokes);
    const auto world = m_edit.localToStage();
    const double radius = m_settings.size / 2;
    double best = radius, anchor = 0;
    m_pinchIndex = -1;
    for (int i = int(lines.size()) - 1; i >= 0; --i) {
        const auto &line = lines[i];
        const int n = int(line.points.size());
        if (line.type == StrokeType::Invisible || n < 2)
            continue;
        double distance = 0;
        QPointF a = world.map(line.points.first().pos);
        for (int j = 1; j < n + int(line.closed); ++j) {
            const auto b = world.map(line.points[j % n].pos);
            const QLineF segment(a, b);
            const double len = segment.length();
            if (len > 1.e-8) {
                const double t
                    = std::clamp(QPointF::dotProduct(m_last - a, b - a) / (len * len), 0., 1.);
                const double gap = QLineF(segment.pointAt(t), m_last).length();
                if (gap < best) {
                    best = gap;
                    anchor = distance + len * t;
                    m_pinchIndex = i;
                }
            }
            distance += len;
            a = b;
        }
    }
    if (m_pinchIndex < 0)
        return false;
    const auto &line = lines[m_pinchIndex];
    m_original = line.points;
    const int n = int(m_original.size());
    QVector<double> arc { 0. };
    for (int i = 1; i < n + int(line.closed); ++i)
        arc.append(arc.last()
            + QLineF(world.map(line.points[i - 1].pos), world.map(line.points[i % n].pos))
                .length());
    const double length = arc.last();
    // Sparse lines need extra samples around the grab and at the falloff
    // boundary. Never resample the rest of the drawing.
    QVector<double> extra;
    const double step = radius / 6;
    for (int i = -6; i <= 6; ++i) {
        double d = anchor + i * step;
        if (line.closed && std::abs(i * step) > length / 2)
            continue;
        if (line.closed)
            d = std::fmod(d + length, length);
        if (d <= 0 || d >= length)
            continue;
        const auto right = std::lower_bound(arc.cbegin(), arc.cend(), d);
        const double margin = i == 0 ? 1.e-5 : step * .45;
        if (*right - d > margin && d - *(right - 1) > margin)
            extra.append(d);
    }
    std::sort(extra.begin(), extra.end());
    m_samples.clear();
    m_weights.clear();
    auto add = [&](const StrokePoint &pt, double d) {
        double distance = std::abs(d - anchor);
        if (line.closed)
            distance = std::min(distance, length - distance);
        const double u = std::clamp(1. - distance / radius, 0., 1.);
        m_samples.append(pt);
        m_weights.append(u * u * (3 - 2 * u));
    };
    int next = 0;
    for (int i = 0; i < n; ++i) {
        const auto &a = line.points[i];
        add(a, arc[i]);
        while (next < extra.size() && i + 1 < arc.size() && extra[next] < arc[i + 1]) {
            const double d = extra[next++];
            const auto &b = line.points[(i + 1) % n];
            const double t = (d - arc[i]) / (arc[i + 1] - arc[i]);
            add({ a.pos + t * (b.pos - a.pos), std::lerp(a.pressure, b.pressure, float(t)),
                    std::lerp(a.tiltX, b.tiltX, float(t)), std::lerp(a.tiltY, b.tiltY, float(t)) },
                d);
        }
    }
    return true;
}

void SmoothEditorTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err, false)) {
        showMessage(err);
        return;
    }
    if (m_edit.artMode() != ArtMode::Vector) {
        m_edit.cancel();
        showMessage(tr("The Smooth Editor works on vector art."));
        return;
    }
    m_active = true;
    m_changed = false;
    m_last = e.stagePos;
    if (m_settings.pinch) {
        if (!beginPinch())
            cancel();
    } else if (smoothAt(e.stagePos))
        m_edit.touch();
}

void SmoothEditorTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    if (m_pinchIndex >= 0) {
        auto &points = m_edit.art().strokes[m_pinchIndex].points;
        const QPointF delta = m_edit.toLocal(e.stagePos) - m_edit.toLocal(m_last);
        m_changed = !delta.isNull();
        points = m_changed ? m_samples : m_original;
        if (m_changed) {
            for (int i = 0; i < points.size(); ++i)
                points[i].pos += delta * m_weights[i];
        }
        m_edit.touch();
        return;
    }
    const QLineF seg(m_last, e.stagePos);
    const double step = std::max(1.0, m_settings.size / 4.0);
    const int n = std::max(1, int(std::ceil(seg.length() / step)));
    bool any = false;
    for (int i = 1; i <= n; ++i)
        any |= smoothAt(seg.pointAt(double(i) / n));
    m_last = e.stagePos;
    if (any)
        m_edit.touch();
}

void SmoothEditorTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    const bool pinch = m_pinchIndex >= 0;
    if (pinch)
        move(e);
    m_active = false;
    m_pinchIndex = -1;
    if (m_changed)
        m_edit.commit(pinch ? tr("Pinch Vector Line") : tr("Smooth Strokes"));
    else
        m_edit.cancel();
}

void SmoothEditorTool::cancel()
{
    if (m_active) {
        m_pinchIndex = -1;
        m_active = false;
        m_edit.cancel();
    }
}

bool SmoothEditorTool::smoothAt(const QPointF &stagePos)
{
    ArtContent &art = m_edit.art();
    const QPointF local = m_edit.toLocal(stagePos);
    const double scale = std::max(1e-6, m_edit.stageScale());
    const double radius = m_settings.size / 2.0 / scale;
    const QRectF reach(local.x() - radius, local.y() - radius, radius * 2, radius * 2);
    const double tolerance = (0.08 + 0.5 * m_settings.smoothness) / scale;
    bool changed = false;
    for (VectorStroke &s : art.strokes) {
        if (s.points.size() < 3 || !s.bounds().intersects(reach))
            continue;
        int lo = -1, hi = -1;
        for (int i = 0; i < s.points.size(); ++i) {
            if (QLineF(s.points[i].pos, local).length() <= radius) {
                if (lo < 0)
                    lo = i;
                hi = i;
            }
        }
        if (lo < 0)
            continue;
        lo = std::max(0, lo - 1);
        hi = std::min(int(s.points.size()) - 1, hi + 1);
        if (hi - lo < 2)
            continue;
        const QVector<StrokePoint> sub = s.points.mid(lo, hi - lo + 1);
        QVector<StrokePoint> smoothed = geom::smoothPoints(sub, m_settings.smoothness, 2);
        smoothed = geom::simplifyPoints(smoothed, tolerance);
        QVector<StrokePoint> out = s.points.mid(0, lo);
        out += smoothed;
        out += s.points.mid(hi + 1);
        s.points = out;
        changed = true;
    }
    m_changed |= changed;
    return changed;
}

QWidget *SmoothEditorTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Brush"));
    f->addButtonRow(
        tr("Mode"), { tr("Smooth"), tr("Pinch line") }, int(m_settings.pinch), [this](int mode) {
            m_settings.pinch = mode == 1;
            emit optionsChanged();
        });
    f->addSlider(
        tr("Size"), 4, 400, m_settings.size, 0, [this](double v) { m_settings.size = v; },
        tr(" px"));
    if (m_settings.pinch) {
        f->addNote(tr("Drag the nearest line. Size controls how far the bend extends along it."));
    } else {
        f->addSlider(
            tr("Smoothness"), 0, 100, m_settings.smoothness * 100, 0,
            [this](double v) { m_settings.smoothness = v / 100.0; }, tr(" %"));
        f->addNote(tr("Paint over strokes to smooth them and remove redundant points."));
    }
    f->addStretch();
    return f;
}

void SmoothEditorTool::saveSettings(QSettings &s) const
{
    s.setValue("size", m_settings.size);
    s.setValue("pinch", m_settings.pinch);
    s.setValue("smoothness", m_settings.smoothness);
}

void SmoothEditorTool::loadSettings(QSettings &s)
{
    m_settings.size = s.value("size", m_settings.size).toDouble();
    m_settings.pinch = s.value("pinch", false).toBool();
    m_settings.smoothness = s.value("smoothness", m_settings.smoothness).toDouble();
}

// ===========================================================================
// Drawing Pivot

void DrawingPivotTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err, false)) {
        showMessage(err);
        return;
    }
    m_active = true;
    m_changed = false;
    setPivotFromStage(e.stagePos);
}

void DrawingPivotTool::move(const ToolEvent &e)
{
    if (m_active)
        setPivotFromStage(e.stagePos);
}

void DrawingPivotTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    setPivotFromStage(e.stagePos);
    m_active = false;
    if (m_changed)
        m_edit.commit(tr("Set Drawing Pivot"));
    else
        m_edit.cancel();
    requestRepaint();
}

void DrawingPivotTool::cancel()
{
    if (m_active) {
        m_active = false;
        m_edit.cancel();
        requestRepaint();
    }
}

void DrawingPivotTool::setPivotFromStage(const QPointF &stage)
{
    Drawing *d = m_edit.drawing();
    if (!d)
        return;
    const QPointF local = m_edit.toLocal(stage);
    if (QLineF(local, d->pivot).length() > 1e-9) {
        d->pivot = local;
        m_changed = true;
        m_edit.touch();
    }
    requestRepaint();
}

void DrawingPivotTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!document())
        return;
    const Drawing *d = document()->currentDrawing();
    Layer *l = document()->currentLayer();
    if (!d || !l)
        return;
    const QPointF v = view.stageToView().map(
        l->worldTransform(document()->currentFrame()).map(d->pivot));
    const ThemeColors &c = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(c.accent, 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(v, 7.0, 7.0);
    p.drawLine(QPointF(v.x() - 14, v.y()), QPointF(v.x() + 14, v.y()));
    p.drawLine(QPointF(v.x(), v.y() - 14), QPointF(v.x(), v.y() + 14));
    p.setBrush(c.accent);
    p.drawEllipse(v, 2.0, 2.0);
    p.restore();
}

QWidget *DrawingPivotTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Pivot"));
    f->addFullWidthWidget(sel::actionRow(f, { tr("Reset to origin"), tr("Center on art") }, {},
        [this](int i) {
            if (!document())
                return;
            DrawingEdit edit(document());
            QString err;
            if (!edit.begin(&err, false)) {
                showMessage(err);
                return;
            }
            Drawing *d = edit.drawing();
            if (!d) {
                edit.cancel();
                return;
            }
            d->pivot = (i == 0) ? QPointF(0, 0) : d->bounds().center();
            edit.commit(tr("Set Drawing Pivot"));
            requestRepaint();
        }));
    f->addNote(tr("Click or drag on the canvas to place the pivot of the current drawing."));
    f->addStretch();
    return f;
}

// ===========================================================================
// Rotate View

double RotateViewTool::angleOf(const QPointF &viewPos) const
{
    const QPointF c(canvas()->width() / 2.0, canvas()->height() / 2.0);
    return QLineF(c, viewPos).angle();
}

void RotateViewTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !canvas())
        return;
    m_active = true;
    m_startAngle = angleOf(e.viewPos);
    m_startRotation = canvas()->rotation();
}

void RotateViewTool::move(const ToolEvent &e)
{
    if (!m_active || !canvas())
        return;
    double rotation = m_startRotation - (angleOf(e.viewPos) - m_startAngle);
    if (e.modifiers & Qt::ShiftModifier)
        rotation = std::round(rotation / 15.0) * 15.0;
    canvas()->setRotation(rotation);
}

void RotateViewTool::release(const ToolEvent &)
{
    m_active = false;
}

void RotateViewTool::doubleClick(const ToolEvent &)
{
    m_active = false;
    if (canvas())
        canvas()->setRotation(0.0);
}

void RotateViewTool::cancel()
{
    if (m_active && canvas())
        canvas()->setRotation(m_startRotation);
    m_active = false;
}

QWidget *RotateViewTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("View"));
    SliderSpin *angle = f->addSlider(
        tr("Angle"), -180, 180, canvas() ? canvas()->rotation() : 0.0, 1,
        [this](double v) {
            if (canvas())
                canvas()->setRotation(v);
        },
        QStringLiteral("°"));
    if (canvas()) {
        connect(canvas(), &CanvasView::viewChanged, angle, [this, angle]() {
            if (canvas())
                angle->setValue(canvas()->rotation());
        });
    }
    f->addFullWidthWidget(sel::actionRow(f, { tr("Reset rotation") }, {}, [this](int) {
        if (canvas())
            canvas()->setRotation(0.0);
    }));
    f->addNote(tr("Drag on the canvas to rotate the view. Shift snaps to 15 degrees; "
                  "double-click resets."));
    f->addStretch();
    return f;
}

} // namespace wp
