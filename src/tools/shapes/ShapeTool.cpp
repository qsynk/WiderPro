#include "tools/shapes/ShapeTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "tools/select/SnapCollect.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/inkpaint/PaintOps.h"
#include "tools/inkpaint/FillOps.h"
#include "widgets/OptionsForm.h"

#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

WP_REGISTER_TOOL(LineTool)
WP_REGISTER_TOOL(RectangleTool)
WP_REGISTER_TOOL(EllipseTool)
WP_REGISTER_TOOL(PolylineTool)
WP_REGISTER_TOOL(PolygonTool)
WP_REGISTER_TOOL(CurveTool)

namespace {

    Qt::PenCapStyle capOf(int i)
    {
        return i == 1 ? Qt::FlatCap : (i == 2 ? Qt::SquareCap : Qt::RoundCap);
    }
    Qt::PenJoinStyle joinOf(int i)
    {
        return i == 1 ? Qt::MiterJoin : (i == 2 ? Qt::BevelJoin : Qt::RoundJoin);
    }

    QVector<StrokePoint> toStrokePoints(const QVector<QPointF> &pts)
    {
        QVector<StrokePoint> out;
        out.reserve(pts.size());
        for (const QPointF &p : pts) {
            StrokePoint sp;
            sp.pos = p;
            out.push_back(sp);
        }
        return out;
    }

    QPainterPath shapePath(const QVector<QPointF> &pts, bool closed, bool smooth)
    {
        QPainterPath path = geom::centerlinePath(toStrokePoints(pts), closed, smooth);
        if (closed)
            path.closeSubpath();
        return path;
    }

    // Rectangle spanned by a drag, with Shift (square) and Alt (from centre).
    QRectF dragRect(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m)
    {
        QPointF d = b - a;
        if (m & Qt::ShiftModifier) {
            const double s = std::max(std::abs(d.x()), std::abs(d.y()));
            d = QPointF(d.x() < 0 ? -s : s, d.y() < 0 ? -s : s);
        }
        if (m & Qt::AltModifier)
            return QRectF(a - d, a + d).normalized();
        return QRectF(a, a + d).normalized();
    }

    constexpr int kTapered = 3;

    // Points at most `step` apart along the straight segments, with a width
    // that runs to nothing at both ends.
    QVector<StrokePoint> tapered(const QVector<QPointF> &pts, double step)
    {
        QVector<QPointF> dense { pts.first() };
        for (int i = 1; i < pts.size(); ++i) {
            const double len = QLineF(pts[i - 1], pts[i]).length();
            const int parts = std::clamp(int(std::ceil(len / step)), 1, 500);
            for (int k = 1; k <= parts; ++k)
                dense.push_back(pts[i - 1] + (pts[i] - pts[i - 1]) * (double(k) / parts));
        }
        QVector<double> at(dense.size(), 0.0);
        for (int i = 1; i < dense.size(); ++i)
            at[i] = at[i - 1] + QLineF(dense[i - 1], dense[i]).length();
        const double total = std::max(1e-9, at.last());
        QVector<StrokePoint> out = toStrokePoints(dense);
        for (int i = 0; i < out.size(); ++i) {
            const double end = std::min(at[i], total - at[i]) / (total * 0.4);
            const double t = std::clamp(end, 0.0, 1.0);
            out[i].pressure = float(t * (2 - t));
        }
        return out;
    }

} // namespace

// --- ShapeTool ---------------------------------------------------------------

ShapeSettings &ShapeTool::settings()
{
    static ShapeSettings s;
    return s;
}

double ShapeTool::viewScale() const
{
    return canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
}

