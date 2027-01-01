#include "tools/drawing/EraserTool.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/PresetBar.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QLineF>
#include <QMenu>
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

EraserTool::EraserTool()
{
    connect(BrushLibrary::instance(), &BrushLibrary::currentPresetChanged, this,
        [this](const QString &tool, const QString &) {
            if (tool == QLatin1String("eraser")) {
                syncFromPreset();
                emit optionsChanged();
            }
        });
    // Editing the current eraser brush in the brush editor takes effect too.
    connect(BrushLibrary::instance(), &BrushLibrary::presetChanged, this, [this](const QString &id) {
        BrushLibrary *lib = BrushLibrary::instance();
        if (id == lib->currentPresetId(QStringLiteral("eraser"), QString::fromLatin1(brushgroup::Eraser))) {
            syncFromPreset();
            emit optionsChanged();
        }
    });
}

EraserTool::~EraserTool() = default;

void EraserTool::setBrushSize(double size)
{
    m_settings.size = std::clamp(size, 0.5, brushSizeMaximum());
    emit optionsChanged();
    requestRepaint();
}

BrushPreset EraserTool::eraserPreset() const
{
    BrushLibrary *lib = BrushLibrary::instance();
    const BrushPreset *p
        = lib->preset(lib->currentPresetId(QStringLiteral("eraser"), QString::fromLatin1(brushgroup::Eraser)));
    BrushPreset out = p ? *p : BrushPreset::defaultPen();
    out.blend = BrushBlend::Erase;
    out.size = stageSize();
    out.tip.hardness = m_settings.hardness;
    if (!m_settings.pressureSize) {
        out.sizeDynamic = BrushDynamic();
        out.opacityDynamic = BrushDynamic();
    } else {
        // The built-in eraser brushes have no size dynamics of their own: the
        // tool's pressure option and minimum size drive the engine.
        out.sizeDynamic.input = PenInput::Pressure;
        out.sizeDynamic.minimum = std::clamp(m_settings.minSizeRatio, 0.0, 1.0);
    }
    return out;
}

// Choosing an eraser preset takes over its size, as a sub-tool does in other apps.
void EraserTool::syncFromPreset()
{
    BrushLibrary *lib = BrushLibrary::instance();
    if (const BrushPreset *p = lib->preset(lib->currentPresetId(
            QStringLiteral("eraser"), QString::fromLatin1(brushgroup::Eraser))))
    {
        m_settings.size = std::clamp(p->size, 0.5, 500.0);
        m_settings.hardness = std::clamp(p->tip.hardness, 0.0, 1.0);
    }
}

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
    m[QStringLiteral("screenSize")] = m_settings.screenSize;
    m[QStringLiteral("tolerance")] = m_settings.tolerance;
    m[QStringLiteral("applyTo")] = m_settings.applyTo;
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
    s.eraseMode = std::clamp(m.value(QStringLiteral("eraseMode"), s.eraseMode).toInt(), 0, 3);
    s.screenSize = m.value(QStringLiteral("screenSize"), s.screenSize).toBool();
    s.tolerance = std::clamp(m.value(QStringLiteral("tolerance"), s.tolerance).toInt(), 0, 255);
    s.applyTo = std::clamp(m.value(QStringLiteral("applyTo"), s.applyTo).toInt(), 0, 3);
}

