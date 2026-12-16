#include "tools/drawing/EraserTool.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/PresetBar.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QLineF>
#include <QPen>
#include <QPolygonF>
#include <QToolButton>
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

} // namespace

QVariantMap EraserTool::toVariant() const
{
    QVariantMap m;
    m[QStringLiteral("size")] = m_settings.size;
    m[QStringLiteral("minSizeRatio")] = m_settings.minSizeRatio;
    m[QStringLiteral("pressureSize")] = m_settings.pressureSize;
    m[QStringLiteral("allArtLayers")] = m_settings.allArtLayers;
    m[QStringLiteral("hardness")] = m_settings.hardness;
    m[QStringLiteral("eraseOnly")] = m_settings.eraseOnly;
    m[QStringLiteral("eraseMode")] = m_settings.eraseMode;
    m[QStringLiteral("tolerance")] = m_settings.tolerance;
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
    s.eraseOnly = std::clamp(m.value(QStringLiteral("eraseOnly"), s.eraseOnly).toInt(), 0, 3);
    s.eraseMode = std::clamp(m.value(QStringLiteral("eraseMode"), s.eraseMode).toInt(), 0, 2);
    s.tolerance = std::clamp(m.value(QStringLiteral("tolerance"), s.tolerance).toInt(), 0, 255);
}

eraseops::Filter EraserTool::currentFilter() const
{
    eraseops::Filter f;
    f.only = m_settings.eraseOnly;
    f.tolerance = m_settings.tolerance;
    if (document()) {
        f.color = document()->currentColor();
        f.colour = document()->scene().palettes.colorOf(f.color);
    }
    return f;
}

void EraserTool::beginTargets()
{
    m_targets.clear();
    if (m_settings.allArtLayers) {
        for (int i = 0; i < kArtLayerCount; ++i)
            m_targets.push_back(ArtLayer(i));
    } else {
        m_targets.push_back(m_edit.artLayer());
    }
}

bool EraserTool::targetIsBitmap(ArtLayer a) const
{
    if (onSubLayer())
        return m_edit.artMode() == ArtMode::Bitmap;
    return m_edit.layer() && m_edit.layer()->artMode[size_t(int(a))] == ArtMode::Bitmap;
}

bool EraserTool::eraseSegmentAt(const QPointF &stagePos)
{
    if (!document())
        return false;
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error, false)) {
        showMessage(error);
        return false;
    }
    const double viewScale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    const double tol = 6.0 / viewScale / std::max(1e-6, m_edit.stageScale());
    const QPointF local = m_edit.toLocal(stagePos);
    const PaletteList &palettes = document()->scene().palettes;
    const bool showInvisible = document()->viewOptions().showInvisibleStrokes;
    const eraseops::Filter filter = currentFilter();
    beginTargets();
    bool changed = false;
    if (m_edit.artMode() == ArtMode::Bitmap && !m_settings.allArtLayers) {
        m_edit.cancel();
        showMessage(tr("Segment erase works on vector art."));
        return false;
    }
    for (ArtLayer a : std::as_const(m_targets)) {
        if (targetIsBitmap(a))
            continue;
        ArtContent &art = targetArt(a);
        if (eraseops::eraseSegment(art, local, tol, filter, palettes, showInvisible)) {
            changed = true;
            break; // One segment per click
        }
    }
    if (changed)
        m_edit.commit(tr("Erase Segment"));
    else
        m_edit.cancel();
    requestRepaint();
    return changed;
}

bool EraserTool::eraseLasso(const QVector<QPointF> &stagePoints)
{
    if (!document() || stagePoints.size() < 3)
        return false;
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error, false)) {
        showMessage(error);
        return false;
    }
    QPolygonF poly;
    for (const QPointF &p : stagePoints)
        poly << m_edit.toLocal(p);
    QPainterPath area;
    area.addPolygon(poly);
    area.closeSubpath();
    const PaletteList &palettes = document()->scene().palettes;
    const bool showInvisible = document()->viewOptions().showInvisibleStrokes;
    const eraseops::Filter filter = currentFilter();
    beginTargets();
    bool changed = false;
    for (ArtLayer a : std::as_const(m_targets)) {
        ArtContent &art = targetArt(a);
        const bool bitmap = targetIsBitmap(a);
        if (bitmap)
            changed |= eraseops::eraseBitmapArea(art.bitmap, area, filter);
        else
            changed |= eraseops::eraseVectorArea(art, area, filter, palettes, showInvisible);
    }
    if (changed)
        m_edit.commit(tr("Erase"));
    else
        m_edit.cancel();
    requestRepaint();
    return changed;
}

void EraserTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (m_lasso.size() < 2)
        return;
    QPolygonF poly;
    for (const QPointF &pt : std::as_const(m_lasso))
        poly << view.stageToView().map(pt);
    QPen pen(Theme::colors().accent, 1.5, Qt::DashLine);
    pen.setCosmetic(true);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(pen);
    QColor fill = Theme::colors().accent;
    fill.setAlpha(30);
    p.setBrush(fill);
    p.drawPolygon(poly);
    p.restore();
}

void EraserTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    if (m_settings.eraseMode == Segment) {
        eraseSegmentAt(e.stagePos);
        return;
    }
    if (m_settings.eraseMode == Lasso) {
        m_lasso = { e.stagePos };
        m_active = true;
        requestRepaint();
        return;
    }
    m_edit.setDocument(document());
    QString error;
    if (!m_edit.begin(&error, false)) {
        showMessage(error);
        return;
    }
    beginTargets();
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
    if (m_settings.eraseMode == Lasso) {
        m_lasso.push_back(e.stagePos);
        requestRepaint();
        return;
    }
    processPoint(e.stagePos, m_settings.pressureSize ? e.pressure : 1.0f);
}

void EraserTool::release(const ToolEvent &)
{
    if (!m_active)
        return;
    m_active = false;
    if (m_settings.eraseMode == Lasso) {
        const QVector<QPointF> pts = m_lasso;
        m_lasso.clear();
        eraseLasso(pts);
        requestRepaint();
        return;
    }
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
    m_lasso.clear();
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
        ArtContent &art = targetArt(a);
        const bool bitmap = targetIsBitmap(a);
        if (bitmap) {
            const eraseops::Filter filter = currentFilter();
            for (const QPointF &d : dabs)
                changed |= eraseops::eraseBitmapDab(
                    art.bitmap, d, radius, m_settings.hardness, filter);
        } else {
            changed |= eraseops::eraseVectorArea(art, area, currentFilter(),
                document()->scene().palettes, document()->viewOptions().showInvisibleStrokes);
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

void EraserTool::notifyOptions()
{
    if (!m_notifyTimer) {
        m_notifyTimer = new QTimer(this);
        m_notifyTimer->setSingleShot(true);
        m_notifyTimer->setInterval(300);
        connect(m_notifyTimer, &QTimer::timeout, this, &EraserTool::optionsChanged);
    }
    m_notifyTimer->start();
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
            notifyOptions();
            requestRepaint();
        },
        tr(" px"));
    f->addSlider(
        tr("Min size"), 0, 100, m_settings.minSizeRatio * 100, 0,
        [this](double v) { m_settings.minSizeRatio = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addCheck(tr("Pressure controls size"), m_settings.pressureSize,
        [this](bool v) { m_settings.pressureSize = v; notifyOptions(); });
    f->addSection(tr("Selective erase"));
    f->addCombo(tr("Erase only"),
        { tr("All colours"), tr("Current colour"), tr("Lines only"), tr("Areas only") },
        m_settings.eraseOnly, [this](int i) { m_settings.eraseOnly = i; notifyOptions(); });
    f->addCombo(tr("Erase mode"), { tr("Normal"), tr("Lasso"), tr("Segment") },
        m_settings.eraseMode, [this](int i) { m_settings.eraseMode = i; notifyOptions(); });
    f->addSlider(
        tr("Colour tolerance"), 0, 255, m_settings.tolerance, 0,
        [this](double v) { m_settings.tolerance = int(v); notifyOptions(); });
    f->addNote(tr("Current colour: only strokes and fills of the selected colour (bitmap: pixels "
                  "close to it). Segment removes the part of a line between two crossings."));
    f->addSection(tr("Options"));
    f->addCheck(
        tr("Erase all art layers"), m_settings.allArtLayers,
        [this](bool v) { m_settings.allArtLayers = v; notifyOptions(); },
        tr("Erase in the Underlay, Colour, Line and Overlay art of the drawing."));
    f->addSection(tr("Bitmap"));
    f->addSlider(
        tr("Hardness"), 0, 100, m_settings.hardness * 100, 0,
        [this](double v) { m_settings.hardness = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addStretch();
    return f;
}

QWidget *EraserTool::createOptionsBar(QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    auto *size = new BarSlider(tr("Size"), 0.5, 300, m_settings.size, 1, tr(" px"), 2.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) {
        m_settings.size = v;
        notifyOptions();
        requestRepaint();
    });
    h->addWidget(size);
    h->addWidget(makeBarSeparator(w));
    h->addWidget(makeBarCombo(
        tr("Erase only"),
        { tr("All colours"), tr("Current colour"), tr("Lines only"), tr("Areas only") },
        m_settings.eraseOnly, [this](int i) { m_settings.eraseOnly = i; notifyOptions(); }, nullptr, w));
    h->addWidget(makeBarCombo(
        tr("Mode"), { tr("Normal"), tr("Lasso"), tr("Segment") }, m_settings.eraseMode,
        [this](int i) { m_settings.eraseMode = i; notifyOptions(); }, nullptr, w));
    auto *all = makeBarButton(
        QStringLiteral("linepaint/art-layers"), tr("Erase in all art layers"), true, w);
    all->setChecked(m_settings.allArtLayers);
    connect(all, &QToolButton::toggled, this, [this](bool on) { m_settings.allArtLayers = on; notifyOptions(); });
    h->addWidget(all);
    return w;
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
