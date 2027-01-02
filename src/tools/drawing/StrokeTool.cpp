#include "tools/drawing/StrokeTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "guides/GuideMath.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(StrokeTool)

QPointF StrokeTool::snapToEnds(const QPointF &stagePos) const
{
    if (!m_settings.connectEnds || !m_edit.isActive())
        return stagePos;
    const double viewScale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    double best = 8.0 / viewScale; // 8 view pixels, in stage units
    QPointF result = stagePos;
    const QTransform toStage = m_edit.localToStage();
    for (const VectorStroke &s : std::as_const(m_edit.art().strokes)) {
        if (s.points.isEmpty() || s.closed)
            continue;
        for (const StrokePoint &p : { s.points.first(), s.points.last() }) {
            const QPointF st = toStage.map(p.pos);
            const double d = QLineF(st, stagePos).length();
            if (d <= best) {
                best = d;
                result = st;
            }
        }
    }
    return result;
}

QVector<StrokePoint> StrokeTool::currentPoints() const
{
    if (m_straight || m_settings.mode == 1) {
        StrokePoint a, b;
        a.pos = m_start;
        b.pos = m_end;
        return { a, b };
    }
    return m_points;
}

void StrokeTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_edit.setDocument(document());
    QString error;
    m_edit.setWrapPadding(true);
    m_edit.setExtendOnDraw(true);
    if (!m_edit.begin(&error)) {
        showMessage(error);
        return;
    }
    if (m_edit.artMode() != ArtMode::Vector) { // Invisible strokes only exist as vectors
        m_edit.cancel();
        showMessage(tr("Invisible strokes only exist on vector art layers."));
        return;
    }
    m_active = true;
    m_straight = false;
    m_start = snapToEnds(snapToGrid(*document(), e.stagePos));
    m_end = m_start;
    m_points.clear();
    StrokePoint p;
    p.pos = m_start;
    m_points.push_back(p);
    requestRepaint();
}

void StrokeTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    QPointF pos = e.stagePos;
    if (document()->viewOptions().alignWithGuides)
        pos = guides::constrain(guides::forLayer(document()->scene().guides, document()->currentLayer()), m_start, pos);
    m_end = pos;
    m_straight = (e.modifiers & Qt::ShiftModifier) != 0;
    if (!m_straight && m_settings.mode == 0) {
        StrokePoint p;
        p.pos = pos;
        m_points.push_back(p);
    }
    requestRepaint();
}

void StrokeTool::release(const ToolEvent &)
{
    if (!m_active)
        return;
    m_active = false;
    const bool line = m_straight || m_settings.mode == 1;
    QVector<StrokePoint> stage = currentPoints();
    const double viewScale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    if (stage.size() < 2 || geom::polylineLength(stage) * viewScale < 2.0) {
        m_edit.cancel(); // A click without a drag draws nothing
        m_points.clear();
        requestRepaint();
        return;
    }
    stage.last().pos = snapToEnds(stage.last().pos);
    QVector<StrokePoint> local;
    for (const StrokePoint &p : std::as_const(stage)) {
        StrokePoint q = p;
        q.pos = m_edit.toLocal(p.pos);
        local.push_back(q);
    }
    if (!line) {
        const QPointF first = local.first().pos, last = local.last().pos;
        local = geom::smoothPoints(local, m_settings.smoothing, 2);
        local = geom::simplifyPoints(local, 0.2 / std::max(0.05, m_edit.stageScale()));
        if (local.size() >= 2) { // Keep the (snapped) end points exact
            local.first().pos = first;
            local.last().pos = last;
        }
    }
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Invisible;
    s.color = document()->currentColor();
    s.width = 0;
    s.minWidth = 0;
    s.smooth = !line;
    s.points = local;

    ArtContent &art = m_edit.art();
    art.strokes.push_back(s);
    for (const QTransform &m : guides::symmetryTransforms(guides::forLayer(document()->scene().guides, document()->currentLayer()), m_start)) {
        const QTransform localMirror = m_edit.localToStage() * m * m_edit.stageToLocal();
        VectorStroke copy = geom::transformedStroke(s, localMirror);
        copy.uid = newUid();
        art.strokes.push_back(copy);
    }
    m_edit.commit(tr("Stroke"));
    m_points.clear();
    requestRepaint();
}

void StrokeTool::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_edit.cancel();
    m_points.clear();
    requestRepaint();
}

void StrokeTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active)
        return;
    const QVector<StrokePoint> pts = currentPoints();
    if (pts.size() < 2)
        return;
    const QPainterPath path = geom::centerlinePath(pts, false, !(m_straight || m_settings.mode == 1));
    QPen pen(Theme::colors().accent, 1.5, Qt::DashLine);
    pen.setCosmetic(true);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(view.stageToView().map(path));
    p.restore();
}

QWidget *StrokeTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    h->addWidget(makeBarCombo(tr("Mode"), { tr("Freehand"), tr("Line") }, m_settings.mode,
        [this](int i) { m_settings.mode = i; }, nullptr, w));
    h->addWidget(bar::toggle(w, QStringLiteral("tools/close-gap"), tr("Snap to nearby line ends"),
        m_settings.connectEnds, [this](bool v) { m_settings.connectEnds = v; }));
    h->addWidget(makeBarSeparator(w));
    auto *smooth = new BarSlider(
        tr("Smooth"), 0, 100, m_settings.smoothing * 100, 0, tr(" %"), 1.0, w);
    connect(smooth, &BarSlider::valueChanged, this,
        [this](double v) { m_settings.smoothing = v / 100.0; });
    h->addWidget(smooth);
    return w;
}

QWidget *StrokeTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Stroke"));
    f->addButtonRow(
        tr("Mode"), { tr("Freehand"), tr("Line") }, m_settings.mode,
        [this](int i) { m_settings.mode = i; });
    f->addCheck(
        tr("Connect line ends"), m_settings.connectEnds,
        [this](bool v) { m_settings.connectEnds = v; },
        tr("Snap the start and end of the stroke to nearby stroke ends."));
    f->addSlider(
        tr("Smooth stroke"), 0, 100, m_settings.smoothing * 100, 0,
        [this](double v) { m_settings.smoothing = v / 100.0; }, tr(" %"));
    f->addNote(tr("Strokes are invisible. Turn on View > Show Strokes to see them. Hold Shift "
                  "for a straight line."));
    f->addStretch();
    return f;
}

void StrokeTool::saveSettings(QSettings &s) const
{
    s.setValue("mode", m_settings.mode);
    s.setValue("connectEnds", m_settings.connectEnds);
    s.setValue("smoothing", m_settings.smoothing);
}

void StrokeTool::loadSettings(QSettings &s)
{
    m_settings.mode = std::clamp(s.value("mode", m_settings.mode).toInt(), 0, 1);
    m_settings.connectEnds = s.value("connectEnds", m_settings.connectEnds).toBool();
    m_settings.smoothing = s.value("smoothing", m_settings.smoothing).toDouble();
}

} // namespace wp