double EraserTool::stageSize() const
{
    if (!m_settings.screenSize || !canvas())
        return m_settings.size;
    return m_settings.size / std::max(1e-6, canvas()->viewScale());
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

namespace {
// Calls fn(art, mode) for what an erase over another drawing of the range
// reaches: the sub-layer's own art when one is selected and "all art layers"
// is off, else the anchored art layer or all four.
template <class Fn>
void forEachRangeTarget(Drawing &d, const fillops::TargetInfo &t, bool allArt, Fn fn)
{
    if (t.subLayer && !allArt) {
        fn(d.subArt[t.subLayer], t.mode);
        return;
    }
    for (int a = 0; a < kArtLayerCount; ++a) {
        if (!allArt && ArtLayer(a) != t.art)
            continue;
        fn(d.art[size_t(a)], t.artModes[size_t(a)]);
    }
}
} // namespace

void EraserTool::beginTargets()
{
    m_targets.clear();
    if (m_settings.allArtLayers && !m_edit.isMaskEdit()) {
        for (int i = 0; i < kArtLayerCount; ++i)
            m_targets.push_back(ArtLayer(i));
    } else {
        m_targets.push_back(m_edit.artLayer());
    }
}

bool EraserTool::targetIsBitmap(ArtLayer a) const
{
    if (onSubLayer() || m_edit.isMaskEdit())
        return m_edit.artMode() == ArtMode::Bitmap;
    return m_edit.layer() && m_edit.layer()->artMode[size_t(int(a))] == ArtMode::Bitmap;
}

void EraserTool::commitEdit(const QString &text, const RangeErase &erase)
{
    Document *doc = document();
    const fillops::ApplyTo to = fillops::ApplyTo(std::clamp(m_settings.applyTo, 0, 2));
    if (!doc || to == fillops::ApplyTo::Current || m_edit.isMaskEdit()) {
        m_edit.commit(text);
        return;
    }
    const Drawing *curDrawing = doc->currentDrawing();
    const QString curName = curDrawing ? curDrawing->name : QString();
    const Uid curLayer = doc->currentLayerUid();
    QVector<fillops::TargetInfo> others;
    for (const fillops::TargetInfo &t : fillops::rangeTargets(*doc, to, false))
        if (!(t.layer == curLayer && t.name == curName))
            others.push_back(t);
    if (others.isEmpty()) {
        m_edit.commit(text);
        return;
    }
    // Everything on copies first, then the current drawing and the others in one step.
    auto job = fillops::prepareFill(*doc, others, fillops::Refer::Editing, text);
    const fillops::FillOutcome outcome = fillops::runPrepared(*job,
        [erase](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            paintops::Result r;
            if (erase(d, t, c))
                r.removed = 1;
            return r;
        });
    doc->beginMacro(text);
    m_edit.commit(text);
    job->editSerial = doc->editSerial();
    QString why;
    fillops::commitFill(*doc, *job, outcome, &why);
    doc->endMacro();
}

bool EraserTool::acrossLayers() const
{
    return document() && !document()->editingMask()
        && m_settings.applyTo == int(fillops::ApplyTo::VisibleLayers);
}

// Work on snapshots, including when the selected cell is empty or the eraser
// never hits it. The range commit applies selection, alpha lock and one undo.
bool EraserTool::eraseAcrossLayers(int mode, const QVector<ToolEvent> &events)
{
    if (events.isEmpty())
        return false;
    QString why;
    const auto targets = fillops::rangeTargets(*document(), fillops::ApplyTo::VisibleLayers, false, &why);
    if (targets.isEmpty()) {
        showMessage(why);
        return false;
    }
    const auto filter = currentFilter();
    const auto preset = eraserPreset();
    const bool invisible = document()->viewOptions().showInvisibleStrokes;
    const double tolerance = 6.0 / (canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0);
    QPainterPath lasso;
    if (mode == Lasso) {
        QPolygonF poly;
        for (const auto &e : events)
            poly << e.stagePos;
        lasso.addPolygon(poly);
        lasso.closeSubpath();
    }
    return fillops::runFillSync(*document(), targets, fillops::Refer::Editing,
        tr("Erase Across Layers"), [&](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            paintops::Result result;
            const double scale = std::max(1e-6, t.stageScale);
            forEachRangeTarget(d, t, m_settings.allArtLayers, [&](ArtContent &art, ArtMode artMode) {
                const bool bitmap = artMode == ArtMode::Bitmap;
                if (art.isEmpty() || (bitmap && (t.lockAlpha || art.bitmap.isNull())))
                    return;
                if (mode == Segment) {
                    if (!bitmap && !result.removed)
                        result.removed = eraseops::eraseSegment(art, t.toLocal.map(events.first().stagePos),
                            tolerance / scale, filter, c.palettes, invisible);
                    return;
                }
                if (mode == Lasso) {
                    const QPainterPath area = t.toLocal.map(lasso);
                    result.removed += bitmap ? eraseops::eraseBitmapArea(art.bitmap, area, filter)
                        : eraseops::eraseVectorArea(art, area, filter, c.palettes, invisible);
                    return;
                }
                if (bitmap && filter.only == eraseops::Filter::All) {
                    RasterBrushStroke stroke(preset, Qt::black, 1.0 / scale);
                    for (const auto &e : events) {
                        const PenSample sample { t.toLocal.map(e.stagePos), e.pressure, e.tiltX, e.tiltY,
                            e.rotation, e.timestampMs };
                        if (!stroke.isActive())
                            stroke.begin(art.bitmap, sample);
                        else
                            stroke.add(sample);
                    }
                    stroke.end();
                    result.removed += !stroke.takeChangedRect().isEmpty();
                    return;
                }
                QPointF from = events.first().stagePos;
                for (const auto &e : events) {
                    const double pressure = m_settings.pressureSize ? std::clamp(double(e.pressure),0.0,1.0) : 1.0;
                    const double radius = stageSize() * 0.5 * (m_settings.minSizeRatio
                        + (1 - m_settings.minSizeRatio) * pressure);
                    if (bitmap) {
                        const QLineF line(from, e.stagePos);
                        const int count = std::max(1, qCeil(line.length() / std::max(.3, .3 * radius)));
                        for (int i = 1; i <= count; ++i)
                            result.removed += eraseops::eraseBitmapDab(art.bitmap,
                                t.toLocal.map(line.pointAt(double(i) / count)), std::max(.25, radius / scale),
                                m_settings.hardness, filter);
                    } else {
                        const auto area = t.toLocal.map(capsule(from, e.stagePos, std::max(.25, radius)));
                        result.removed += eraseops::eraseVectorArea(art, area, filter, c.palettes, invisible);
                    }
                    from = e.stagePos;
                }
            });
            return result;
        });
}

bool EraserTool::eraseSegmentAt(const QPointF &stagePos)
{
    if (acrossLayers()) {
        ToolEvent e;
        e.stagePos = stagePos;
        return eraseAcrossLayers(Segment, {e});
    }
    if (!document())
        return false;
    m_edit.setDocument(document());
    QString error;
    m_edit.setWrapPadding(true);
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
    if (changed) {
        const double tolStage = 6.0 / viewScale;
        const QPointF at = stagePos;
        const bool allArt = m_settings.allArtLayers;
        const bool showInv = showInvisible;
        commitEdit(tr("Erase Segment"),
            [filter, at, tolStage, allArt, showInv](Drawing &d, const fillops::TargetInfo &t,
                const fillops::FillContext &c) {
                const QPointF local = t.toLocal.map(at);
                const double tol = tolStage / std::max(1e-6, t.stageScale);
                bool done = false;
                forEachRangeTarget(d, t, allArt, [&](ArtContent &art, ArtMode mode) {
                    if (!done && mode != ArtMode::Bitmap)
                        done = eraseops::eraseSegment(art, local, tol, filter, c.palettes, showInv);
                });
                return done;
            });
    } else {
        m_edit.cancel();
    }
    requestRepaint();
    return changed;
}

bool EraserTool::eraseLasso(const QVector<QPointF> &stagePoints)
{
    if (!document() || stagePoints.size() < 3)
        return false;
    if (acrossLayers()) {
        QVector<ToolEvent> events;
        for (const QPointF &p : stagePoints) {
            ToolEvent e;
            e.stagePos = p;
            events.push_back(e);
        }
        return eraseAcrossLayers(Lasso, events);
    }
    m_edit.setDocument(document());
    QString error;
    m_edit.setWrapPadding(true);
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
        if (bitmap && m_edit.maskInvertsPaint()) {
            // Reveal-all mask: the bitmap marks hidden pixels, so erasing paints marks.
            paintops::paintPathIntoBitmap(art, area, QColor(Qt::white));
            changed = true;
        } else if (bitmap)
            changed |= eraseops::eraseBitmapArea(art.bitmap, area, filter);
        else
            changed |= eraseops::eraseVectorArea(art, area, filter, palettes, showInvisible);
    }
    if (changed) {
        const QVector<QPointF> lasso = stagePoints;
        const bool allArt = m_settings.allArtLayers;
        const bool showInv = showInvisible;
        commitEdit(tr("Erase"),
            [filter, lasso, allArt, showInv](Drawing &d, const fillops::TargetInfo &t,
                const fillops::FillContext &c) {
                QPolygonF poly;
                for (const QPointF &p : lasso)
                    poly << t.toLocal.map(p);
                QPainterPath area;
                area.addPolygon(poly);
                area.closeSubpath();
                bool any = false;
                forEachRangeTarget(d, t, allArt, [&](ArtContent &art, ArtMode mode) {
                    if (mode == ArtMode::Bitmap)
                        any |= eraseops::eraseBitmapArea(art.bitmap, area, filter);
                    else
                        any |= eraseops::eraseVectorArea(art, area, filter, c.palettes, showInv);
                });
                return any;
            });
    } else {
        m_edit.cancel();
    }
    requestRepaint();
    return changed;
}

void EraserTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_layerStroke.isEmpty()) {
        QPolygonF path;
        for (const auto &e : std::as_const(m_layerStroke))
            path << view.stageToView().map(e.stagePos);
        QColor colour = Theme::colors().accent;
        colour.setAlpha(90);
        p.save();
        p.setPen(QPen(colour, std::max(1.0, view.viewScale() * stageSize()),
            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (path.size() == 1)
            p.drawPoint(path.first());
        else
            p.drawPolyline(path);
        p.restore();
        return;
    }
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
    // Painted pixels have no strokes to remove: say so rather than rub out an area.
    if (const Layer *l = document()->currentLayer(); l && m_settings.eraseMode == WholeStroke
        && !m_settings.allArtLayers && !document()->editingMask()) {
        const SubLayerDef *sub = l->subLayer(document()->currentSubLayer());
        if ((sub ? sub->mode : l->artMode[size_t(int(document()->currentArtLayer()))])
            == ArtMode::Bitmap) {
            showMessage(tr("Whole strokes can be erased on vector art. Choose Area for this layer."));
            return;
        }
    }
    if (acrossLayers() && m_settings.eraseMode == Normal) {
        m_layerStroke = { e };
        m_layerSerial = document()->editSerial();
        m_layerFrame = document()->currentFrame();
        m_active = true;
        requestRepaint();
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
    m_edit.setWrapPadding(true);
    if (!m_edit.begin(&error, false)) {
        showMessage(error);
        return;
    }
    beginTargets();
    m_active = true;
    m_hasLast = false;
    m_changed = false;
    m_dirty = false;
    m_area = QRectF();
    m_wholeArea = false;
    m_dabCarry = 0;
    m_sweeps.clear();
    m_touchTimer.start();
    m_rasters.clear();
    // The pixel eraser says where it rubs; other ways of erasing do not.
    if (m_settings.eraseOnly == eraseops::Filter::All && m_targets.size() == 1)
        m_edit.trackWrites();
    m_strokePreset = eraserPreset();
    processPoint(e.stagePos, e.pressure, &e);
}

void EraserTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    if (!m_layerStroke.isEmpty()) {
        m_layerStroke.push_back(e);
        requestRepaint();
        return;
    }
    if (m_settings.eraseMode == Lasso) {
        m_lasso.push_back(e.stagePos);
        requestRepaint();
        return;
    }
    processPoint(e.stagePos, e.pressure, &e);
}

void EraserTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    if (!m_layerStroke.isEmpty()) {
        if (m_layerStroke.last().stagePos != e.stagePos)
            m_layerStroke.push_back(e);
        if (acrossLayers() && document()->editSerial() == m_layerSerial
            && document()->currentFrame() == m_layerFrame)
            eraseAcrossLayers(Normal, m_layerStroke);
        m_layerStroke.clear();
        requestRepaint();
        return;
    }
    if (m_settings.eraseMode == Lasso) {
        const QVector<QPointF> pts = m_lasso;
        m_lasso.clear();
        eraseLasso(pts);
        requestRepaint();
        return;
    }
    endRasters();
    if (m_changed) {
        const QVector<Sweep> sweeps = m_sweeps;
        const eraseops::Filter filter = currentFilter();
        const bool allArt = m_settings.allArtLayers;
        const double hardness = m_settings.hardness;
        const bool showInv = document()->viewOptions().showInvisibleStrokes;
        const bool whole = m_settings.eraseMode == WholeStroke;
        commitEdit(tr("Erase"),
            [sweeps, filter, allArt, hardness, showInv, whole](Drawing &d, const fillops::TargetInfo &t,
                const fillops::FillContext &c) {
                bool any = false;
                const double scale = std::max(1e-6, t.stageScale);
                for (const Sweep &sw : sweeps) {
                    const double radius = std::max(0.25, sw.radius / scale);
                    const QPainterPath area
                        = capsule(t.toLocal.map(sw.from), t.toLocal.map(sw.to), radius);
                    forEachRangeTarget(d, t, allArt, [&](ArtContent &art, ArtMode mode) {
                        if (mode == ArtMode::Bitmap) {
                            for (const QPointF &dab : sw.dabs)
                                any |= eraseops::eraseBitmapDab(
                                    art.bitmap, t.toLocal.map(dab), radius, hardness, filter);
                        } else {
                            any |= whole
                                ? eraseops::eraseWholeStrokes(art, area, filter, c.palettes, showInv)
                                : eraseops::eraseVectorArea(art, area, filter, c.palettes, showInv);
                        }
                    });
                }
                return any;
            });
    } else {
        m_edit.cancel();
    }
    m_sweeps.clear();
    m_hasLast = false;
    requestRepaint();
}

