#include "tools/shapes/ShapeTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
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
    return document() ? snapToGrid(*document(), stage) : stage;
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
    const QString text = name();

    if (edit.artMode() == ArtMode::Bitmap) {
        if (invisible && !fill) {
            edit.cancel();
            showMessage(tr("Invisible strokes only exist on vector art layers."));
            return false;
        }
        const QColor c = doc->scene().palettes.colorOf(color);
        const QPainterPath path = shapePath(
            [&] {
                QVector<QPointF> l;
                for (const StrokePoint &p : pts)
                    l << p.pos;
                return l;
            }(),
            shape.closed, shape.smooth);
        ArtContent &art = edit.art();
        if (fill)
            paintops::paintPathIntoBitmap(art, path, c, edit.maskInvertsPaint());
        if (!invisible) {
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
        f.color = color;
        // The selected sub-layer receives its own fill; otherwise Line art fills go to Colour.
        (edit.subLayer() ? edit.art() : edit.art(paintops::fillTargetLayer(edit.artLayer())))
            .fills.push_back(f);
    }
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
    ArtContent &art = edit.art();
    if (s.drawBehind)
        art.strokes.push_front(st);
    else
        art.strokes.push_back(st);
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
    if (s.autoFill && shape.closed && supportsFill()) {
        QColor f = c;
        f.setAlpha(110);
        p.setPen(Qt::NoPen);
        p.setBrush(f);
        p.drawPath(path);
    }
    p.setBrush(Qt::NoBrush);
    if (s.style == 1) {
        QPen pen(Theme::colors().accent, 1.0 / view.viewScale(), Qt::DashLine);
        p.setPen(pen);
    } else {
        p.setPen(QPen(c, s.width, Qt::SolidLine, capOf(s.cap), joinOf(s.join)));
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
    f->addSection(tr("Stroke"));
    f->addSlider(
        tr("Line width"), 0.5, 100, s.width, 1, [&s](double v) { s.width = v; }, tr(" px"));
    f->addCombo(tr("Style"), { tr("Pencil line"), tr("Invisible stroke") }, s.style,
        [&s](int i) { s.style = i; });
    f->addCombo(
        tr("Cap"), { tr("Round"), tr("Flat"), tr("Square") }, s.cap, [&s](int i) { s.cap = i; });
    f->addCombo(
        tr("Join"), { tr("Round"), tr("Miter"), tr("Bevel") }, s.join, [&s](int i) { s.join = i; });
    f->addSection(tr("Options"));
    if (supportsFill())
        f->addCheck(
            tr("Auto fill"), s.autoFill, [&s](bool v) { s.autoFill = v; },
            tr("Also fill the closed shape with the current colour."));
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
    h->addWidget(makeBarCombo(tr("Style"), { tr("Pencil"), tr("Invisible") }, s.style,
        [](int i) { settings().style = i; }, nullptr, w));
    if (supportsFill())
        h->addWidget(bar::toggle(w, QStringLiteral("linepaint/auto-fill"),
            tr("Auto fill the closed shape with the current colour"), s.autoFill,
            [](bool v) { settings().autoFill = v; }));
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
    s.setValue("drawBehind", v.drawBehind);
}

void ShapeTool::loadSettings(QSettings &s)
{
    ShapeSettings &v = settings();
    v.width = std::clamp(s.value("width", v.width).toDouble(), 0.5, 100.0);
    v.cap = std::clamp(s.value("cap", v.cap).toInt(), 0, 2);
    v.join = std::clamp(s.value("join", v.join).toInt(), 0, 2);
    v.style = std::clamp(s.value("style", v.style).toInt(), 0, 1);
    v.autoFill = s.value("autoFill", v.autoFill).toBool();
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
    ShapeGeometry g;
    for (const StrokePoint &p : geom::rectanglePoints(dragRect(a, b, m)))
        g.points << p.pos;
    g.closed = true;
    g.smooth = false;
    return g;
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
}

} // namespace wp
