#include "tools/drawing/EraserTool.h"

#include "geom/StrokeGeometry.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/PresetBar.h"
#include "widgets/OptionsForm.h"

#include <QLineF>
#include <QPainter>
#include <QPainterPathStroker>
#include <QRadialGradient>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(EraserTool)

namespace {

QPainterPath capsule(const QPointF &a, const QPointF &b, double radius)
{
    QPainterPath path;
    if (QLineF(a, b).length() < 1e-6) {
        path.addEllipse(a, radius, radius);
        return path;
    }
    QPainterPath line(a);
    line.lineTo(b);
    QPainterPathStroker stroker;
    stroker.setWidth(radius * 2);
    stroker.setCapStyle(Qt::RoundCap);
    stroker.setJoinStyle(Qt::RoundJoin);
    path = stroker.createStroke(line);
    path.setFillRule(Qt::WindingFill);
    return path;
}

// True if any resampled centreline point of the stroke lies in `area`.
bool strokeTouches(const VectorStroke &s, const QPainterPath &area)
{
    if (!area.boundingRect().intersects(s.bounds()))
        return false;
    const QVector<StrokePoint> pts = geom::resamplePoints(
        s.points, std::clamp(double(s.width) / 4.0, 0.5, 3.0));
    for (const StrokePoint &p : pts)
        if (area.contains(p.pos))
            return true;
    return false;
}

} // namespace

QVariantMap EraserTool::toVariant() const
{
    QVariantMap m;
    m[QStringLiteral("size")] = m_settings.size;
    m[QStringLiteral("minSizeRatio")] = m_settings.minSizeRatio;
    m[QStringLiteral("pressureSize")] = m_settings.pressureSize;
    m[QStringLiteral("allArtLayers")] = m_settings.allArtLayers;
    m[QStringLiteral("hardness")] = m_settings.hardness;
    return m;
}

void EraserTool::fromVariant(const QVariantMap &m)
{
    Settings &s = m_settings;
    s.size = std::clamp(m.value(QStringLiteral("size"), s.size).toDouble(), 0.5, 500.0);
    s.minSizeRatio
        = std::clamp(m.value(QStringLiteral("minSizeRatio"), s.minSizeRatio).toDouble(), 0.0, 1.0);
    s.pressureSize = m.value(QStringLiteral("pressureSize"), s.pressureSize).toBool();
    s.allArtLayers = m.value(QStringLiteral("allArtLayers"), s.allArtLayers).toBool();
    s.hardness = std::clamp(m.value(QStringLiteral("hardness"), s.hardness).toDouble(), 0.0, 1.0);
}

void EraserTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error, false)) {
        showMessage(error);
        return;
    }
    m_targets.clear();
    if (m_settings.allArtLayers) {
        for (int i = 0; i < kArtLayerCount; ++i)
            m_targets.push_back(ArtLayer(i));
    } else {
        m_targets.push_back(m_edit.artLayer());
    }
    m_active = true;
    m_hasLast = false;
    m_changed = false;
    m_dirty = false;
    m_dabCarry = 0;
    m_touchTimer.start();
    processPoint(e.stagePos, m_settings.pressureSize ? e.pressure : 1.0f);
}

void EraserTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    processPoint(e.stagePos, m_settings.pressureSize ? e.pressure : 1.0f);
}

void EraserTool::release(const ToolEvent &)
{
    if (!m_active)
        return;
    m_active = false;
    if (m_changed)
        m_edit.commit(tr("Erase"));
    else
        m_edit.cancel();
    m_hasLast = false;
    requestRepaint();
}

void EraserTool::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_edit.cancel();
    m_hasLast = false;
    requestRepaint();
}

void EraserTool::processPoint(const QPointF &stagePos, float pressure)
{
    const double scale = std::max(1e-6, m_edit.stageScale());
    const double p = std::clamp(double(pressure), 0.0, 1.0);
    const double factor
        = m_settings.pressureSize ? m_settings.minSizeRatio + (1.0 - m_settings.minSizeRatio) * p
                                  : 1.0;
    const double radius = std::max(0.25, m_settings.size * factor / scale / 2.0);
    const QPointF local = m_edit.toLocal(stagePos);
    const QPointF from = m_hasLast ? m_lastLocal : local;
    const QPainterPath area = capsule(from, local, radius);

    // Bitmap dab positions along the segment.
    QVector<QPointF> dabs;
    const double step = std::max(0.3, radius * 2 * 0.15);
    if (!m_hasLast) {
        dabs.push_back(local);
    } else {
        const QLineF seg(from, local);
        const double len = seg.length();
        double t = step - m_dabCarry;
        while (t <= len) {
            dabs.push_back(seg.pointAt(t / std::max(len, 1e-9)));
            t += step;
        }
        m_dabCarry = len - (t - step);
    }

    bool changed = false;
    for (ArtLayer a : m_targets) {
        ArtContent &art = m_edit.art(a);
        const bool bitmap = m_edit.layer()
            && m_edit.layer()->artMode[size_t(int(a))] == ArtMode::Bitmap;
        if (bitmap) {
            if (!art.bitmap.isNull()) {
                for (const QPointF &d : dabs)
                    eraseBitmap(art, d, radius);
                changed = true;
            }
        } else {
            changed |= eraseVector(art, area);
        }
    }
    m_lastLocal = local;
    m_hasLast = true;
    if (changed) {
        m_changed = true;
        m_dirty = true;
    }
    // Throttled repaint requests while dragging.
    if (m_dirty && m_touchTimer.elapsed() >= 16) {
        m_edit.touch();
        m_dirty = false;
        m_touchTimer.restart();
    }
    if (!m_active)
        return;
    requestRepaint();
}

