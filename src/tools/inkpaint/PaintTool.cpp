#include "tools/inkpaint/PaintTool.h"

#include "canvas/CanvasView.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLineF>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(PaintToolPaint)
WP_REGISTER_TOOL(PaintToolUnpainted)
WP_REGISTER_TOOL(PaintToolRepaint)
WP_REGISTER_TOOL(PaintToolUnpaint)

namespace {
constexpr double kLassoStartPx = 5.0; // Movement before a click becomes a lasso
}

double PaintSettings::gapPixels() const
{
    switch (gapIndex) {
    case 0:
        return 0;
    case 1:
        return 3;
    case 2:
        return 6;
    case 3:
        return 12;
    default:
        return std::max(0.0, customGap);
    }
}

PaintSettings &PaintTool::settings()
{
    static PaintSettings s;
    return s;
}

PaintTool::PaintTool(Mode mode, QObject *parent)
    : Tool(parent)
    , m_mode(mode)
{
}

QString PaintTool::id() const
{
    switch (m_mode) {
    case Mode::Paint:
        return QStringLiteral("paint");
    case Mode::PaintUnpainted:
        return QStringLiteral("paint-unpainted");
    case Mode::Repaint:
        return QStringLiteral("repaint");
    case Mode::Unpaint:
        return QStringLiteral("unpaint");
    }
    return {};
}

QString PaintTool::name() const
{
    switch (m_mode) {
    case Mode::Paint:
        return tr("Paint");
    case Mode::PaintUnpainted:
        return tr("Paint Unpainted");
    case Mode::Repaint:
        return tr("Repaint");
    case Mode::Unpaint:
        return tr("Unpaint");
    }
    return {};
}

int PaintTool::order() const
{
    switch (m_mode) {
    case Mode::Paint:
        return 10;
    case Mode::PaintUnpainted:
        return 20;
    case Mode::Repaint:
        return 30;
    case Mode::Unpaint:
        return 40;
    }
    return 100;
}

QKeySequence PaintTool::defaultShortcut() const
{
    switch (m_mode) {
    case Mode::Paint:
        return QKeySequence(QStringLiteral("Alt+I"));
    case Mode::PaintUnpainted:
        return QKeySequence(QStringLiteral("Alt+Y"));
    case Mode::Repaint:
        return QKeySequence(QStringLiteral("Alt+R"));
    case Mode::Unpaint:
        return QKeySequence(QStringLiteral("Alt+U"));
    }
    return {};
}

QString PaintTool::description() const
{
    switch (m_mode) {
    case Mode::Paint:
        return tr("Click a zone to fill it with the current colour. Drag a lasso to paint "
                  "every closed zone inside it.");
    case Mode::PaintUnpainted:
        return tr("Fills only zones that are not painted yet. Drag to lasso several zones.");
    case Mode::Repaint:
        return tr("Recolours existing fills and strokes without creating new ones.");
    case Mode::Unpaint:
        return tr("Click a fill to remove it. Drag a lasso to remove several.");
    }
    return {};
}

double PaintTool::viewScale() const
{
    return canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
}

paintops::Params PaintTool::params(double stageScale) const
{
    paintops::Params p;
    p.mode = m_mode;
    p.color = document() ? document()->currentColor() : 0;
    // View pixels -> stage units -> drawing units.
    p.gapClose = settings().gapPixels() / viewScale() / std::max(1e-6, stageScale);
    p.tolerance = settings().tolerance;
    return p;
}

bool PaintTool::apply(const Op &op, const QString &text)
{
    Document *doc = document();
    if (!doc)
        return false;
    QString why;
    if (!doc->canEditCurrentLayer(&why)) {
        showMessage(why);
        return false;
    }
    Layer *layer = doc->currentLayer();
    const int frame = doc->currentFrame();
    const Drawing *cur = layer->drawingAt(frame);
    if (!cur) {
        showMessage(tr("There is no drawing in this cell."));
        return false;
    }
    const QTransform world = layer->worldTransform(frame);
    bool invertible = false;
    const QTransform toLocal = world.inverted(&invertible);
    if (!invertible) {
        showMessage(tr("The layer is collapsed to nothing at this frame."));
        return false;
    }
    const double stageScale = std::sqrt(std::abs(world.determinant()));
    const ArtLayer artLayer = doc->currentArtLayer();
    const Uid subLayer = doc->currentSubLayer();
    const SubLayerDef *subDef = layer->subLayer(subLayer);
    if (subDef && (!subDef->visible || subDef->locked)) {
        showMessage(subDef->visible ? tr("The sub-layer \"%1\" is locked.").arg(subDef->name)
                                    : tr("The sub-layer \"%1\" is hidden.").arg(subDef->name));
        return false;
    }
    const ArtMode mode = subDef ? subDef->mode : layer->artMode[size_t(int(artLayer))];

    QStringList names;
    if (settings().allDrawings) {
        for (const QString &n : layer->exposure)
            if (!n.isEmpty() && !names.contains(n) && layer->findDrawing(n))
                names << n;
    }
    if (names.isEmpty())
        names << cur->name;

    QVector<Drawing> changed;
    paintops::Result total;
    QString firstError;
    for (const QString &n : std::as_const(names)) {
        Drawing d = *layer->findDrawing(n);
        const paintops::Result r = op(d, artLayer, mode, toLocal, stageScale);
        total.created += r.created;
        total.recoloured += r.recoloured;
        total.removed += r.removed;
        total.protectedSkipped += r.protectedSkipped;
        if (firstError.isEmpty())
            firstError = r.error;
        if (r.changes() > 0)
            changed.push_back(d);
    }
    if (changed.isEmpty()) {
        showMessage(firstError.isEmpty() ? tr("Nothing to change here.") : firstError);
        return false;
    }
    if (changed.size() > 1)
        doc->beginMacro(text);
    for (const Drawing &d : std::as_const(changed))
        doc->setDrawing(layer->uid, d, text);
    if (changed.size() > 1)
        doc->endMacro();

    QString msg;
    if (total.created)
        msg = tr("Painted %n area(s)", nullptr, total.created);
    else if (total.recoloured)
        msg = tr("Repainted %n area(s)", nullptr, total.recoloured);
    else
        msg = tr("Removed %n area(s)", nullptr, total.removed);
    if (total.protectedSkipped)
        msg += tr(" (%n protected skipped)", nullptr, total.protectedSkipped);
    showMessage(msg, 1500);
    return true;
}

