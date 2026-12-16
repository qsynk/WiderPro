#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/select/EditTools.h"
#include "tools/select/SelectTool.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>

#include <algorithm>

namespace wp {

WP_REGISTER_TOOL(PerspectiveTool)

namespace {
    constexpr ArtLayer kAllLayers[] = { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour,
        ArtLayer::Underlay };
    constexpr double kCornerHitPx = 10.0;
}

QTransform PerspectiveTool::localToStage() const
{
    return sel::currentLocalToStage(document());
}

const sel::ItemSet *PerspectiveTool::selectedItems() const
{
    if (m_source)
        return &m_source->selection();
    if (toolManager()) {
        if (auto *s = dynamic_cast<SelectTool *>(toolManager()->tool(QStringLiteral("select"))))
            return &s->selection();
    }
    return nullptr;
}

void PerspectiveTool::activate()
{
    if (!document())
        return;
    if (!m_connected) {
        m_connected = true;
        Document *d = document();
        connect(d, &Document::currentFrameChanged, this, &PerspectiveTool::refreshCage);
        connect(d, &Document::currentLayerChanged, this, &PerspectiveTool::refreshCage);
        connect(d, &Document::currentArtLayerChanged, this, &PerspectiveTool::refreshCage);
        connect(d, &Document::currentSubLayerChanged, this, &PerspectiveTool::refreshCage);
        connect(d, &Document::documentReset, this, [this]() {
            m_dragging = false;
            m_quad.clear();
            requestRepaint();
        });
        connect(d, &Document::drawingChanged, this, [this]() {
            if (!m_ownChange && !m_dragging)
                refreshCage();
        });
    }
    refreshCage();
}

void PerspectiveTool::deactivate()
{
    cancel();
    if (m_connected && document())
        document()->disconnect(this);
    m_connected = false;
}

void PerspectiveTool::refreshCage()
{
    m_quad.clear();
    m_items.clear();
    m_wholeLayer = true;
    if (!document()) {
        requestRepaint();
        return;
    }
    Layer *l = document()->currentLayer();
    Drawing *d = document()->currentDrawing();
    if (!l || !d || !l->isDrawingLayer()) {
        requestRepaint();
        return;
    }
    const ArtLayer cur = document()->currentArtLayer();
    if (const sel::ItemSet *s = selectedItems(); s && !s->isEmpty()) {
        m_items = *s;
        m_items.prune(document(), *d);
        if (!m_items.isEmpty())
            m_wholeLayer = false;
    }
    if (m_wholeLayer) {
        if (sel::currentArtMode(document()) != ArtMode::Vector) {
            requestRepaint();
            return;
        }
        const ArtContent &art = sel::currentArt(document(), *d);
        for (const VectorStroke &st : art.strokes)
            if (st.isValid() && st.type != StrokeType::Invisible)
                m_items.add(cur, st.uid);
        for (const FillRegion &f : art.fills)
            m_items.add(cur, f.uid);
    }
    const QRectF r = sel::itemsBounds(document(), *d, m_items);
    if (!r.isNull()) {
        const QTransform t = localToStage();
        m_quad << t.map(r.topLeft()) << t.map(r.topRight()) << t.map(r.bottomRight())
               << t.map(r.bottomLeft());
    }
    m_origQuad = m_quad;
    requestRepaint();
}

int PerspectiveTool::cornerAt(const QPointF &viewPos) const
{
    if (m_quad.size() != 4)
        return -1;
    const QTransform s2v = canvas() ? canvas()->stageToView() : QTransform();
    int best = -1;
    double bestDist = kCornerHitPx;
    for (int i = 0; i < 4; ++i) {
        const double d = QLineF(s2v.map(m_quad[i]), viewPos).length();
        if (d <= bestDist) {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

void PerspectiveTool::hover(const ToolEvent &e)
{
    if (canvas())
        canvas()->setCursor(cornerAt(e.viewPos) >= 0 ? QCursor(Qt::CrossCursor)
                                                      : QCursor(Qt::ArrowCursor));
}

void PerspectiveTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    if (m_quad.size() != 4)
        refreshCage();
    if (m_quad.size() != 4) {
        showMessage(tr("There is no vector art to distort."));
        return;
    }
    const int corner = cornerAt(e.viewPos);
    if (corner < 0)
        return;
    m_edit.setDocument(document());
    QString err;
    if (!m_edit.begin(&err, false)) {
        showMessage(err);
        return;
    }
    if (!m_edit.drawing()) { // Mask editing has no drawing to distort
        m_edit.cancel();
        showMessage(tr("Masks cannot be distorted with this tool."));
        return;
    }
    m_orig = *m_edit.drawing();
    m_origQuad = m_quad;
    m_corner = corner;
    m_dragging = true;
    m_moved = false;
}

void PerspectiveTool::move(const ToolEvent &e)
{
    if (!m_dragging || m_corner < 0)
        return;
    m_quad[m_corner] = e.stagePos;
    applyCage();
}

void PerspectiveTool::applyCage()
{
    if (!m_edit.isActive() || !m_edit.drawing())
        return;
    QTransform stageT;
    if (!QTransform::quadToQuad(m_origQuad, m_quad, stageT))
        return; // Degenerate quad: keep the last good state
    const QTransform localT = m_edit.localToStage() * stageT * m_edit.stageToLocal();
    *m_edit.drawing() = m_orig;
    const bool onSub = document()->currentSubLayer() != 0;
    for (ArtLayer a : kAllLayers) {
        if (onSub) {
            // The items live in the current art layer's slot and map to the sub-layer.
            if (a == document()->currentArtLayer())
                sel::transformItems(m_edit.art(), m_items.of(a), localT);
            continue;
        }
        sel::transformItems(m_edit.art(a), m_items.of(a), localT);
    }
    m_moved = (m_quad != m_origQuad);
    m_edit.touch();
    requestRepaint();
}

void PerspectiveTool::release(const ToolEvent &e)
{
    if (!m_dragging)
        return;
    if (m_corner >= 0)
        m_quad[m_corner] = e.stagePos;
    applyCage();
    m_dragging = false;
    if (m_moved) {
        m_ownChange = true;
        m_edit.commit(tr("Perspective"));
        m_ownChange = false;
        m_origQuad = m_quad;
    } else {
        m_edit.cancel();
    }
    m_corner = -1;
    requestRepaint();
}

void PerspectiveTool::cancel()
{
    if (m_dragging) {
        m_dragging = false;
        m_edit.cancel();
        m_quad = m_origQuad;
    }
    m_corner = -1;
    requestRepaint();
}

void PerspectiveTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (m_quad.size() != 4)
        return;
    const ThemeColors &c = Theme::colors();
    const QTransform s2v = view.stageToView();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPolygonF v = s2v.map(m_quad);
    QPen outline(c.accent, 1.2);
    outline.setCosmetic(true);
    p.setPen(outline);
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(v);
    // Perspective grid inside the cage.
    QTransform unitToCage;
    QPolygonF unit;
    unit << QPointF(0, 0) << QPointF(1, 0) << QPointF(1, 1) << QPointF(0, 1);
    if (QTransform::quadToQuad(unit, v, unitToCage)) {
        QColor faint = c.accent;
        faint.setAlpha(90);
        p.setPen(QPen(faint, 1.0, Qt::DashLine));
        for (int i = 1; i < 3; ++i) {
            const double t = i / 3.0;
            p.drawLine(unitToCage.map(QPointF(t, 0)), unitToCage.map(QPointF(t, 1)));
            p.drawLine(unitToCage.map(QPointF(0, t)), unitToCage.map(QPointF(1, t)));
        }
    }
    p.setPen(QPen(c.accent, 1.4));
    p.setBrush(c.panel);
    for (int i = 0; i < 4; ++i)
        p.drawEllipse(v[i], 5.0, 5.0);
    p.restore();
}

QWidget *PerspectiveTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Perspective"));
    f->addFullWidthWidget(sel::actionRow(f, { tr("Reset cage") }, {}, [this](int) {
        refreshCage();
    }));
    f->addNote(tr("Drag a corner of the cage to distort the selected art. With nothing selected "
                  "the whole art layer is distorted."));
    f->addStretch();
    return f;
}

} // namespace wp
