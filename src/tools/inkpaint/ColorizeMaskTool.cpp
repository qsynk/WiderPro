#include "tools/inkpaint/ColorizeMaskTool.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "tools/ToolRegistry.h"
#include "tools/annotate/NoteArt.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(ColorizeMaskTool)

namespace {

    QStringList modeNames()
    {
        return { QObject::tr("Colour"), QObject::tr("Transparent"), QObject::tr("Erase") };
    }

    QStringList referNames()
    {
        return { QObject::tr("Editing layer"), QObject::tr("All visible layers"),
            QObject::tr("Reference layers") };
    }

    QStringList applyNames()
    {
        return { QObject::tr("Current drawing"), QObject::tr("Cell selection range"),
            QObject::tr("All drawings of the layer") };
    }

    bool strokeHitsPolyline(
        const VectorStroke &s, const QVector<QPointF> &localPts, double radius)
    {
        if (!s.isValid() || localPts.isEmpty())
            return false;
        const double tol = std::max(1.0, radius + double(s.width) * 0.5);
        for (const QPointF &pt : localPts) {
            if (geom::hitStroke(s, pt, tol))
                return true;
        }
        return false;
    }

} // namespace

ColorizeMaskTool::Settings &ColorizeMaskTool::settings()
{
    static Settings s;
    return s;
}

ColorizeMaskTool::ColorizeMaskTool(QObject *parent)
    : Tool(parent)
{
    m_notify.setSingleShot(true);
    m_notify.setInterval(250);
    connect(&m_notify, &QTimer::timeout, this, [this]() {
        // Listeners rebuild their controls: wait until a slider drag has ended.
        if (QGuiApplication::mouseButtons() != Qt::NoButton)
            changed();
        else
            emit optionsChanged();
    });
}

void ColorizeMaskTool::setBrushSize(double s)
{
    const double clamped = std::clamp(s, 1.0, brushSizeMaximum());
    if (std::abs(settings().brushSize - clamped) < 1e-6)
        return;
    settings().brushSize = clamped;
    changed();
}

bool ColorizeMaskTool::addKeyStroke(const QVector<QPointF> &stagePoints, bool transparent)
{
    Document *doc = document();
    if (!doc || stagePoints.isEmpty())
        return false;
    if (doc->editingMask()) {
        showMessage(tr("Colorize Mask does not work on a layer mask."));
        return false;
    }
    QString why;
    if (!doc->canEditCurrentLayer(&why)) {
        showMessage(why.isEmpty() ? tr("The current layer cannot be edited.") : why);
        return false;
    }
    Layer *layer = doc->currentLayer();
    if (!layer || !layer->isDrawingLayer() || layer->selectionStore || !layer->fileSource.isEmpty()) {
        showMessage(tr("Select an editable drawing layer first."));
        return false;
    }
    if (const Uid existing = colorizemask::findMaskSubLayer(*layer)) {
        if (const SubLayerDef *sub = layer->subLayer(existing); sub && sub->locked) {
            showMessage(tr("The Colorize Mask sub-layer is locked."));
            return false;
        }
    }

    const int frame = doc->currentFrame();
    const QTransform world = layer->worldTransform(frame);
    bool ok = false;
    const QTransform invWorld = world.inverted(&ok);
    if (!ok)
        return false;

    const double stageScale = std::max(1e-6, std::sqrt(std::abs(world.determinant())));
    const double localWidth = std::max(1.0, settings().brushSize / stageScale);

    QVector<QPointF> localPts;
    localPts.reserve(stagePoints.size());
    for (const QPointF &sp : stagePoints)
        localPts.push_back(invWorld.map(sp));

    // Simplify dense freehand strokes while keeping single clicks intact.
    if (localPts.size() > 2) {
        QVector<StrokePoint> sp;
        sp.reserve(localPts.size());
        for (const QPointF &p : localPts) {
            StrokePoint pt;
            pt.pos = p;
            sp.push_back(pt);
        }
        sp = geom::simplifyPoints(sp, 0.5);
        localPts.clear();
        for (const StrokePoint &pt : sp)
            localPts.push_back(pt.pos);
    }

    VectorStroke stroke = transparent
        ? colorizemask::makeTransparentStroke(localPts, localWidth)
        : noteart::makeStroke(localPts, doc->currentColor(), localWidth, true);
    if (!stroke.isValid())
        return false;

    const QString macroText = transparent ? tr("Colorize Mask Transparent Key Stroke")
                                          : tr("Colorize Mask Key Stroke");
    const bool hadMask = colorizemask::findMaskSubLayer(*layer) != 0;
    const bool doUpdate = settings().autoUpdate;

    doc->beginMacro(macroText);
    const Uid maskUid = colorizemask::ensureMaskSubLayer(*doc, layer->uid);
    if (!maskUid) {
        doc->endMacro();
        return false;
    }
    if (const SubLayerDef *sub = layer->subLayer(maskUid); sub && !sub->visible)
        colorizemask::setKeyStrokesVisible(*doc, layer->uid, true);

    Drawing *cur = layer->drawingAt(layer->sourceFrame(frame));
    if (!cur) {
        const QString created = doc->createDrawing(layer->uid, frame, false);
        cur = layer->findDrawing(created);
    }
    if (!cur) {
        doc->endMacro();
        return false;
    }

    Drawing updated = *cur;
    updated.subArt[maskUid].strokes.push_back(std::move(stroke));
    doc->setDrawing(layer->uid, updated, macroText);

    if (doUpdate) {
        const colorizemask::Result ur = colorizemask::updateColorizeMask(*doc, settings().solver);
        if (!ur.applied && !ur.error.isEmpty())
            showMessage(ur.error, 2000);
        else if (ur.applied)
            showMessage(ur.message, 1500);
    } else if (!hadMask) {
        showMessage(tr("Added Colorize Mask key stroke. Click Update to compute flats."), 2500);
    }
    doc->endMacro();

    requestRepaint();
    return true;
}

