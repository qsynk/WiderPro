#include "tools/inkpaint/CloseGapTool.h"

#include "canvas/CanvasView.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(CloseGapTool)

namespace {
constexpr double kSnapPx = 12.0;
}

QPointF CloseGapTool::snapStage(const QPointF &stage) const
{
    Document *doc = document();
    if (!doc)
        return stage;
    Layer *l = doc->currentLayer();
    if (!l || !l->isDrawingLayer())
        return stage;
    const Drawing *d = l->drawingAt(doc->currentFrame());
    if (!d)
        return stage;
    const QTransform toStage = l->worldTransform(doc->currentFrame());
    const double scale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    const double radius = kSnapPx / scale; // Stage units

    QPointF bestEnd, bestAny;
    double dEnd = radius, dAny = radius;
    bool foundEnd = false, foundAny = false;
    // Line and Colour art as before, plus the selected sub-layer's own strokes
    // (the gap stroke is written there).
    QVector<const ArtContent *> sources;
    sources << &d->layer(ArtLayer::Line) << &d->layer(ArtLayer::Colour);
    if (const Uid sub = doc->currentSubLayer()) {
        const auto it = d->subArt.find(sub);
        if (it != d->subArt.end())
            sources << &it->second;
    }
    for (const ArtContent *src : std::as_const(sources)) {
        for (const VectorStroke &s : src->strokes) {
            const int n = int(s.points.size());
            for (int i = 0; i < n; ++i) {
                const QPointF sp = toStage.map(s.points[i].pos);
                const double dist = QLineF(sp, stage).length();
                const bool isEnd = (i == 0 || i == n - 1) && !s.closed;
                if (isEnd && dist <= dEnd) {
                    dEnd = dist;
                    bestEnd = sp;
                    foundEnd = true;
                }
                if (dist <= dAny) {
                    dAny = dist;
                    bestAny = sp;
                    foundAny = true;
                }
            }
        }
    }
    if (foundEnd)
        return bestEnd;
    if (foundAny)
        return bestAny;
    return stage;
}

bool CloseGapTool::closeGap(const QPointF &fromStage, const QPointF &toStage)
{
    Document *doc = document();
    if (!doc)
        return false;
    DrawingEdit edit(doc);
    QString error;
    if (!edit.begin(&error, false)) {
        showMessage(error);
        return false;
    }
    if (edit.artMode() == ArtMode::Bitmap) {
        edit.cancel();
        showMessage(tr("Close Gap works on vector art layers."));
        return false;
    }
    const QPointF a = edit.toLocal(fromStage), b = edit.toLocal(toStage);
    if (QLineF(a, b).length() < 0.5) {
        edit.cancel();
        showMessage(tr("Drag a line across the gap."));
        return false;
    }
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Invisible;
    s.color = doc->currentColor();
    s.width = 0;
    s.minWidth = 0;
    s.smooth = false;
    StrokePoint p1, p2;
    p1.pos = a;
    p2.pos = b;
    s.points = { p1, p2 };
    edit.art().strokes.push_back(s);
    edit.touch();
    edit.commit(tr("Close Gap"));
    return true;
}

void CloseGapTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_active = true;
    m_start = m_end = e.stagePos;
    requestRepaint();
}

void CloseGapTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_end = e.stagePos;
    requestRepaint();
}

void CloseGapTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    const QPointF a = snapStage(m_start), b = snapStage(e.stagePos);
    requestRepaint();
    closeGap(a, b);
}

void CloseGapTool::cancel()
{
    m_active = false;
    requestRepaint();
}

void CloseGapTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active)
        return;
    const QPointF a = view.stageToView().map(snapStage(m_start));
    const QPointF b = view.stageToView().map(snapStage(m_end));
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor c(230, 70, 70);
    p.setPen(QPen(c, 1.5, Qt::DashLine));
    p.drawLine(a, b);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(a, 3.5, 3.5);
    p.drawEllipse(b, 3.5, 3.5);
}

QWidget *CloseGapTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Close Gap"));
    f->addNote(tr("Drag across a gap. Both ends snap to the nearest line ends within 12 pixels "
                  "and an invisible stroke closes the zone. Use View > Show Strokes to see it."));
    f->addStretch();
    return f;
}

} // namespace wp
