#include "tools/annotate/AnnotateTool.h"

#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolRegistry.h"
#include "tools/annotate/NoteArt.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(AnnotateTool)

ColorId AnnotateTool::noteColour() const
{
    if (m_settings.useCurrentColour && document())
        return document()->currentColor();
    return noteart::ensureColour(document(), noteart::NoteColour::Red);
}

bool AnnotateTool::prepare()
{
    Document *doc = document();
    if (!doc || !doc->canEditCurrentLayer())
        return false;
    Layer *l = doc->currentLayer();
    if (!l || !l->isDrawingLayer())
        return false;
    const Uid sub = noteart::ensureNotesSubLayer(doc, l->uid);
    if (!sub)
        return false;
    if (const SubLayerDef *d = l->subLayer(sub); d && !d->visible)
        doc->modifySubLayer(l->uid, sub, tr("Show Sub-Layer"), [](SubLayerDef &s) { s.visible = true; });
    if (doc->currentSubLayer() != sub) {
        m_previousSub = doc->currentSubLayer();
        doc->setCurrentSubLayer(sub);
    }
    m_notesSub = sub;
    m_notesLayer = l->uid;
    return true;
}

void AnnotateTool::deactivate()
{
    cancel();
    Document *doc = document();
    if (doc && m_notesSub && doc->currentLayerUid() == m_notesLayer
        && doc->currentSubLayer() == m_notesSub)
        doc->setCurrentSubLayer(m_previousSub);
    m_notesSub = 0;
    m_previousSub = 0;
}

bool AnnotateTool::commitItems(const QVector<VectorStroke> &stageStrokes,
    const QVector<FillRegion> &stageFills, const QString &text)
{
    if (!document() || (stageStrokes.isEmpty() && stageFills.isEmpty()))
        return false;
    if (!prepare()) {
        QString why;
        document()->canEditCurrentLayer(&why);
        if (!why.isEmpty())
            showMessage(why);
        return false;
    }
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error)) {
        showMessage(error);
        return false;
    }
    ArtContent &art = m_edit.art();
    const QTransform toLocal = m_edit.stageToLocal();
    for (const VectorStroke &s : stageStrokes) {
        VectorStroke ls = geom::transformedStroke(s, toLocal);
        ls.uid = newUid();
        art.strokes.push_back(ls);
    }
    for (const FillRegion &f : stageFills) {
        FillRegion lf = f;
        lf.path = toLocal.map(f.path);
        lf.uid = newUid();
        art.fills.push_back(lf);
    }
    m_edit.commit(text);
    requestRepaint();
    return true;
}

bool AnnotateTool::addFreehand(const QVector<QPointF> &stage)
{
    if (stage.size() < 2)
        return false;
    QVector<StrokePoint> pts;
    for (const QPointF &p : stage) {
        StrokePoint sp;
        sp.pos = p;
        pts.push_back(sp);
    }
    pts = geom::simplifyPoints(geom::smoothPoints(pts, 0.4, 2), 0.3);
    QVector<QPointF> out;
    for (const StrokePoint &p : pts)
        out.push_back(p.pos);
    return commitItems(
        { noteart::makeStroke(out, noteColour(), m_settings.size, true) }, {}, tr("Note"));
}

bool AnnotateTool::addArrow(const QPointF &a, const QPointF &b)
{
    if (QLineF(a, b).length() < 1.0)
        return false;
    return commitItems(
        noteart::arrowStrokes(a, b, noteColour(), m_settings.size, headSize()), {}, tr("Arrow"));
}

bool AnnotateTool::addArc(const QVector<QPointF> &stage)
{
    if (stage.size() < 2)
        return false;
    QVector<StrokePoint> pts;
    for (const QPointF &p : stage) {
        StrokePoint sp;
        sp.pos = p;
        pts.push_back(sp);
    }
    // A path of action is a clean curve: smooth hard and keep few control points.
    pts = geom::smoothPoints(pts, 0.9, 4);
    pts = geom::simplifyPoints(pts, 1.5);
    if (pts.size() < 2)
        return false;
    QVector<QPointF> path;
    for (const StrokePoint &p : pts)
        path.push_back(p.pos);
    path.first() = stage.first();
    path.last() = stage.last();
    const ColorId c = noteColour();
    QVector<VectorStroke> strokes { noteart::makeStroke(path, c, m_settings.size, true) };
    const VectorStroke head = noteart::arrowHead(path, c, m_settings.size, headSize());
    if (head.isValid())
        strokes.push_back(head);
    return commitItems(strokes, {}, tr("Path of Action"));
}