bool ColorizeMaskTool::eraseKeyStrokes(const QVector<QPointF> &stagePoints)
{
    Document *doc = document();
    if (!doc || stagePoints.isEmpty())
        return false;
    QString why;
    if (!doc->canEditCurrentLayer(&why)) {
        showMessage(why.isEmpty() ? tr("The current layer cannot be edited.") : why);
        return false;
    }
    Layer *layer = doc->currentLayer();
    if (!layer || !layer->isDrawingLayer())
        return false;
    const Uid maskUid = colorizemask::findMaskSubLayer(*layer);
    if (!maskUid)
        return false;
    if (const SubLayerDef *sub = layer->subLayer(maskUid); sub && sub->locked) {
        showMessage(tr("The Colorize Mask sub-layer is locked."));
        return false;
    }

    const int frame = doc->currentFrame();
    Drawing *cur = layer->drawingAt(layer->sourceFrame(frame));
    if (!cur)
        return false;
    const auto it = cur->subArt.find(maskUid);
    if (it == cur->subArt.end() || it->second.strokes.isEmpty())
        return false;

    const QTransform world = layer->worldTransform(frame);
    bool ok = false;
    const QTransform invWorld = world.inverted(&ok);
    if (!ok)
        return false;
    const double stageScale = std::max(1e-6, std::sqrt(std::abs(world.determinant())));
    const double localRadius = std::max(2.0, (settings().brushSize * 0.5) / stageScale);

    const QVector<QPointF> resampled = fillops::resamplePolyline(stagePoints, 2.0);
    QVector<QPointF> localPts;
    localPts.reserve(resampled.size());
    for (const QPointF &sp : resampled)
        localPts.push_back(invWorld.map(sp));

    Drawing updated = *cur;
    QVector<VectorStroke> &strokes = updated.subArt[maskUid].strokes;
    const int beforeCount = int(strokes.size());
    strokes.erase(std::remove_if(strokes.begin(), strokes.end(),
                      [&](const VectorStroke &s) {
                          return strokeHitsPolyline(s, localPts, localRadius);
                      }),
        strokes.end());
    if (int(strokes.size()) == beforeCount)
        return false;

    doc->beginMacro(tr("Erase Colorize Key Stroke"));
    doc->setDrawing(layer->uid, updated, tr("Erase Colorize Key Stroke"));
    if (settings().autoUpdate)
        colorizemask::updateColorizeMask(*doc, settings().solver);
    doc->endMacro();

    requestRepaint();
    return true;
}