ArtContent &PaintTool::targetArt(Drawing &d, ArtLayer art) const
{
    if (const Uid sub = document()->currentSubLayer())
        return d.subArt[sub];
    return d.layer(art);
}

bool PaintTool::applyAt(const QPointF &stage)
{
    const bool strokeMode = m_mode == Mode::Paint || m_mode == Mode::Repaint;
    return apply(
        [&](Drawing &d, ArtLayer art, ArtMode artMode, const QTransform &toLocal,
            double stageScale) -> paintops::Result {
            const QPointF local = toLocal.map(stage);
            const paintops::Params p = params(stageScale);
            paintops::Result r;
            if (artMode == ArtMode::Bitmap)
                return paintops::bitmapFill(
                    targetArt(d, art), local, p, document()->scene().palettes);
            if (strokeMode) {
                // Clicking straight on a line recolours it.
                const double tol = 1.5 / viewScale() / std::max(1e-6, stageScale);
                bool prot = false;
                if (paintops::recolourStrokeAt(
                        targetArt(d, art), document()->scene().palettes, local, tol, p.color,
                        &prot)) {
                    if (prot) {
                        ++r.protectedSkipped;
                        r.error = tr("The colour of this line is protected.");
                    } else {
                        ++r.recoloured;
                    }
                    return r;
                }
            }
            return paintops::paintPoint(
                d, art, document()->scene().palettes, local, p, document()->currentSubLayer());
        },
        name());
}

bool PaintTool::applyLasso(const QVector<QPointF> &stagePoints)
{
    return apply(
        [&](Drawing &d, ArtLayer art, ArtMode artMode, const QTransform &toLocal,
            double stageScale) -> paintops::Result {
            QPolygonF lasso;
            for (const QPointF &p : stagePoints)
                lasso << toLocal.map(p);
            const paintops::Params p = params(stageScale);
            if (artMode == ArtMode::Bitmap) {
                // Flood-fill from a grid of seeds across the lasso.
                paintops::Result total;
                const QRectF box = lasso.boundingRect();
                const double step = std::max(std::max(box.width(), box.height()) / 16.0, 2.0);
                QPainterPath lp;
                lp.addPolygon(lasso);
                lp.closeSubpath();
                for (double y = box.top() + step / 2; y < box.bottom(); y += step)
                    for (double x = box.left() + step / 2; x < box.right(); x += step) {
                        if (!lp.contains(QPointF(x, y)))
                            continue;
                        const paintops::Result r = paintops::bitmapFill(
                            targetArt(d, art), QPointF(x, y), p, document()->scene().palettes);
                        total.created += r.created;
                        total.recoloured += r.recoloured;
                        total.removed += r.removed;
                        if (total.error.isEmpty())
                            total.error = r.error;
                    }
                return total;
            }
            return paintops::paintLasso(
                d, art, document()->scene().palettes, lasso, p, 4000, document()->currentSubLayer());
        },
        name());
}

void PaintTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_active = true;
    m_pressView = m_lastView = e.viewPos;
    m_pressStage = e.stagePos;
    m_dragLength = 0;
    m_lasso = { e.stagePos };
}

void PaintTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_dragLength += QLineF(m_lastView, e.viewPos).length();
    m_lastView = e.viewPos;
    if (QLineF(m_pressView, e.viewPos).length() < kLassoStartPx && m_lasso.size() <= 1)
        return;
    if (m_lasso.isEmpty() || QLineF(m_lasso.last(), e.stagePos).length() * viewScale() >= 2.0)
        m_lasso.push_back(e.stagePos);
    requestRepaint();
}

void PaintTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    const bool isLasso = m_lasso.size() > 2 && m_dragLength >= kLassoStartPx;
    QVector<QPointF> lasso = m_lasso;
    m_lasso.clear();
    requestRepaint();
    if (isLasso) {
        if (lasso.last() != e.stagePos)
            lasso.push_back(e.stagePos);
        applyLasso(lasso);
    } else {
        applyAt(m_pressStage);
    }
}

void PaintTool::cancel()
{
    if (m_active) {
        m_active = false;
        m_lasso.clear();
        requestRepaint();
    }
}

void PaintTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || m_lasso.size() < 2)
        return;
    QPolygonF poly;
    for (const QPointF &s : m_lasso)
        poly << view.stageToView().map(s);
    const QColor c = document() ? document()->scene().palettes.colorOf(document()->currentColor())
                                : QColor(Qt::white);
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor fill = c;
    fill.setAlpha(40);
    p.setBrush(fill);
    p.setPen(QPen(QColor(0, 0, 0, 160), 1.0, Qt::DashLine));
    p.drawPolygon(poly);
    QPen white(QColor(255, 255, 255, 200), 1.0, Qt::DashLine);
    white.setDashOffset(4);
    p.setPen(white);
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(poly);
}

QWidget *PaintTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    PaintSettings &s = settings();
    // The four paint modes are separate tools; this combo switches between them.
    static const char *const ids[] = { "paint", "paint-unpainted", "repaint", "unpaint" };
    h->addWidget(makeBarCombo(tr("Mode"),
        { tr("Paint"), tr("Paint unpainted"), tr("Repaint"), tr("Unpaint") }, int(m_mode),
        [this](int i) {
            if (toolManager() && i >= 0 && i < 4)
                toolManager()->setCurrentTool(QString::fromLatin1(ids[i]));
        },
        nullptr, w));
    h->addWidget(makeBarSeparator(w));
    auto *custom = new BarSlider(tr("Gap"), 1, 60, s.customGap, 0, tr(" px"), 1.0, w);
    custom->setEnabled(s.gapIndex == 4);
    connect(custom, &BarSlider::valueChanged, this, [](double v) { settings().customGap = v; });
    h->addWidget(makeBarCombo(tr("Close gap"),
        { tr("None"), tr("Small"), tr("Medium"), tr("Large"), tr("Custom") }, s.gapIndex,
        [custom](int i) {
            settings().gapIndex = i;
            custom->setEnabled(i == 4);
        },
        nullptr, w));
    h->addWidget(custom);
    h->addWidget(bar::toggle(w, QStringLiteral("linepaint/all-drawings"),
        tr("Apply to all exposed drawings"), s.allDrawings,
        [](bool v) { settings().allDrawings = v; }));
    return w;
}

QWidget *PaintTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    PaintSettings &s = settings();
    f->addSection(tr("Close Gap"));
    f->addCombo(tr("Gap size"),
        { tr("None"), tr("Small (3)"), tr("Medium (6)"), tr("Large (12)"), tr("Custom") },
        s.gapIndex, [f](int i) {
            settings().gapIndex = i;
            if (auto *sl = f->findChild<SliderSpin *>(QString(), Qt::FindDirectChildrenOnly))
                sl->setEnabled(i == 4);
        });
    SliderSpin *custom = f->addSlider(
        tr("Custom"), 1, 60, s.customGap, 0, [&s](double v) { s.customGap = v; }, tr(" px"));
    custom->setEnabled(s.gapIndex == 4);
    f->addSection(tr("Options"));
    f->addCheck(
        tr("Apply to all exposed drawings"), s.allDrawings, [&s](bool v) { s.allDrawings = v; },
        tr("Paint the same point in every drawing of the layer."));
    auto *prot = f->addCheck(tr("Respect protected colours"), true, [](bool) { });
    prot->setChecked(true);
    prot->setEnabled(false);
    f->addSlider(
        tr("Bitmap tolerance"), 0, 255, s.tolerance, 0, [&s](double v) { s.tolerance = int(v); });
    f->addNote(tr("Drag to lasso several zones at once."));
    f->addStretch();
    return f;
}

void PaintTool::saveSettings(QSettings &s) const
{
    const PaintSettings &p = settings();
    s.setValue("gapIndex", p.gapIndex);
    s.setValue("customGap", p.customGap);
    s.setValue("allDrawings", p.allDrawings);
    s.setValue("tolerance", p.tolerance);
}

void PaintTool::loadSettings(QSettings &s)
{
    PaintSettings &p = settings();
    p.gapIndex = std::clamp(s.value("gapIndex", p.gapIndex).toInt(), 0, 4);
    p.customGap = s.value("customGap", p.customGap).toDouble();
    p.allDrawings = s.value("allDrawings", p.allDrawings).toBool();
    p.tolerance = std::clamp(s.value("tolerance", p.tolerance).toInt(), 0, 255);
}

} // namespace wp