QPointF ShapeTool::snapped(const QPointF &stage) const
{
    m_snap = {};
    if (!document())
        return stage;
    const QPointF onGrid = snapToGrid(*document(), stage);
    if (!document()->viewOptions().snapToObjects)
        return onGrid;
    // Gathered once until the drawing, frame or layer changes.
    const SnapKey key { document()->undoStack()->index(), document()->currentFrame(),
        document()->currentLayerUid() };
    if (key != m_snapKey || m_snapTargets.xs.isEmpty()) {
        m_snapKey = key;
        m_snapTargets = collectSnapTargets(*document(), {});
    }
    m_snap = snapping::snapPoint(stage, m_snapTargets, 8.0 / viewScale());
    if (m_snap.point)
        return *m_snap.point;
    QPointF out = onGrid;
    if (m_snap.x)
        out.setX(*m_snap.x);
    if (m_snap.y)
        out.setY(*m_snap.y);
    return out;
}

void ShapeTool::paintCatch(QPainter &p, const CanvasView &view) const
{
    paintSnap(p, m_snap, view.stageToView(), QRectF(view.rect()));
}

bool ShapeTool::commitShape(const ShapeGeometry &shape)
{
    return drawShape(document(), shape);
}

bool ShapeTool::drawShape(Document *doc, const ShapeGeometry &shape)
{
    if (!doc || shape.points.size() < 2)
        return false;
    DrawingEdit edit(doc);
    QString error;
    edit.setWrapPadding(true);
    edit.setExtendOnDraw(true);
    if (!edit.begin(&error)) {
        showMessage(error);
        return false;
    }
    const ShapeSettings &s = settings();
    const double scale = std::max(1e-6, edit.stageScale());
    QVector<StrokePoint> pts;
    for (const QPointF &p : shape.points) {
        StrokePoint sp;
        sp.pos = edit.toLocal(p);
        pts.push_back(sp);
    }
    const ColorId color = doc->currentColor();
    const bool invisible = s.style == 1;
    const bool fill = s.autoFill && shape.closed && supportsFill();
    const bool line = !fill || s.outline;
    // Fill alone takes the current colour; with an outline it takes the second.
    const ColorId fillColor = line && !invisible ? doc->secondaryColor() : color;
    const bool taper = s.cap == kTapered && !shape.closed && !invisible;
    const QString text = name();

    if (edit.artMode() == ArtMode::Bitmap) {
        if (invisible && !fill) {
            edit.cancel();
            showMessage(tr("Invisible strokes only exist on vector art layers."));
            return false;
        }
        const QColor c = doc->scene().palettes.colorOf(color);
        QVector<QPointF> local;
        for (const StrokePoint &p : std::as_const(pts))
            local << p.pos;
        const QPainterPath path = shapePath(local, shape.closed, shape.smooth);
        ArtContent &art = edit.art();
        if (fill)
            paintops::paintPathIntoBitmap(art, path,
                doc->scene().palettes.colorOf(fillColor), edit.maskInvertsPaint());
        if (taper) {
            VectorStroke t;
            t.type = StrokeType::Brush;
            t.width = float(s.width / scale);
            t.smooth = false;
            t.points = tapered(local, 2.0 / scale);
            paintops::paintPathIntoBitmap(art, geom::strokeOutline(t), c, edit.maskInvertsPaint());
        } else if (!invisible && line) {
            QPen pen(Qt::black, s.width / scale, Qt::SolidLine, capOf(s.cap), joinOf(s.join));
            paintops::strokePathIntoBitmap(art, path, pen, c, s.drawBehind, edit.maskInvertsPaint());
        }
        edit.touch();
        edit.commit(text);
        return true;
    }

    if (fill) {
        QVector<QPointF> local;
        for (const StrokePoint &p : pts)
            local << p.pos;
        FillRegion f;
        f.uid = newUid();
        f.path = shapePath(local, true, shape.smooth);
        f.color = fillColor;
        // The selected sub-layer receives its own fill; otherwise Line art fills go to Colour.
        (edit.subLayer() ? edit.art() : edit.art(paintops::fillTargetLayer(edit.artLayer())))
            .fills.push_back(f);
    }
    if (line) {
        VectorStroke st;
        st.uid = newUid();
        st.type = invisible ? StrokeType::Invisible : StrokeType::Pencil;
        st.color = color;
        st.width = invisible ? 0.0f : float(s.width / scale);
        st.minWidth = st.width;
        st.points = pts;
        st.closed = shape.closed;
        st.smooth = shape.smooth;
        st.cap = capOf(s.cap);
        st.join = joinOf(s.join);
        if (taper) {
            QVector<QPointF> local;
            for (const StrokePoint &p : std::as_const(pts))
                local << p.pos;
            st.points = tapered(local, 4.0 / scale);
            st.minWidth = 0;
            st.smooth = false;
        }
        ArtContent &art = edit.art();
        if (s.drawBehind)
            art.strokes.push_front(st);
        else
            art.strokes.push_back(st);
    }
    edit.touch();
    edit.commit(text);
    return true;
}