bool ColorizeMaskTool::updateFlats()
{
    Document *doc = document();
    if (!doc)
        return false;
    const colorizemask::Result res = colorizemask::updateColorizeMask(*doc, settings().solver);
    if (!res.applied) {
        showMessage(res.error, 2500);
        return false;
    }
    showMessage(res.message, 2000);
    requestRepaint();
    return true;
}

bool ColorizeMaskTool::bakeMask()
{
    Document *doc = document();
    if (!doc)
        return false;
    const colorizemask::Result res = colorizemask::bakeAndRemoveMask(*doc, settings().solver);
    if (!res.applied) {
        showMessage(res.error, 2500);
        return false;
    }
    showMessage(res.message, 2500);
    requestRepaint();
    return true;
}

void ColorizeMaskTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_active = true;
    m_points = { e.stagePos };
    if (e.modifiers.testFlag(Qt::AltModifier))
        m_gestureMode = StrokeMode::Erase;
    else if (e.modifiers.testFlag(Qt::ShiftModifier))
        m_gestureMode = StrokeMode::Transparent;
    else
        m_gestureMode = settings().mode;
    requestRepaint();
}

void ColorizeMaskTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    if (m_points.isEmpty() || QLineF(m_points.last(), e.stagePos).length() >= 1.0)
        m_points.push_back(e.stagePos);
    requestRepaint();
}

void ColorizeMaskTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    if (m_points.isEmpty() || m_points.last() != e.stagePos)
        m_points.push_back(e.stagePos);
    const QVector<QPointF> pts = m_points;
    const StrokeMode mode = m_gestureMode;
    m_points.clear();
    requestRepaint();

    if (mode == StrokeMode::Erase)
        eraseKeyStrokes(pts);
    else
        addKeyStroke(pts, mode == StrokeMode::Transparent);
}

void ColorizeMaskTool::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_points.clear();
    requestRepaint();
}

void ColorizeMaskTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    Document *doc = document();
    if (!doc)
        return;
    const double vScale = std::max(1e-6, view.viewScale());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    // 1. Draw existing transparent (background) key strokes on the active cel's
    // Colorize Mask sub-layer so the artist can see and erase them clearly.
    if (const Layer *layer = doc->currentLayer(); layer && layer->isDrawingLayer()) {
        if (const Uid maskUid = colorizemask::findMaskSubLayer(*layer)) {
            const SubLayerDef *sub = layer->subLayer(maskUid);
            const Drawing *d = layer->drawingAt(layer->sourceFrame(doc->currentFrame()));
            if (sub && sub->visible && d) {
                const auto it = d->subArt.find(maskUid);
                if (it != d->subArt.end()) {
                    const QTransform localToView
                        = layer->worldTransform(doc->currentFrame()) * view.stageToView();
                    const double pxScale = std::sqrt(std::abs(localToView.determinant()));
                    for (const VectorStroke &s : it->second.strokes) {
                        if (!colorizemask::isTransparentKeyStroke(s) || !s.isValid())
                            continue;
                        QPolygonF poly;
                        for (const StrokePoint &pt : s.points)
                            poly << localToView.map(pt.pos);
                        const double w = std::max(2.0, double(s.width) * pxScale);
                        if (poly.size() == 1) {
                            p.setPen(QPen(QColor(20, 20, 20, 180), 1.5, Qt::DashLine));
                            p.setBrush(QColor(255, 255, 255, 90));
                            p.drawEllipse(poly.first(), w * 0.5, w * 0.5);
                        } else {
                            p.setBrush(Qt::NoBrush);
                            p.setPen(QPen(QColor(0, 0, 0, 160), w, Qt::SolidLine, Qt::RoundCap,
                                Qt::RoundJoin));
                            p.drawPolyline(poly);
                            p.setPen(QPen(QColor(255, 255, 255, 220), std::max(1.5, w * 0.65),
                                Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
                            p.drawPolyline(poly);
                        }
                    }
                }
            }
        }
    }

    // 2. Draw live in-progress scribble.
    if (m_active && !m_points.isEmpty()) {
        QPolygonF poly;
        for (const QPointF &s : m_points)
            poly << view.stageToView().map(s);
        const double w = std::max(2.0, settings().brushSize * vScale);
        if (m_gestureMode == StrokeMode::Colour) {
            QColor c = doc->scene().palettes.colorOf(doc->currentColor());
            c.setAlpha(210);
            p.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            if (poly.size() == 1) {
                p.setBrush(c);
                p.setPen(Qt::NoPen);
                p.drawEllipse(poly.first(), w * 0.5, w * 0.5);
            } else {
                p.drawPolyline(poly);
            }
        } else if (m_gestureMode == StrokeMode::Transparent) {
            p.setPen(QPen(QColor(0, 0, 0, 180), w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
            p.setPen(QPen(QColor(255, 255, 255, 230), std::max(1.5, w * 0.65), Qt::DashLine,
                Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
        } else {
            p.setPen(QPen(QColor(235, 65, 65, 210), std::max(2.0, w * 0.5), Qt::DashLine,
                Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
        }
    }
    p.restore();
}

QWidget *ColorizeMaskTool::createOptionsBar(QWidget *parent)
{
    QHBoxLayout *h = nullptr;
    QWidget *w = bar::row(parent, &h);
    Settings &s = settings();

    h->addWidget(makeBarCombo(tr("Stroke"), modeNames(), int(s.mode),
        [this](int i) {
            settings().mode = StrokeMode(std::clamp(i, 0, 2));
            changed();
        },
        nullptr, w));
    auto *size = new BarSlider(tr("Size"), 1, 120, s.brushSize, 0, tr(" px"), 1.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) { setBrushSize(v); });
    h->addWidget(size);
    h->addWidget(makeBarSeparator(w));

    auto *updateBtn = new QPushButton(tr("Update"), w);
    updateBtn->setToolTip(tr("Compute flat fills from the Colorize Mask key strokes"));
    connect(updateBtn, &QPushButton::clicked, this, [this]() { updateFlats(); });
    h->addWidget(updateBtn);

    auto *autoUp = new QCheckBox(tr("Auto"), w);
    autoUp->setChecked(s.autoUpdate);
    autoUp->setToolTip(tr("Recompute flats automatically after each key stroke"));
    connect(autoUp, &QCheckBox::toggled, this, [this](bool v) {
        settings().autoUpdate = v;
        changed();
    });
    h->addWidget(autoUp);

    h->addWidget(makeBarSeparator(w));
    auto *gap = new BarSlider(tr("Gap"), 0, 24, s.solver.gapClose, 0, tr(" px"), 1.0, w);
    gap->setToolTip(tr("Close gaps up to 2x this radius in rough lines"));
    connect(gap, &BarSlider::valueChanged, this, [this](double v) {
        settings().solver.gapClose = int(v);
        changed();
    });
    h->addWidget(gap);

    auto *grow = new BarSlider(tr("Edge"), -2, 6, s.solver.edgeGrow, 0, tr(" px"), 1.0, w);
    grow->setToolTip(tr("Tuck flats under rough lines (+) or pull back (-)"));
    connect(grow, &BarSlider::valueChanged, this, [this](double v) {
        settings().solver.edgeGrow = int(v);
        changed();
    });
    h->addWidget(grow);

    return w;
}

QWidget *ColorizeMaskTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    Settings &s = settings();

    f->addSection(tr("Key Strokes"));
    f->addCombo(tr("Mode"), modeNames(), int(s.mode), [this](int i) {
        settings().mode = StrokeMode(std::clamp(i, 0, 2));
        changed();
    });
    f->addSlider(
        tr("Stroke size"), 1, 120, s.brushSize, 0, [this](double v) { setBrushSize(v); },
        tr(" px"));
    f->addCheck(tr("Auto-update on stroke release"), s.autoUpdate, [this](bool v) {
        settings().autoUpdate = v;
        changed();
    });

    f->addSection(tr("Solver"));
    f->addSlider(
        tr("Close gaps"), 0, 24, s.solver.gapClose, 0,
        [this](double v) {
            settings().solver.gapClose = int(v);
            changed();
        },
        tr(" px"));
    f->addSlider(
        tr("Line threshold"), 1, 255, s.solver.lineThreshold, 0,
        [this](double v) {
            settings().solver.lineThreshold = int(v);
            changed();
        });
    f->addSlider(
        tr("Edge grow"), -2, 6, s.solver.edgeGrow, 0,
        [this](double v) {
            settings().solver.edgeGrow = int(v);
            changed();
        },
        tr(" px"));
    f->addCheck(tr("Clean up speckles"), s.solver.cleanUpSpeckles, [this](bool v) {
        settings().solver.cleanUpSpeckles = v;
        changed();
    });
    f->addCheck(tr("Limit to line bounds"), s.solver.limitToLineBounds, [this](bool v) {
        settings().solver.limitToLineBounds = v;
        changed();
    });
    f->addCheck(tr("Auto transparent exterior"), s.solver.autoExteriorTransparent, [this](bool v) {
        settings().solver.autoExteriorTransparent = v;
        changed();
    });
    f->addCheck(tr("Include rough sub-layers"), s.solver.includeRoughSubLayers, [this](bool v) {
        settings().solver.includeRoughSubLayers = v;
        changed();
    });
    f->addCombo(tr("Refer to"), referNames(), int(s.solver.refer), [this](int i) {
        settings().solver.refer = fillops::Refer(std::clamp(i, 0, 2));
        changed();
    });
    f->addCombo(tr("Apply to"), applyNames(), int(s.solver.applyTo), [this](int i) {
        settings().solver.applyTo = fillops::ApplyTo(std::clamp(i, 0, 2));
        changed();
    });

    auto *updateBtn = new QPushButton(tr("Update Flats"), f);
    connect(updateBtn, &QPushButton::clicked, this, [this]() { updateFlats(); });
    f->addWidget(QString(), updateBtn);

    auto *bakeBtn = new QPushButton(tr("Convert to Colour Art"), f);
    connect(bakeBtn, &QPushButton::clicked, this, [this]() { bakeMask(); });
    f->addWidget(QString(), bakeBtn);

    f->addNote(tr("Hold Shift to mark transparent areas; hold Alt to erase key strokes."));
    f->addStretch();
    return f;
}

void ColorizeMaskTool::saveSettings(QSettings &s) const
{
    const Settings &p = settings();
    s.setValue("mode", int(p.mode));
    s.setValue("brushSize", p.brushSize);
    s.setValue("autoUpdate", p.autoUpdate);
    s.setValue("gapClose", p.solver.gapClose);
    s.setValue("lineThreshold", p.solver.lineThreshold);
    s.setValue("edgeGrow", p.solver.edgeGrow);
    s.setValue("cleanUpSpeckles", p.solver.cleanUpSpeckles);
    s.setValue("limitToLineBounds", p.solver.limitToLineBounds);
    s.setValue("autoExteriorTransparent", p.solver.autoExteriorTransparent);
    s.setValue("includeRoughSubLayers", p.solver.includeRoughSubLayers);
    s.setValue("refer", int(p.solver.refer));
    s.setValue("applyTo", int(p.solver.applyTo));
}

void ColorizeMaskTool::loadSettings(QSettings &s)
{
    Settings &p = settings();
    p.mode = StrokeMode(std::clamp(s.value("mode", int(p.mode)).toInt(), 0, 2));
    p.brushSize = std::clamp(s.value("brushSize", p.brushSize).toDouble(), 1.0, 120.0);
    p.autoUpdate = s.value("autoUpdate", p.autoUpdate).toBool();
    p.solver.gapClose = std::clamp(s.value("gapClose", p.solver.gapClose).toInt(), 0, 24);
    p.solver.lineThreshold
        = std::clamp(s.value("lineThreshold", p.solver.lineThreshold).toInt(), 1, 255);
    p.solver.edgeGrow = std::clamp(s.value("edgeGrow", p.solver.edgeGrow).toInt(), -2, 6);
    p.solver.cleanUpSpeckles = s.value("cleanUpSpeckles", p.solver.cleanUpSpeckles).toBool();
    p.solver.limitToLineBounds = s.value("limitToLineBounds", p.solver.limitToLineBounds).toBool();
    p.solver.autoExteriorTransparent
        = s.value("autoExteriorTransparent", p.solver.autoExteriorTransparent).toBool();
    p.solver.includeRoughSubLayers
        = s.value("includeRoughSubLayers", p.solver.includeRoughSubLayers).toBool();
    p.solver.refer = fillops::Refer(std::clamp(s.value("refer", int(p.solver.refer)).toInt(), 0, 2));
    p.solver.applyTo
        = fillops::ApplyTo(std::clamp(s.value("applyTo", int(p.solver.applyTo)).toInt(), 0, 2));
}

} // namespace wp