bool AnnotateTool::addSpacingChart(const QPointF &a, const QPointF &b)
{
    if (QLineF(a, b).length() < 4.0)
        return false;
    return commitItems(noteart::spacingChartStrokes(a, b, m_settings.inbetweens, m_settings.ease,
                           noteColour(), m_settings.size, std::max(12.0, headSize() * 1.4)),
        {}, tr("Spacing Chart"));
}

bool AnnotateTool::addText(const QPointF &stagePos, const QString &text)
{
    if (text.trimmed().isEmpty())
        return false;
    return commitItems(
        {}, { noteart::textFill(stagePos, text, m_settings.textSize, noteColour()) }, tr("Text Note"));
}

QVector<VectorStroke> AnnotateTool::previewStrokes() const
{
    QVector<VectorStroke> out;
    const ColorId col = 0;
    switch (m_settings.mode) {
    case Freehand:
    case Arc:
        if (m_points.size() >= 2) {
            out.push_back(noteart::makeStroke(m_points, col, m_settings.size, false));
            if (m_settings.mode == Arc) {
                const VectorStroke h = noteart::arrowHead(m_points, col, m_settings.size, headSize());
                if (h.isValid())
                    out.push_back(h);
            }
        }
        break;
    case Arrow:
        out = noteart::arrowStrokes(m_start, m_end, col, m_settings.size, headSize());
        break;
    case Spacing:
        out = noteart::spacingChartStrokes(m_start, m_end, m_settings.inbetweens, m_settings.ease,
            col, m_settings.size, std::max(12.0, headSize() * 1.4));
        break;
    default:
        break;
    }
    return out;
}

void AnnotateTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    if (m_settings.mode == Text) {
        QWidget *parent = canvas() ? static_cast<QWidget *>(canvas()) : QApplication::activeWindow();
        bool ok = false;
        const QString text = QInputDialog::getMultiLineText(
            parent, tr("Text Note"), tr("Note:"), QString(), &ok);
        if (ok)
            addText(e.stagePos, text);
        return;
    }
    QString why;
    if (!document()->canEditCurrentLayer(&why)) {
        showMessage(why);
        return;
    }
    m_active = true;
    m_start = m_end = snapToGrid(*document(), e.stagePos);
    m_points = { m_start };
    requestRepaint();
}

void AnnotateTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_end = e.stagePos;
    if (m_settings.mode == Freehand || m_settings.mode == Arc) {
        const double minDist = canvas() ? 1.5 / std::max(1e-6, canvas()->viewScale()) : 1.0;
        if (QLineF(m_points.last(), e.stagePos).length() >= minDist)
            m_points.push_back(e.stagePos);
    } else if (e.modifiers & Qt::ShiftModifier) {
        // Constrain to 15 degree steps.
        const QLineF l(m_start, e.stagePos);
        QLineF c(m_start, e.stagePos);
        c.setAngle(std::round(l.angle() / 15.0) * 15.0);
        m_end = c.p2();
    }
    requestRepaint();
}

void AnnotateTool::release(const ToolEvent &)
{
    if (!m_active)
        return;
    m_active = false;
    switch (m_settings.mode) {
    case Freehand:
        addFreehand(m_points);
        break;
    case Arc:
        addArc(m_points);
        break;
    case Arrow:
        addArrow(m_start, m_end);
        break;
    case Spacing:
        addSpacingChart(m_start, m_end);
        break;
    default:
        break;
    }
    m_points.clear();
    requestRepaint();
}

void AnnotateTool::cancel()
{
    m_active = false;
    m_points.clear();
    requestRepaint();
}

void AnnotateTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active)
        return;
    const QColor c = document() && m_settings.useCurrentColour
        ? document()->scene().palettes.colorOf(document()->currentColor())
        : QColor(0xe8, 0x2f, 0x2f);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.setTransform(view.stageToView(), true);
    for (const VectorStroke &s : previewStrokes())
        p.drawPath(geom::strokeOutline(s));
    p.restore();
}

QWidget *AnnotateTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Note"));
    f->addCombo(tr("Type"),
        { tr("Freehand"), tr("Arrow"), tr("Arc (path of action)"), tr("Spacing chart"),
            tr("Text") },
        m_settings.mode, [this](int i) { m_settings.mode = i; });
    f->addSlider(
        tr("Line width"), 0.5, 20, m_settings.size, 1, [this](double v) { m_settings.size = v; },
        tr(" px"));
    f->addCheck(tr("Use current colour"), m_settings.useCurrentColour,
        [this](bool v) { m_settings.useCurrentColour = v; },
        tr("Draw notes in the current palette colour instead of the red note pen."));
    f->addSection(tr("Spacing chart"));
    f->addSlider(tr("In-betweens"), 0, 12, m_settings.inbetweens, 0,
        [this](double v) { m_settings.inbetweens = int(v); });
    f->addCombo(tr("Ease"), { tr("Linear"), tr("Slow in"), tr("Slow out"), tr("Slow in and out") },
        m_settings.ease, [this](int i) { m_settings.ease = i; });
    f->addSection(tr("Text"));
    f->addSlider(
        tr("Text size"), 8, 120, m_settings.textSize, 0,
        [this](double v) { m_settings.textSize = v; }, tr(" px"));
    f->addNote(tr("Notes live in the Notes sub-layer of the layer and are never exported. Drag "
                  "for arrows and spacing charts; Shift snaps to 15 degrees."));
    f->addStretch();
    return f;
}

QWidget *AnnotateTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    h->addWidget(makeBarCombo(tr("Type"),
        { tr("Freehand"), tr("Arrow"), tr("Arc"), tr("Spacing"), tr("Text") }, m_settings.mode,
        [this](int i) { m_settings.mode = i; }, nullptr, w));
    auto *size = new BarSlider(tr("Width"), 0.5, 20, m_settings.size, 1, tr(" px"), 1.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) { m_settings.size = v; });
    h->addWidget(size);
    h->addWidget(makeBarSeparator(w));
    auto *n = new BarSlider(tr("In-betweens"), 0, 12, m_settings.inbetweens, 0, QString(), 1.0, w);
    connect(n, &BarSlider::valueChanged, this,
        [this](double v) { m_settings.inbetweens = int(v); });
    h->addWidget(n);
    h->addWidget(makeBarCombo(tr("Ease"),
        { tr("Linear"), tr("Slow in"), tr("Slow out"), tr("Both") }, m_settings.ease,
        [this](int i) { m_settings.ease = i; }, nullptr, w));
    return w;
}

void AnnotateTool::saveSettings(QSettings &s) const
{
    s.setValue("mode", m_settings.mode);
    s.setValue("size", m_settings.size);
    s.setValue("useCurrentColour", m_settings.useCurrentColour);
    s.setValue("inbetweens", m_settings.inbetweens);
    s.setValue("ease", m_settings.ease);
    s.setValue("textSize", m_settings.textSize);
}

void AnnotateTool::loadSettings(QSettings &s)
{
    m_settings.mode = std::clamp(s.value("mode", m_settings.mode).toInt(), 0, 4);
    m_settings.size = std::clamp(s.value("size", m_settings.size).toDouble(), 0.5, 20.0);
    m_settings.useCurrentColour = s.value("useCurrentColour", m_settings.useCurrentColour).toBool();
    m_settings.inbetweens = std::clamp(s.value("inbetweens", m_settings.inbetweens).toInt(), 0, 12);
    m_settings.ease = std::clamp(s.value("ease", m_settings.ease).toInt(), 0, 3);
    m_settings.textSize = std::clamp(s.value("textSize", m_settings.textSize).toDouble(), 8.0, 120.0);
}

} // namespace wp