void ShapeTool::paintShapePreview(QPainter &p, const CanvasView &view, const ShapeGeometry &shape,
    const QPointF &anchorStage, const QString &readout) const
{
    if (shape.points.size() < 2 || !document())
        return;
    const ShapeSettings &s = settings();
    QColor c = document()->scene().palettes.colorOf(document()->currentColor());
    const QPainterPath path = shapePath(shape.points, shape.closed, shape.smooth);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setTransform(view.stageToView(), true);
    const bool fill = s.autoFill && shape.closed && supportsFill();
    const bool line = !fill || s.outline;
    if (fill) {
        QColor f = line ? document()->scene().palettes.colorOf(document()->secondaryColor()) : c;
        f.setAlphaF(float(f.alphaF() * 0.6));
        p.setPen(Qt::NoPen);
        p.setBrush(f);
        p.drawPath(path);
    }
    p.setBrush(Qt::NoBrush);
    if (s.style == 1) {
        QPen pen(Theme::colors().accent, 1.0 / view.viewScale(), Qt::DashLine);
        p.setPen(pen);
    } else if (s.cap == kTapered && !shape.closed) {
        VectorStroke t;
        t.type = StrokeType::Brush;
        t.width = float(s.width);
        t.smooth = false;
        t.points = tapered(shape.points, 4.0);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPath(geom::strokeOutline(t));
        p.restore();
        p.save(); // The outline below is not wanted
        p.setPen(Qt::NoPen);
    } else {
        p.setPen(line ? QPen(c, s.width, Qt::SolidLine, capOf(s.cap), joinOf(s.join))
                      : QPen(Theme::colors().accent, 1.0 / view.viewScale()));
    }
    p.drawPath(path);
    p.restore();

    if (readout.isEmpty())
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeColors &t = Theme::colors();
    QFont f = p.font();
    f.setPointSizeF(std::max(8.0, f.pointSizeF() - 0.5));
    p.setFont(f);
    const QFontMetricsF fm(f);
    const QPointF at = view.stageToView().map(anchorStage) + QPointF(14, 14);
    QRectF box(at, QSizeF(fm.horizontalAdvance(readout) + 12, fm.height() + 6));
    p.setPen(QPen(t.border, 1));
    QColor bg = t.panel;
    bg.setAlpha(230);
    p.setBrush(bg);
    p.drawRoundedRect(box, 4, 4);
    p.setPen(t.text);
    p.drawText(box, Qt::AlignCenter, readout);
    p.restore();
}

QWidget *ShapeTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    ShapeSettings &s = settings();
    f->addSlider(
        tr("Line width"), 0.5, 100, s.width, 1,
        [this, &s](double v) {
            s.width = v;
            requestRepaint();
        },
        tr(" px"));
    if (supportsFill())
        f->addButtonRow(tr("Paint"), { tr("Line"), tr("Fill"), tr("Both") },
            !s.autoFill ? 0 : (s.outline ? 2 : 1), [&s](int i) {
                s.autoFill = i != 0;
                s.outline = i != 1;
            });
    addOwnOptions(f);
    if (hasEnds())
        f->addCombo(tr("Ends"), { tr("Round"), tr("Flat"), tr("Square"), tr("Tapered") }, s.cap,
            [&s](int i) { s.cap = i; });
    f->addSection(tr("More"), true);
    f->addCombo(
        tr("Join"), { tr("Round"), tr("Miter"), tr("Bevel") }, s.join, [&s](int i) { s.join = i; });
    f->addCombo(tr("Style"), { tr("Pencil line"), tr("Invisible stroke") }, s.style,
        [&s](int i) { s.style = i; });
    f->addCheck(
        tr("Draw behind"), s.drawBehind, [&s](bool v) { s.drawBehind = v; },
        tr("New strokes go under the existing art of the layer."));
    f->addStretch();
    return f;
}