void EraserTool::endRasters()
{
    for (auto &r : m_rasters)
        if (r) {
            r->end();
            m_edit.wrote(r->takeChangedRect());
        }
    m_rasters.clear();
}

bool EraserTool::rasterErase(
    int index, ArtContent &art, const QPointF &local, float pressure, const ToolEvent *e)
{
    // On a reveal-all mask the bitmap marks hidden pixels: erasing hides,
    // so it paints marks (even on an empty bitmap).
    const bool paintsMask = m_edit.maskInvertsPaint();
    if (art.bitmap.isNull() && !paintsMask)
        return false;
    if (int(m_rasters.size()) <= index)
        m_rasters.resize(index + 1);
    PenSample s;
    s.pos = local;
    s.pressure = std::clamp(double(pressure), 0.0, 1.0);
    s.tiltX = e ? e->tiltX : m_tiltX;
    s.tiltY = e ? e->tiltY : m_tiltY;
    s.rotation = e ? e->rotation : m_rotation;
    s.timeMs = e ? e->timestampMs : m_timeMs;
    auto &stroke = m_rasters[index];
    if (!stroke) {
        BrushPreset preset = m_strokePreset;
        if (paintsMask)
            preset.blend = BrushBlend::Normal;
        stroke = std::make_unique<RasterBrushStroke>(
            preset, paintsMask ? QColor(Qt::white) : QColor(Qt::black), 1.0 / std::max(1e-6, m_edit.stageScale()));
        // Lock Transparent Pixels is per layer: with "all art layers" the target
        // may be a bitmap although the current art layer is vector.
        stroke->setLockAlpha(
            !m_edit.isMaskEdit() && m_edit.layer() && m_edit.layer()->lockAlpha);
        if (auto clip = m_edit.selectionClip()) {
            stroke->setClip(std::move(clip));
            m_edit.setSelectionClippedLive(true);
        }
        stroke->begin(art.bitmap, s);
    } else {
        stroke->add(s);
    }
    const QRectF changed = stroke->takeChangedRect();
    m_area = m_area.united(changed);
    m_edit.wrote(changed);
    return !changed.isEmpty();
}

