#include "tools/BrushTool.h"

#include "app/Preferences.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "guides/GuideMath.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QLineF>
#include <QPainter>
#include <QRadialGradient>
#include <QToolButton>

#include <cmath>

namespace wp {

WP_REGISTER_TOOL(BrushTool)

void BrushTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    // The pen's eraser end erases.
    if (e.isEraserTip && toolManager() && toolManager()->tool(QStringLiteral("eraser"))) {
        toolManager()->setCurrentTool(QStringLiteral("eraser"));
        toolManager()->currentTool()->press(e);
        return;
    }
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error)) {
        showMessage(error);
        return;
    }
    m_bitmap = m_edit.artMode() == ArtMode::Bitmap;
    m_active = true;
    m_stagePoints.clear();
    m_strokeStartStage = snapToGrid(*document(), e.stagePos);

    StrokePoint first;
    first.pos = m_strokeStartStage;
    first.pressure = m_settings.pressureSize ? e.pressure : 1.0f;
    first.tiltX = e.tiltX;
    first.tiltY = e.tiltY;
    m_stabilizer.setMode(Stabilizer::Mode(m_settings.stabilizerMode));
    m_stabilizer.setAmount(m_settings.stabilizerAmount);
    m_stabilizer.begin(first, canvas() ? 1.0 / canvas()->viewScale() : 1.0);
    m_dabDistance = 0;
    m_lastDabLocal = m_edit.toLocal(first.pos);
    addPoints({ first });
}

void BrushTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    StrokePoint p;
    p.pos = e.stagePos;
    if (document()->viewOptions().alignWithGuides)
        p.pos = guides::constrain(document()->scene().guides, m_strokeStartStage, p.pos);
    p.pressure = m_settings.pressureSize ? e.pressure : 1.0f;
    p.tiltX = e.tiltX;
    p.tiltY = e.tiltY;
    addPoints(m_stabilizer.add(p));
}

void BrushTool::release(const ToolEvent &)
{
    if (!m_active)
        return;
    addPoints(m_stabilizer.finish());
    m_active = false;
    if (m_bitmap) {
        m_edit.commit(tr("Paint"));
    } else {
        finishVector();
    }
    m_stagePoints.clear();
    requestRepaint();
}

void BrushTool::cancel()
{
    if (m_active) {
        m_active = false;
        m_edit.cancel();
        m_stagePoints.clear();
        requestRepaint();
    }
}

void BrushTool::addPoints(const QVector<StrokePoint> &pts)
{
    if (pts.isEmpty())
        return;
    for (const StrokePoint &p : pts) {
        m_stagePoints.push_back(p);
        if (m_bitmap) {
            StrokePoint local = p;
            local.pos = m_edit.toLocal(p.pos);
            // Dabs every `spacing` of the brush size along the path.
            const double size = std::max(0.5, m_settings.maxSize / m_edit.stageScale());
            const double step = std::max(0.3, size * m_settings.spacing);
            QLineF seg(m_lastDabLocal, local.pos);
            double remaining = seg.length();
            if (m_stagePoints.size() == 1) {
                paintDab(local);
                continue;
            }
            double t = step - m_dabDistance;
            while (t <= remaining) {
                StrokePoint dab = local;
                dab.pos = seg.pointAt(t / std::max(remaining, 1e-9));
                paintDab(dab);
                t += step;
            }
            m_dabDistance = remaining - (t - step);
            m_lastDabLocal = local.pos;
        }
    }
    if (m_bitmap)
        m_edit.touch();
    requestRepaint();
}

void BrushTool::paintDab(const StrokePoint &local)
{
    ArtContent &art = m_edit.art();
    const double maxSize = m_settings.maxSize / m_edit.stageScale();
    const double pressure = std::clamp(double(local.pressure), 0.0, 1.0);
    const double size = std::max(
        0.5, maxSize * (m_settings.minSizeRatio + (1.0 - m_settings.minSizeRatio) * pressure));
    const double r = size / 2.0;
    art.bitmap.ensureCovers(QRectF(local.pos - QPointF(r + 2, r + 2), QSizeF(size + 4, size + 4)));
    if (art.bitmap.isNull())
        return;

    const ColorId colorId = document()->currentColor();
    QColor c = document()->scene().palettes.colorOf(colorId);
    double alpha = m_settings.opacity * (m_settings.pressureOpacity ? pressure : 1.0);
    c.setAlphaF(float(std::clamp(c.alphaF() * alpha, 0.0, 1.0)));

    QPainter p(&art.bitmap.image);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF px = art.bitmap.toPixel(local.pos);
    const double pr = r / art.bitmap.scale;
    QRadialGradient g(px, std::max(0.5, pr));
    QColor edge = c;
    edge.setAlpha(0);
    g.setColorAt(0.0, c);
    g.setColorAt(std::clamp(m_settings.hardness, 0.0, 0.99), c);
    g.setColorAt(1.0, edge);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(px, pr, pr);
}