QWidget *ShapeTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    ShapeSettings &s = settings();
    auto *width = new BarSlider(tr("Width"), 0.5, 100, s.width, 1, tr(" px"), 2.0, w);
    connect(width, &BarSlider::valueChanged, this, [](double v) { settings().width = v; });
    h->addWidget(width);
    if (supportsFill())
        h->addWidget(makeBarCombo(tr("Paint"), { tr("Line"), tr("Fill"), tr("Both") },
            !s.autoFill ? 0 : (s.outline ? 2 : 1),
            [](int i) {
                settings().autoFill = i != 0;
                settings().outline = i != 1;
            },
            nullptr, w));
    h->addWidget(bar::toggle(w, QStringLiteral("linepaint/draw-behind"),
        tr("Draw behind the existing art"), s.drawBehind,
        [](bool v) { settings().drawBehind = v; }));
    return w;
}

void ShapeTool::saveSettings(QSettings &s) const
{
    const ShapeSettings &v = settings();
    s.setValue("width", v.width);
    s.setValue("cap", v.cap);
    s.setValue("join", v.join);
    s.setValue("style", v.style);
    s.setValue("autoFill", v.autoFill);
    s.setValue("outline", v.outline);
    s.setValue("corner", v.corner);
    s.setValue("cornerSize", v.cornerSize);
    s.setValue("sides", v.sides);
    s.setValue("controls", v.controls);
    s.setValue("drawBehind", v.drawBehind);
}

void ShapeTool::loadSettings(QSettings &s)
{
    ShapeSettings &v = settings();
    v.width = std::clamp(s.value("width", v.width).toDouble(), 0.5, 100.0);
    v.cap = std::clamp(s.value("cap", v.cap).toInt(), 0, 3);
    v.join = std::clamp(s.value("join", v.join).toInt(), 0, 2);
    v.style = std::clamp(s.value("style", v.style).toInt(), 0, 1);
    v.autoFill = s.value("autoFill", v.autoFill).toBool();
    v.outline = s.value("outline", v.outline).toBool();
    v.corner = std::clamp(s.value("corner", v.corner).toInt(), 0, 2);
    v.cornerSize = std::clamp(s.value("cornerSize", v.cornerSize).toDouble(), 1.0, 500.0);
    v.sides = std::clamp(s.value("sides", v.sides).toInt(), 3, 12);
    v.controls = std::clamp(s.value("controls", v.controls).toInt(), 1, 2);
    v.drawBehind = s.value("drawBehind", v.drawBehind).toBool();
}

// --- DragShapeTool -------------------------------------------------------------

const Scene *DragShapeTool::liquidPreview() const
{
    return m_previewReady && m_preview ? &m_preview->scene() : nullptr;
}

void DragShapeTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    cancel();
    auto *doc = document();
    // Use the real drawing path on a private copy. A folder effect must see
    // the other children too, including shapes on separately animated layers.
    if (doc && !doc->editingMask() && doc->canEditCurrentLayer()) {
        for (auto *l = doc->currentLayer(); l; l = l->parent) {
            if (!std::any_of(l->effects.cbegin(), l->effects.cend(), [](const LayerEffect &fx) {
                    return fx.enabled && fx.type == LayerEffect::Type::LiquidShapes;
                }))
                continue;
            m_preview = std::make_unique<Document>();
            m_preview->resetScene(fillops::copyScene(doc->scene()));
            m_preview->setCurrentFrame(doc->currentFrame());
            m_preview->setCurrentLayer(doc->currentLayerUid());
            m_preview->setCurrentArtLayer(doc->currentArtLayer());
            m_preview->setCurrentSubLayer(doc->currentSubLayer());
            m_preview->setCurrentColor(doc->currentColor());
            m_preview->setViewOptions(doc->viewOptions());
            if (doc->hasSelection())
                m_preview->setSelection(doc->selection(), {});
            m_preview->undoStack()->clear();
            break;
        }
    }
    m_active = true;
    m_start = m_end = snapped(e.stagePos);
    m_mods = e.modifiers;
    requestRepaint();
}

void DragShapeTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_end = snapped(e.stagePos);
    m_mods = e.modifiers;
    if (m_preview) {
        m_preview->undoStack()->setIndex(0);
        m_previewReady = QLineF(m_start, m_end).length() * viewScale() >= 2.
            && drawShape(m_preview.get(), build(m_start, m_end, m_mods));
    }
    requestRepaint();
}

void DragShapeTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_preview.reset();
    m_previewReady = false;
    m_active = false;
    m_end = snapped(e.stagePos);
    m_mods = e.modifiers;
    requestRepaint();
    if (QLineF(m_start, m_end).length() * viewScale() < 2.0)
        return; // A click, not a drag
    commitShape(build(m_start, m_end, m_mods));
}

void DragShapeTool::cancel()
{
    m_preview.reset();
    m_previewReady = false;
    if (m_active) {
        m_active = false;
        requestRepaint();
    }
}

bool DragShapeTool::wantsKey(const QKeyEvent *e) const
{
    return m_active && e->key() == Qt::Key_Escape;
}

bool DragShapeTool::keyPress(QKeyEvent *e)
{
    if (m_active && e->key() == Qt::Key_Escape) {
        cancel();
        return true;
    }
    return false;
}

void DragShapeTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || liquidPreview())
        return;
    paintShapePreview(
        p, view, build(m_start, m_end, m_mods), m_end, readout(m_start, m_end, m_mods));
    paintCatch(p, view);
}

// --- Line / Rectangle / Ellipse ------------------------------------------------

ShapeGeometry LineTool::build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    QPointF end = b;
    if (m & Qt::ShiftModifier) {
        const QLineF l(a, b);
        const double step = 15.0;
        const double angle = std::round(l.angle() / step) * step; // QLineF angle is CCW
        QLineF snappedLine(a, b);
        snappedLine.setAngle(angle);
        snappedLine.setLength(l.length());
        end = snappedLine.p2();
    }
    ShapeGeometry g;
    g.points = { a, end };
    return g;
}

QString LineTool::readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    const ShapeGeometry g = build(a, b, m);
    const QLineF l(g.points[0], g.points[1]);
    return tr("%1 px  %2°")
        .arg(l.length(), 0, 'f', 1)
        .arg(std::fmod(360.0 - l.angle(), 360.0), 0, 'f', 0);
}

ShapeGeometry RectangleTool::build(
    const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    const ShapeSettings &s = settings();
    const QRectF r = dragRect(a, b, m);
    ShapeGeometry g;
    g.closed = true;
    g.smooth = false;
    const double c = std::min({ s.cornerSize, r.width() / 2, r.height() / 2 });
    if (s.corner == 0 || c <= 0) {
        for (const StrokePoint &p : geom::rectanglePoints(r))
            g.points << p.pos;
        return g;
    }
    // Clockwise, from the top edge: the centre of each corner and its start angle.
    const struct {
        QPointF centre;
        double from;
    } corners[] = { { { r.right() - c, r.top() + c }, -0.5 },
        { { r.right() - c, r.bottom() - c }, 0.0 }, { { r.left() + c, r.bottom() - c }, 0.5 },
        { { r.left() + c, r.top() + c }, 1.0 } };
    const int steps = s.corner == 1 ? 1 : 12;
    for (const auto &corner : corners)
        for (int i = 0; i <= steps; ++i) {
            const double angle = (corner.from + 0.5 * i / steps) * std::numbers::pi;
            g.points << corner.centre + QPointF(std::cos(angle), std::sin(angle)) * c;
        }
    return g;
}