void EraserTool::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_rasters.clear();
    m_layerStroke.clear();
    m_lasso.clear();
    m_sweeps.clear();
    m_edit.cancel();
    m_hasLast = false;
    requestRepaint();
}

void EraserTool::processPoint(const QPointF &stagePos, float pressure, const ToolEvent *e)
{
    if (e) {
        m_tiltX = e->tiltX;
        m_tiltY = e->tiltY;
        m_rotation = e->rotation;
        m_timeMs = e->timestampMs;
    }
    if (!m_settings.pressureSize)
        pressure = 1.0f;
    const double scale = std::max(1e-6, m_edit.stageScale());
    const double p = std::clamp(double(pressure), 0.0, 1.0);
    const double factor
        = m_settings.pressureSize ? m_settings.minSizeRatio + (1.0 - m_settings.minSizeRatio) * p
                                  : 1.0;
    const double radius = std::max(0.25, stageSize() * factor / scale / 2.0);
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
        // A step that shrank below the carried distance puts the next dab at
        // the segment start, never behind it.
        double t = std::max(0.0, step - m_dabCarry);
        while (t <= len) {
            dabs.push_back(seg.pointAt(t / std::max(len, 1e-9)));
            t += step;
        }
        m_dabCarry = len - (t - step);
    }

    Sweep sweep;
    sweep.from = m_edit.localToStage().map(from);
    sweep.to = m_edit.localToStage().map(local);
    sweep.radius = radius * scale;
    for (const QPointF &dab : std::as_const(dabs))
        sweep.dabs.push_back(m_edit.localToStage().map(dab));
    m_sweeps.push_back(sweep);

    bool changed = false;
    // On a reveal-all mask erasing hides, which only the engine path does (paints marks).
    const bool useEngine = m_settings.eraseOnly == eraseops::Filter::All || m_edit.maskInvertsPaint();
    for (int ti = 0; ti < m_targets.size(); ++ti) {
        const ArtLayer a = m_targets.at(ti);
        ArtContent &art = targetArt(a);
        const bool bitmap = targetIsBitmap(a);
        if (bitmap && useEngine) {
            changed |= rasterErase(ti, art, local, pressure, e);
        } else if (bitmap) {
            const eraseops::Filter filter = currentFilter();
            m_wholeArea = true;
            for (const QPointF &d : dabs)
                changed |= eraseops::eraseBitmapDab(
                    art.bitmap, d, radius, m_settings.hardness, filter);
        } else if (m_settings.eraseMode == WholeStroke) {
            m_wholeArea = true;
            changed |= eraseops::eraseWholeStrokes(art, area, currentFilter(),
                document()->scene().palettes, document()->viewOptions().showInvisibleStrokes);
        } else {
            m_wholeArea = true;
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
    // Pixels are cheap to repaint where they changed, so every sample shows.
    // Strokes cut apart redraw the whole drawing: at most once a frame.
    if (m_dirty && (!m_wholeArea || m_touchTimer.elapsed() >= 16)) {
        m_edit.touch(m_wholeArea ? QRectF() : m_area);
        m_dirty = false;
        m_area = QRectF();
        m_wholeArea = false;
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

    {
        // Bitmap eraser presets (soft, hard, textured...).
        BrushLibrary *lib = BrushLibrary::instance();
        const QString cur = lib->currentPresetId(
            QStringLiteral("eraser"), QString::fromLatin1(brushgroup::Eraser));
        QStringList names, ids;
        int index = 0;
        for (const BrushPreset *p : lib->presets(QString::fromLatin1(brushgroup::Eraser))) {
            if (p->id == cur)
                index = int(names.size());
            names << p->name;
            ids << p->id;
        }
        if (!names.isEmpty())
            f->addCombo(tr("Eraser brush"), names, index, [ids](int i) {
                if (i >= 0 && i < ids.size())
                    BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("eraser"), ids.at(i));
            });
    }
    f->addSlider(
        tr("Size"), 0.5, 300, m_settings.size, 1,
        [this](double v) {
            m_settings.size = v;
            notifyOptions();
            requestRepaint();
        },
        tr(" px"));
    f->addCombo(tr("Erase"), { tr("Area"), tr("Lasso"), tr("To crossing"), tr("Stroke") },
        m_settings.eraseMode, [this](int i) { m_settings.eraseMode = i; notifyOptions(); });
    f->addCombo(tr("Erase only"),
        { tr("All colours"), tr("Current colour"), tr("Lines only"), tr("Areas only") },
        m_settings.eraseOnly, [this](int i) { m_settings.eraseOnly = i; notifyOptions(); });
    f->addCheck(tr("Pen pressure controls size"), m_settings.pressureSize,
        [this](bool v) { m_settings.pressureSize = v; notifyOptions(); });
    f->addCheck(
        tr("Same size at any zoom"), m_settings.screenSize,
        [this](bool v) {
            m_settings.screenSize = v;
            notifyOptions();
            requestRepaint();
        },
        tr("The size is counted on the screen, not on the drawing."));

    f->addSection(tr("More"), true);
    f->addSlider(
        tr("Min size"), 0, 100, m_settings.minSizeRatio * 100, 0,
        [this](double v) { m_settings.minSizeRatio = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addSlider(
        tr("Hardness"), 0, 100, m_settings.hardness * 100, 0,
        [this](double v) { m_settings.hardness = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addSlider(
        tr("Colour tolerance"), 0, 255, m_settings.tolerance, 0,
        [this](double v) { m_settings.tolerance = int(v); notifyOptions(); });
    f->addCombo(tr("Apply to"),
        { tr("Current drawing"), tr("Cell selection range"), tr("All drawings of the layer"), tr("All visible layers at this frame") },
        m_settings.applyTo, [this](int i) { m_settings.applyTo = i; notifyOptions(); });
    f->addCheck(
        tr("Erase all art layers"), m_settings.allArtLayers,
        [this](bool v) { m_settings.allArtLayers = v; notifyOptions(); },
        tr("Erase in the Underlay, Colour, Line and Overlay art of the drawing."));
    f->addStretch();
    return f;
}

QWidget *EraserTool::createOptionsBar(QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    {
        BrushLibrary *lib = BrushLibrary::instance();
        const QString cur = lib->currentPresetId(
            QStringLiteral("eraser"), QString::fromLatin1(brushgroup::Eraser));
        auto *presetButton = new QToolButton(w);
        presetButton->setToolTip(tr("Eraser brush (bitmap art)"));
        presetButton->setPopupMode(QToolButton::InstantPopup);
        presetButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
        presetButton->setMinimumWidth(100);
        auto *menu = new QMenu(presetButton);
        for (const BrushPreset *p : lib->presets(QString::fromLatin1(brushgroup::Eraser))) {
            QAction *a = menu->addAction(p->name);
            a->setCheckable(true);
            a->setChecked(p->id == cur);
            if (p->id == cur)
                presetButton->setText(p->name);
            const QString id = p->id;
            connect(a, &QAction::triggered, this, [id]() {
                BrushLibrary::instance()->setCurrentPresetId(QStringLiteral("eraser"), id);
            });
        }
        presetButton->setMenu(menu);
        if (presetButton->text().isEmpty())
            presetButton->setText(tr("Eraser"));
        h->addWidget(presetButton);
    }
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
        tr("Erase"), { tr("Area"), tr("Lasso"), tr("To crossing"), tr("Stroke") }, m_settings.eraseMode,
        [this](int i) { m_settings.eraseMode = i; notifyOptions(); }, nullptr, w));
    h->addWidget(makeBarCombo(tr("Apply to"),
        { tr("Current drawing"), tr("Cell selection range"), tr("All drawings of the layer"), tr("All visible layers at this frame") },
        m_settings.applyTo, [this](int i) { m_settings.applyTo = i; notifyOptions(); }, nullptr, w));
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