VectorStroke BrushTool::makeStroke(const QVector<StrokePoint> &localPoints) const
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Brush;
    s.color = document()->currentColor();
    const double scale = m_edit.isActive() ? m_edit.stageScale() : 1.0;
    s.width = float(m_settings.maxSize / scale);
    s.minWidth = float(m_settings.pressureSize ? s.width * m_settings.minSizeRatio : s.width);
    s.opacity = float(m_settings.opacity);
    s.points = localPoints;
    return s;
}

void BrushTool::finishVector()
{
    if (m_stagePoints.isEmpty()) {
        m_edit.cancel();
        return;
    }
    QVector<StrokePoint> local;
    local.reserve(m_stagePoints.size());
    for (const StrokePoint &p : m_stagePoints) {
        StrokePoint q = p;
        q.pos = m_edit.toLocal(p.pos);
        local.push_back(q);
    }
    local = geom::smoothPoints(local, m_settings.smoothing, 2);
    local = geom::simplifyPoints(local, 0.15 / std::max(0.05, m_edit.stageScale()));

    QVector<VectorStroke> strokes { makeStroke(local) };
    // Symmetry guides: mirrored copies (mirror in stage space).
    for (const QTransform &m : guides::symmetryTransforms(document()->scene().guides)) {
        const QTransform localMirror = m_edit.localToStage() * m * m_edit.stageToLocal();
        VectorStroke copy = geom::transformedStroke(strokes.first(), localMirror);
        copy.uid = newUid();
        strokes.push_back(copy);
    }
    ArtContent &art = m_edit.art();
    if (m_settings.drawBehind)
        art.strokes = strokes + art.strokes;
    else
        art.strokes += strokes;
    m_edit.commit(tr("Brush Stroke"));
}

void BrushTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || m_bitmap || m_stagePoints.isEmpty())
        return;
    // Live preview: build the stroke in stage space and draw it through the view.
    VectorStroke s;
    s.type = StrokeType::Brush;
    s.width = float(m_settings.maxSize);
    s.minWidth = float(m_settings.pressureSize ? m_settings.maxSize * m_settings.minSizeRatio
                                               : m_settings.maxSize);
    s.points = m_stagePoints;
    QColor c = document()->scene().palettes.colorOf(document()->currentColor());
    c.setAlphaF(float(c.alphaF() * m_settings.opacity));
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.setTransform(view.stageToView(), true);
    p.drawPath(geom::strokeOutline(s));
    for (const QTransform &m : guides::symmetryTransforms(document()->scene().guides))
        p.drawPath(m.map(geom::strokeOutline(s)));
}

QWidget *BrushTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    f->addSection(tr("Tip"));
    f->addSlider(
        tr("Size"), 0.5, 300, m_settings.maxSize, 1,
        [this](double v) {
            m_settings.maxSize = v;
            requestRepaint();
        },
        tr(" px"));
    f->addSlider(
        tr("Min size"), 0, 100, m_settings.minSizeRatio * 100, 0,
        [this](double v) { m_settings.minSizeRatio = v / 100.0; }, tr(" %"));
    f->addSlider(
        tr("Opacity"), 1, 100, m_settings.opacity * 100, 0,
        [this](double v) { m_settings.opacity = v / 100.0; }, tr(" %"));
    f->addCheck(tr("Pressure controls size"), m_settings.pressureSize,
        [this](bool v) { m_settings.pressureSize = v; });
    f->addSection(tr("Bitmap"));
    f->addSlider(
        tr("Hardness"), 0, 100, m_settings.hardness * 100, 0,
        [this](double v) { m_settings.hardness = v / 100.0; }, tr(" %"));
    f->addSlider(
        tr("Spacing"), 2, 100, m_settings.spacing * 100, 0,
        [this](double v) { m_settings.spacing = v / 100.0; }, tr(" %"));
    f->addCheck(tr("Pressure controls opacity"), m_settings.pressureOpacity,
        [this](bool v) { m_settings.pressureOpacity = v; });
    f->addSection(tr("Smoothing"));
    f->addCombo(tr("Stabilizer"), { tr("Off"), tr("Average"), tr("Pull String") },
        m_settings.stabilizerMode, [this](int i) { m_settings.stabilizerMode = i; });
    f->addSlider(
        tr("Strength"), 0, 100, m_settings.stabilizerAmount * 100, 0,
        [this](double v) { m_settings.stabilizerAmount = v / 100.0; }, tr(" %"));
    f->addSlider(
        tr("Smooth stroke"), 0, 100, m_settings.smoothing * 100, 0,
        [this](double v) { m_settings.smoothing = v / 100.0; }, tr(" %"));
    f->addSection(tr("Options"));
    f->addCheck(
        tr("Draw behind"), m_settings.drawBehind, [this](bool v) { m_settings.drawBehind = v; },
        tr("New strokes go under the existing art of the layer."));
    f->addStretch();
    return f;
}