bool EraserTool::eraseVector(ArtContent &art, const QPainterPath &area)
{
    const PaletteList &palettes = document()->scene().palettes;
    const bool showInvisible = document()->viewOptions().showInvisibleStrokes;
    const QRectF areaBounds = area.boundingRect();
    bool changed = false;

    QVector<VectorStroke> result;
    result.reserve(art.strokes.size());
    for (const VectorStroke &s : std::as_const(art.strokes)) {
        const bool skip = palettes.isProtected(s.color)
            || (s.type == StrokeType::Invisible && !showInvisible);
        if (skip || !strokeTouches(s, area)) {
            result.push_back(s);
            continue;
        }
        changed = true;
        result += geom::clipStroke(s, area, false);
    }
    if (changed)
        art.strokes = result;

    QVector<FillRegion> fills;
    fills.reserve(art.fills.size());
    bool fillsChanged = false;
    for (const FillRegion &f : std::as_const(art.fills)) {
        if (palettes.isProtected(f.color) || !f.path.boundingRect().intersects(areaBounds)
            || !f.path.intersects(area)) {
            fills.push_back(f);
            continue;
        }
        FillRegion nf = f;
        nf.path = f.path.subtracted(area);
        fillsChanged = true;
        const QRectF b = nf.path.boundingRect();
        if (nf.path.isEmpty() || (b.width() < 0.05 && b.height() < 0.05))
            continue; // Fully erased
        fills.push_back(nf);
    }
    if (fillsChanged) {
        art.fills = fills;
        changed = true;
    }
    return changed;
}

void EraserTool::eraseBitmap(ArtContent &art, const QPointF &localCentre, double localRadius)
{
    BitmapCanvas &bm = art.bitmap;
    if (bm.isNull())
        return;
    const QPointF px = bm.toPixel(localCentre);
    const double pr = std::max(0.5, localRadius / bm.scale);
    QPainter p(&bm.image);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    QRadialGradient g(px, pr);
    const QColor solid(0, 0, 0, 255);
    QColor edge = solid;
    edge.setAlpha(0);
    g.setColorAt(0.0, solid);
    g.setColorAt(std::clamp(m_settings.hardness, 0.0, 0.99), solid);
    g.setColorAt(1.0, edge);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawEllipse(px, pr, pr);
}

QWidget *EraserTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const QVector<PresetBar::Preset> builtins = {
        { tr("Small"),
            { { "size", 8.0 }, { "minSizeRatio", 0.3 }, { "pressureSize", true },
                { "hardness", 0.9 } } },
        { tr("Large Soft"),
            { { "size", 60.0 }, { "minSizeRatio", 0.2 }, { "pressureSize", false },
                { "hardness", 0.3 } } },
    };
    auto *bar = new PresetBar(
        id(), [this]() { return toVariant(); }, builtins, f);
    connect(bar, &PresetBar::presetChosen, this, [this](const QVariantMap &m) {
        fromVariant(m);
        QTimer::singleShot(0, this, [this]() { emit optionsChanged(); });
    });
    f->addFullWidthWidget(bar);

    f->addSection(tr("Tip"));
    f->addSlider(
        tr("Size"), 0.5, 300, m_settings.size, 1,
        [this](double v) {
            m_settings.size = v;
            requestRepaint();
        },
        tr(" px"));
    f->addSlider(
        tr("Min size"), 0, 100, m_settings.minSizeRatio * 100, 0,
        [this](double v) { m_settings.minSizeRatio = v / 100.0; }, tr(" %"));
    f->addCheck(tr("Pressure controls size"), m_settings.pressureSize,
        [this](bool v) { m_settings.pressureSize = v; });
    f->addSection(tr("Options"));
    f->addCheck(
        tr("Erase all art layers"), m_settings.allArtLayers,
        [this](bool v) { m_settings.allArtLayers = v; },
        tr("Erase in the Underlay, Colour, Line and Overlay art of the drawing."));
    f->addSection(tr("Bitmap"));
    f->addSlider(
        tr("Hardness"), 0, 100, m_settings.hardness * 100, 0,
        [this](double v) { m_settings.hardness = v / 100.0; }, tr(" %"));
    f->addStretch();
    return f;
}

void EraserTool::saveSettings(QSettings &s) const
{
    const QVariantMap m = toVariant();
    for (auto it = m.begin(); it != m.end(); ++it)
        s.setValue(it.key(), it.value());
}

void EraserTool::loadSettings(QSettings &s)
{
    QVariantMap m;
    for (const QString &k : s.childKeys())
        m[k] = s.value(k);
    fromVariant(m);
}

} // namespace wp