void RectangleTool::addOwnOptions(OptionsForm *f)
{
    ShapeSettings &s = settings();
    f->addButtonRow(tr("Corners"), { tr("Sharp"), tr("Bevel"), tr("Round") }, s.corner,
        [&s](int i) { s.corner = i; });
    f->addSlider(
        tr("Corner size"), 1, 200, s.cornerSize, 0, [&s](double v) { s.cornerSize = v; },
        tr(" px"));
}

QString RectangleTool::readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    const QRectF r = dragRect(a, b, m);
    return tr("%1 × %2").arg(r.width(), 0, 'f', 1).arg(r.height(), 0, 'f', 1);
}

ShapeGeometry EllipseTool::build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    ShapeGeometry g;
    for (const StrokePoint &p : geom::ellipsePoints(dragRect(a, b, m)))
        g.points << p.pos;
    g.closed = true;
    g.smooth = true;
    return g;
}

QString EllipseTool::readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    const QRectF r = dragRect(a, b, m);
    return tr("%1 × %2").arg(r.width(), 0, 'f', 1).arg(r.height(), 0, 'f', 1);
}

// --- Polygon / Curve ---------------------------------------------------------------

ShapeGeometry PolygonTool::build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    const QRectF r = dragRect(a, b, m);
    const int n = std::clamp(settings().sides, 3, 12);
    ShapeGeometry g;
    g.closed = true;
    g.smooth = false;
    // Even-sided ones stand on a flat side, odd ones point up.
    const double start = -std::numbers::pi / 2 + (n % 2 ? 0.0 : std::numbers::pi / n);
    for (int i = 0; i < n; ++i) {
        const double angle = start + 2 * std::numbers::pi * i / n;
        g.points << r.center()
                + QPointF(std::cos(angle) * r.width() / 2, std::sin(angle) * r.height() / 2);
    }
    return g;
}

QString PolygonTool::readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
{
    const QRectF r = dragRect(a, b, m);
    return tr("%1 × %2").arg(r.width(), 0, 'f', 1).arg(r.height(), 0, 'f', 1);
}

void PolygonTool::addOwnOptions(OptionsForm *f)
{
    ShapeSettings &s = settings();
    f->addSlider(tr("Sides"), 3, 12, s.sides, 0, [&s](double v) { s.sides = int(v); });
}

void CurveTool::addOwnOptions(OptionsForm *f)
{
    ShapeSettings &s = settings();
    f->addButtonRow(tr("Bends"), { tr("One"), tr("Two") }, s.controls - 1,
        [&s](int i) { s.controls = i + 1; });
}

ShapeGeometry CurveTool::geometry() const
{
    ShapeGeometry g;
    if (m_stage == 0)
        return g;
    g.smooth = false;
    QVector<QPointF> c = m_controls;
    if (m_stage == 2 && c.size() < settings().controls)
        c << m_hover; // The next bend follows the pointer
    constexpr int parts = 64;
    for (int i = 0; i <= parts; ++i) {
        const double t = double(i) / parts, u = 1 - t;
        if (c.isEmpty())
            g.points << m_start * u + m_end * t;
        else if (c.size() == 1)
            g.points << m_start * (u * u) + c[0] * (2 * u * t) + m_end * (t * t);
        else
            g.points << m_start * (u * u * u) + c[0] * (3 * u * u * t) + c[1] * (3 * u * t * t)
                    + m_end * (t * t * t);
    }
    return g;
}

bool CurveTool::finish()
{
    if (m_stage != 2)
        return false;
    ShapeGeometry g = geometry();
    m_stage = 0;
    m_controls.clear();
    requestRepaint();
    return commitShape(g);
}

void CurveTool::deactivate()
{
    // What has been placed is kept, without the bend still under the pointer.
    if (m_stage == 2 && !m_controls.isEmpty()) {
        m_hover = m_controls.last();
        finish();
    }
}

void CurveTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    if (m_stage == 2) {
        m_hover = snapped(e.stagePos);
        return;
    }
    m_stage = 1;
    m_controls.clear();
    m_start = m_end = m_hover = snapped(e.stagePos);
    requestRepaint();
}

void CurveTool::move(const ToolEvent &e)
{
    if (m_stage == 1)
        m_end = snapped(e.stagePos);
    else if (m_stage == 2)
        m_hover = snapped(e.stagePos);
    requestRepaint();
}

void CurveTool::release(const ToolEvent &e)
{
    if (m_stage == 1) {
        m_end = m_hover = snapped(e.stagePos);
        m_stage = QLineF(m_start, m_end).length() * viewScale() < 2.0 ? 0 : 2;
    } else if (m_stage == 2) {
        m_hover = snapped(e.stagePos);
        m_controls << m_hover;
        if (m_controls.size() >= settings().controls)
            finish();
    }
    requestRepaint();
}

void CurveTool::hover(const ToolEvent &e)
{
    if (m_stage != 2)
        return;
    m_hover = snapped(e.stagePos);
    requestRepaint();
}

bool CurveTool::wantsKey(const QKeyEvent *e) const
{
    return m_stage != 0
        && (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter
            || e->matches(QKeySequence::Undo));
}

bool CurveTool::keyPress(QKeyEvent *e)
{
    if (!wantsKey(e))
        return false;
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
        finish();
    else
        cancel();
    return true;
}

void CurveTool::cancel()
{
    m_stage = 0;
    m_controls.clear();
    requestRepaint();
}

void CurveTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (m_stage == 0)
        return;
    paintShapePreview(p, view, geometry(), m_stage == 1 ? m_end : m_hover, {});
    paintCatch(p, view);
}

// --- PolylineTool -------------------------------------------------------------------

namespace {

    void appendSegment(QVector<QPointF> &out, const PolylineTool::Node &a,
        const PolylineTool::Node &b, bool includeEnd)
    {
        const bool curved = !a.out.isNull() || !b.in.isNull();
        if (!curved) {
            if (out.isEmpty())
                out.push_back(a.pos);
            if (includeEnd)
                out.push_back(b.pos);
            return;
        }
        const QPointF c1 = a.pos + a.out, c2 = b.pos + b.in;
        const double len
            = QLineF(a.pos, c1).length() + QLineF(c1, c2).length() + QLineF(c2, b.pos).length();
        const int n = std::clamp(int(len / 4.0), 8, 64);
        if (out.isEmpty())
            out.push_back(a.pos);
        for (int i = 1; i <= n; ++i) {
            if (i == n && !includeEnd)
                break;
            const double t = double(i) / n, u = 1 - t;
            out.push_back(
                u * u * u * a.pos + 3 * u * u * t * c1 + 3 * u * t * t * c2 + t * t * t * b.pos);
        }
    }

} // namespace

ShapeGeometry PolylineTool::buildGeometry(const QVector<Node> &nodes, bool closed)
{
    ShapeGeometry g;
    g.closed = closed;
    g.smooth = false;
    if (nodes.isEmpty())
        return g;
    for (int i = 1; i < nodes.size(); ++i)
        appendSegment(g.points, nodes[i - 1], nodes[i], true);
    if (nodes.size() == 1)
        g.points.push_back(nodes[0].pos);
    if (closed && nodes.size() > 2)
        appendSegment(g.points, nodes.last(), nodes.first(), false);
    return g;
}

void PolylineTool::activate()
{
    if (Document *d = document()) {
        connect(d, &Document::documentReset, this, &PolylineTool::cancel, Qt::UniqueConnection);
        connect(
            d, &Document::currentFrameChanged, this, &PolylineTool::cancel, Qt::UniqueConnection);
        connect(
            d, &Document::currentLayerChanged, this, &PolylineTool::cancel, Qt::UniqueConnection);
    }
}