QWidget *BrushTool::createOptionsBar(QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);

    auto *size = new BarSlider(tr("Size"), 0.5, 300, m_settings.maxSize, 1, tr(" px"), 2.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) {
        m_settings.maxSize = v;
        requestRepaint();
    });
    h->addWidget(size);

    auto *opacity = new BarSlider(tr("Opacity"), 1, 100, m_settings.opacity * 100, 0, tr(" %"),
        1.0, w);
    connect(opacity, &BarSlider::valueChanged, this,
        [this](double v) { m_settings.opacity = v / 100.0; });
    h->addWidget(opacity);

    auto *pressure = makeBarButton(QStringLiteral("shell/pressure"),
        tr("Pen pressure controls size"), true, w);
    pressure->setChecked(m_settings.pressureSize);
    connect(pressure, &QToolButton::toggled, this,
        [this](bool on) { m_settings.pressureSize = on; });
    h->addWidget(pressure);

    h->addWidget(makeBarSeparator(w));

    auto *strength = new BarSlider(tr("Strength"), 0, 100, m_settings.stabilizerAmount * 100, 0,
        tr(" %"), 1.0, w);
    strength->setEnabled(m_settings.stabilizerMode != 0);
    connect(strength, &BarSlider::valueChanged, this,
        [this](double v) { m_settings.stabilizerAmount = v / 100.0; });
    QWidget *mode = makeBarCombo(tr("Stabilizer"), { tr("Off"), tr("Average"), tr("Pull String") },
        m_settings.stabilizerMode,
        [this, strength](int i) {
            m_settings.stabilizerMode = i;
            strength->setEnabled(i != 0);
        },
        nullptr, w);
    h->addWidget(mode);
    h->addWidget(strength);
    return w;
}

void BrushTool::saveSettings(QSettings &s) const
{
    s.setValue("maxSize", m_settings.maxSize);
    s.setValue("minSizeRatio", m_settings.minSizeRatio);
    s.setValue("pressureSize", m_settings.pressureSize);
    s.setValue("pressureOpacity", m_settings.pressureOpacity);
    s.setValue("opacity", m_settings.opacity);
    s.setValue("hardness", m_settings.hardness);
    s.setValue("spacing", m_settings.spacing);
    s.setValue("smoothing", m_settings.smoothing);
    s.setValue("stabilizerMode", m_settings.stabilizerMode);
    s.setValue("stabilizerAmount", m_settings.stabilizerAmount);
    s.setValue("drawBehind", m_settings.drawBehind);
}

void BrushTool::loadSettings(QSettings &s)
{
    m_settings.maxSize = s.value("maxSize", m_settings.maxSize).toDouble();
    m_settings.minSizeRatio = s.value("minSizeRatio", m_settings.minSizeRatio).toDouble();
    m_settings.pressureSize = s.value("pressureSize", m_settings.pressureSize).toBool();
    m_settings.pressureOpacity = s.value("pressureOpacity", m_settings.pressureOpacity).toBool();
    m_settings.opacity = s.value("opacity", m_settings.opacity).toDouble();
    m_settings.hardness = s.value("hardness", m_settings.hardness).toDouble();
    m_settings.spacing = s.value("spacing", m_settings.spacing).toDouble();
    m_settings.smoothing = s.value("smoothing", m_settings.smoothing).toDouble();
    m_settings.stabilizerMode = s.value("stabilizerMode", m_settings.stabilizerMode).toInt();
    m_settings.stabilizerAmount
        = s.value("stabilizerAmount", m_settings.stabilizerAmount).toDouble();
    m_settings.drawBehind = s.value("drawBehind", m_settings.drawBehind).toBool();
}

} // namespace wp