void PolylineTool::deactivate()
{
    if (m_nodes.size() >= 2)
        finish(false);
    else
        cancel();
    if (Document *d = document())
        d->disconnect(this);
}

void PolylineTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    const QPointF p = snapped(e.stagePos);
    // Clicking the first point closes the shape.
    if (m_nodes.size() >= 3 && QLineF(p, m_nodes.first().pos).length() * viewScale() <= 8.0) {
        finish(true);
        m_pressed = false;
        return;
    }
    m_pressed = true;
    m_dragging = false;
    m_pressStage = p;
    m_pressView = e.viewPos;
    Node n;
    n.pos = p;
    m_nodes.push_back(n);
    m_hover = p;
    requestRepaint();
}

void PolylineTool::move(const ToolEvent &e)
{
    if (!m_pressed || m_nodes.isEmpty())
        return;
    if (!m_dragging && QLineF(m_pressView, e.viewPos).length() < 4.0)
        return;
    m_dragging = true;
    const QPointF d = e.stagePos - m_pressStage;
    Node &n = m_nodes.last();
    n.out = d;
    n.in = -d;
    m_hover = e.stagePos;
    requestRepaint();
}

void PolylineTool::release(const ToolEvent &)
{
    m_pressed = false;
    m_dragging = false;
}

void PolylineTool::hover(const ToolEvent &e)
{
    if (m_nodes.isEmpty())
        return;
    m_hover = snapped(e.stagePos);
    requestRepaint();
}

void PolylineTool::doubleClick(const ToolEvent &)
{
    finish(false);
}

bool PolylineTool::wantsKey(const QKeyEvent *e) const
{
    if (m_nodes.isEmpty())
        return false;
    const int k = e->key();
    return k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Escape
        || k == Qt::Key_Backspace;
}

bool PolylineTool::keyPress(QKeyEvent *e)
{
    if (m_nodes.isEmpty())
        return false;
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        finish(false);
        return true;
    }
    if (e->key() == Qt::Key_Escape) {
        cancel();
        return true;
    }
    if (e->key() == Qt::Key_Backspace) {
        m_nodes.removeLast();
        requestRepaint();
        return true;
    }
    return false;
}

void PolylineTool::cancel()
{
    m_pressed = m_dragging = false;
    if (!m_nodes.isEmpty()) {
        m_nodes.clear();
        requestRepaint();
    }
}

bool PolylineTool::finish(bool closed)
{
    const QVector<Node> nodes = m_nodes;
    m_nodes.clear();
    m_pressed = m_dragging = false;
    requestRepaint();
    if (nodes.size() < 2) {
        return false;
    }
    return commitShape(buildGeometry(nodes, closed && nodes.size() > 2));
}

void PolylineTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (m_nodes.isEmpty())
        return;
    // Nodes so far plus a rubber-band segment to the cursor.
    QVector<Node> nodes = m_nodes;
    if (!m_pressed) {
        Node h;
        h.pos = m_hover;
        nodes.push_back(h);
    }
    const ShapeGeometry g = buildGeometry(nodes, false);
    paintShapePreview(p, view, g, m_hover, {});
    // Corner handles.
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeColors &t = Theme::colors();
    for (int i = 0; i < m_nodes.size(); ++i) {
        const QPointF v = view.stageToView().map(m_nodes[i].pos);
        p.setPen(QPen(t.accent, 1.5));
        p.setBrush(i == 0 ? t.accent : t.panel);
        p.drawRect(QRectF(v - QPointF(3.5, 3.5), QSizeF(7, 7)));
        if (!m_nodes[i].out.isNull()) {
            for (const QPointF &h : { m_nodes[i].out, m_nodes[i].in }) {
                const QPointF hv = view.stageToView().map(m_nodes[i].pos + h);
                p.setPen(QPen(t.accent, 1.0));
                p.drawLine(v, hv);
                p.setBrush(t.accent);
                p.drawEllipse(hv, 2.5, 2.5);
            }
        }
    }
    p.restore();
    paintCatch(p, view);
}

} // namespace wp
