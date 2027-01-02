#include "tools/drawing/PencilTool.h"

#include "canvas/CanvasView.h"
#include "geom/StrokeGeometry.h"
#include "geom/VectorMagnet.h"
#include "geom/VectorLines.h"
#include "guides/GuideMath.h"
#include "render/brush/PencilLine.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "app/shell/BarWidgets.h"
#include "tools/drawing/PresetBar.h"
#include "tools/drawing/TraceLines.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <utility>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(PencilTool)

void PencilTool::setBrushSize(double size)
{
    m_settings.size = std::clamp(size, 0.5, brushSizeMaximum());
    emit optionsChanged();
    requestRepaint();
}

Qt::PenCapStyle PencilTool::capFromIndex(int i)
{
    switch (i) {
    case 1:
        return Qt::FlatCap;
    case 2:
        return Qt::SquareCap;
    default:
        return Qt::RoundCap;
    }
}

Qt::PenJoinStyle PencilTool::joinFromIndex(int i)
{
    switch (i) {
    case 1:
        return Qt::MiterJoin;
    case 2:
        return Qt::BevelJoin;
    default:
        return Qt::RoundJoin;
    }
}

QVariantMap PencilTool::toVariant() const
{
    QVariantMap m;
    m[QStringLiteral("size")] = m_settings.size;
    m[QStringLiteral("minSizeRatio")] = m_settings.minSizeRatio;
    m[QStringLiteral("pressureSize")] = m_settings.pressureSize;
    m[QStringLiteral("cap")] = m_settings.cap;
    m[QStringLiteral("join")] = m_settings.join;
    m[QStringLiteral("smoothing")] = m_settings.smoothing;
    m[QStringLiteral("stabilizerMode")] = m_settings.stabilizerMode;
    m[QStringLiteral("stabilizerAmount")] = m_settings.stabilizerAmount;
    m[QStringLiteral("lineBuilding")] = m_settings.lineBuilding;
    m[QStringLiteral("smartShape")] = m_settings.smartShape;
    m[QStringLiteral("drawBehind")] = m_settings.drawBehind;
    m[QStringLiteral("traceLine")] = m_settings.traceLine;
    m[QStringLiteral("stayInside")] = m_settings.stayInside;
    m[QStringLiteral("stayInsideRefer")] = m_settings.stayInsideRefer;
    m[QStringLiteral("snapEnds")] = m_settings.snapEnds;
    m[QStringLiteral("snapRadius")] = m_settings.snapRadius;
    m[QStringLiteral("postCorrection")] = m_settings.postCorrection;
    m[QStringLiteral("postStrength")] = m_settings.postStrength;
    return m;
}

void PencilTool::fromVariant(const QVariantMap &m)
{
    Settings &s = m_settings;
    s.size = std::clamp(m.value(QStringLiteral("size"), s.size).toDouble(), 0.1, 300.0);
    s.minSizeRatio
        = std::clamp(m.value(QStringLiteral("minSizeRatio"), s.minSizeRatio).toDouble(), 0.0, 1.0);
    s.pressureSize = m.value(QStringLiteral("pressureSize"), s.pressureSize).toBool();
    s.cap = std::clamp(m.value(QStringLiteral("cap"), s.cap).toInt(), 0, 2);
    s.join = std::clamp(m.value(QStringLiteral("join"), s.join).toInt(), 0, 2);
    s.smoothing = std::clamp(m.value(QStringLiteral("smoothing"), s.smoothing).toDouble(), 0.0, 1.0);
    s.stabilizerMode
        = std::clamp(m.value(QStringLiteral("stabilizerMode"), s.stabilizerMode).toInt(), 0, 2);
    s.stabilizerAmount = std::clamp(
        m.value(QStringLiteral("stabilizerAmount"), s.stabilizerAmount).toDouble(), 0.0, 1.0);
    s.lineBuilding = m.value(QStringLiteral("lineBuilding"), s.lineBuilding).toBool();
    s.smartShape = m.value(QStringLiteral("smartShape"), s.smartShape).toBool();
    s.drawBehind = m.value(QStringLiteral("drawBehind"), s.drawBehind).toBool();
    s.traceLine = std::clamp(m.value(QStringLiteral("traceLine"), s.traceLine).toInt(), 0, 3);
    s.stayInside = m.value(QStringLiteral("stayInside"), s.stayInside).toBool();
    s.stayInsideRefer = std::clamp(m.value(QStringLiteral("stayInsideRefer"), s.stayInsideRefer).toInt(), 0, 1);
    s.snapEnds = m.value(QStringLiteral("snapEnds"), s.snapEnds).toBool();
    s.snapRadius = std::clamp(m.value(QStringLiteral("snapRadius"), s.snapRadius).toDouble(), 1.0, 60.0);
    s.postCorrection = m.value(QStringLiteral("postCorrection"), s.postCorrection).toBool();
    s.postStrength = std::clamp(m.value(QStringLiteral("postStrength"), s.postStrength).toDouble(), 0.0, 1.0);
}

ColorId PencilTool::strokeColor() const
{
    if (m_settings.traceLine > 0 && document()) {
        const tracelines::Colours c = tracelines::ensureSwatches(document());
        if (const ColorId id = c.byIndex(m_settings.traceLine))
            return id;
    }
    return document() ? document()->currentColor() : 0;
}

void PencilTool::prepareTraceLayer()
{
    if (!document() || m_settings.traceLine == 0 || !document()->canEditCurrentLayer())
        return;
    tracelines::ensureSwatches(document());
    tracelines::activateTraceLayer(document());
}

void PencilTool::setTraceLine(int index)
{
    m_settings.traceLine = std::clamp(index, 0, 3);
    if (!document())
        return;
    if (m_settings.traceLine > 0) {
        prepareTraceLayer();
    } else if (Layer *l = document()->currentLayer()) {
        const SubLayerDef *d = l->subLayer(document()->currentSubLayer());
        if (d && d->role == SubLayerDef::Role::ColourTrace)
            document()->setCurrentSubLayer(0);
    }
    emit optionsChanged();
}

QVector<StrokePoint> PencilTool::effectivePoints() const
{
    if (m_straight)
        return { m_start, m_straightEnd };
    return m_shape.isEmpty() ? m_stagePoints : m_shape;
}

void PencilTool::recognizeShape()
{
    if (!m_active || m_straight)
        return;
    if (m_hold.snap(m_stagePoints))
        showMessage(tr("%1. Keep the pen down and move to scale and turn it.")
                        .arg(holdshape::kindName(m_hold.kind())));
}

void PencilTool::applyShape()
{
    if (!m_active)
        return;
    m_shape = m_hold.points();
    if (m_bitmap)
        redrawBitmap();
    requestRepaint();
}

void PencilTool::hover(const ToolEvent &)
{
    if (!m_active)
        DrawingEdit::prepare(document());
}

void PencilTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton || !document())
        return;
    if (e.isEraserTip && toolManager() && toolManager()->tool(QStringLiteral("eraser"))) {
        toolManager()->setCurrentTool(QStringLiteral("eraser"));
        toolManager()->currentTool()->press(e);
        return;
    }
    m_edit.setDocument(document());
    prepareTraceLayer();
    QString error;
    m_edit.setWrapPadding(true);
    m_edit.setExtendOnDraw(true);
    if (!m_edit.begin(&error)) {
        showMessage(error);
        return;
    }
    m_bitmap = m_edit.artMode() == ArtMode::Bitmap;
    m_active = true;
    m_pointer = e.stagePos;
    m_shape.clear();
    connect(&m_hold, &HoldShape::paused, this, &PencilTool::recognizeShape, Qt::UniqueConnection);
    connect(&m_hold, &HoldShape::changed, this, &PencilTool::applyShape, Qt::UniqueConnection);
    m_straight = false;
    m_stagePoints.clear();

    StrokePoint first;
    first.pos = m_gridSnap ? snapToGrid(*document(), e.stagePos) : e.stagePos;
    if (document()->viewOptions().alignWithGuides)
        first.pos = guides::constrain(guides::forLayer(document()->scene().guides, document()->currentLayer()), first.pos, first.pos);
    first.pressure = m_settings.pressureSize ? e.pressure : 1.0f;
    first.tiltX = e.tiltX;
    first.tiltY = e.tiltY;
    m_start = first;
    m_copies = guides::symmetryTransforms(guides::forLayer(document()->scene().guides, document()->currentLayer()), first.pos);
    m_straightEnd = first;
    m_stabilizer.setMode(Stabilizer::Mode(m_settings.stabilizerMode));
    m_stabilizer.setAmount(m_settings.stabilizerAmount);
    m_stabilizer.begin(first, canvas() ? 1.0 / canvas()->viewScale() : 1.0);
    m_hold.begin(first.pos, canvas() ? 1.0 / canvas()->viewScale() : 1.0, m_settings.smartShape);
    m_overflow = stayinside::Region();
    if (m_bitmap) {
        m_edit.trackWrites();
        if (m_settings.stayInside && !m_edit.isMaskEdit())
            m_overflow = stayinside::regionAt(*document(),
                stayinside::Refer(std::clamp(m_settings.stayInsideRefer, 0, 1)), first.pos);
    }
    addPoints({ first });
}

void PencilTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_pointer = e.stagePos;
    if (m_hold.move(e.stagePos))
        return;
    StrokePoint p;
    p.pos = e.stagePos;
    if (document()->viewOptions().alignWithGuides)
        p.pos = guides::constrain(guides::forLayer(document()->scene().guides, document()->currentLayer()), m_start.pos, p.pos);
    p.pressure = m_settings.pressureSize ? e.pressure : 1.0f;
    p.tiltX = e.tiltX;
    p.tiltY = e.tiltY;
    if (e.modifiers & Qt::ShiftModifier) {
        m_straight = true;
        m_straightEnd = p;
        if (m_bitmap)
            redrawBitmap();
        requestRepaint();
        return;
    }
    if (m_straight) {
        m_straight = false;
        if (m_bitmap)
            redrawBitmap();
    }
    addPoints(m_stabilizer.add(p));
}

void PencilTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    if (m_pointer != e.stagePos && !m_hold.isHeld()) {
        ToolEvent last = e;
        if (last.pressure <= 0)
            last.pressure = m_stabilizer.lastRaw().pressure;
        if (m_straight)
            last.modifiers |= Qt::ShiftModifier;
        move(last);
    }
    if (!m_straight && m_shape.isEmpty())
        addPoints(m_stabilizer.finish());
    m_active = false;
    if (m_bitmap)
        m_edit.commit(tr("Pencil"));
    else
        finishVector();
    m_stagePoints.clear();
    m_shape.clear();
    m_hold.end();
    m_straight = false;
    requestRepaint();
}

void PencilTool::cancel()
{
    if (!m_active)
        return;
    m_active = false;
    m_edit.cancel();
    m_stagePoints.clear();
    m_shape.clear();
    m_hold.end();
    m_straight = false;
    requestRepaint();
}

void PencilTool::addPoints(const QVector<StrokePoint> &pts)
{
    if (pts.isEmpty())
        return;
    for (const StrokePoint &p : pts) {
        if (m_bitmap) {
            if (m_stagePoints.isEmpty())
                drawBitmapSegment(p, p, true);
            else
                drawBitmapSegment(m_stagePoints.last(), p, false);
        }
        m_stagePoints.push_back(p);
    }
    if (m_bitmap)
        m_edit.touch(std::exchange(m_changed, QRectF()));
    requestRepaint();
}

void PencilTool::drawBitmapSegment(const StrokePoint &a, const StrokePoint &b, bool dotOnly)
{
    paintSegment(a, b, dotOnly);
    for (const auto &transform : std::as_const(m_copies)) {
        auto from = a;
        auto to = b;
        from.pos = transform.map(a.pos);
        to.pos = transform.map(b.pos);
        if (QLineF(from.pos, a.pos).length() < 1e-6 && QLineF(to.pos, b.pos).length() < 1e-6)
            continue;
        paintSegment(from, to, dotOnly);
    }
}

void PencilTool::paintSegment(const StrokePoint &a, const StrokePoint &b, bool dotOnly)
{
    ArtContent &art = m_edit.art();
    const double scale = std::max(1e-6, m_edit.stageScale());
    const auto width = [&](const StrokePoint &p) { // Drawing units
        const double pressure = std::clamp(double(p.pressure), 0.0, 1.0);
        const double factor = m_settings.pressureSize
            ? m_settings.minSizeRatio + (1.0 - m_settings.minSizeRatio) * pressure
            : 1.0;
        return std::max(0.5, m_settings.size * factor / scale);
    };
    const QPointF la = m_edit.toLocal(a.pos), lb = m_edit.toLocal(b.pos);
    paintPencilPiece(art.bitmap, dotOnly ? lb : la, width(dotOnly ? b : a), lb, width(b),
        document()->scene().palettes.colorOf(strokeColor()),
        // Reveal-all mask: the pencil removes the marks
        m_edit.maskInvertsPaint() ? QPainter::CompositionMode_DestinationOut
                                  : QPainter::CompositionMode_SourceOver);
    const double pad = std::max(width(a), width(b)) + 2;
    const QRectF painted(QPointF(std::min(la.x(), lb.x()) - pad, std::min(la.y(), lb.y()) - pad),
        QPointF(std::max(la.x(), lb.x()) + pad, std::max(la.y(), lb.y()) + pad));
    m_changed = m_changed.united(painted);
    clipOverflow(painted);
}

// Anti-overflow: pixels outside the start region go back to what they were
// when the stroke began.
void PencilTool::clipOverflow(const QRectF &localRect)
{
    if (!m_overflow.restrict)
        return;
    BitmapCanvas &bm = m_edit.art().bitmap;
    if (bm.isNull())
        return;
    const BitmapCanvas &snapshot = m_edit.beforeBitmap();
    const auto cov = stayinside::coverage(m_overflow, m_edit.localToStage());
    const QRectF pr = QRectF(bm.toPixel(localRect.topLeft()), bm.toPixel(localRect.bottomRight())).normalized();
    const int x0 = std::max(0, int(std::floor(pr.left())) - 1), x1 = std::min(bm.image.width() - 1, int(std::ceil(pr.right())) + 1);
    const int y0 = std::max(0, int(std::floor(pr.top())) - 1), y1 = std::min(bm.image.height() - 1, int(std::ceil(pr.bottom())) + 1);
    for (int y = y0; y <= y1; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(bm.image.scanLine(y));
        for (int x = x0; x <= x1; ++x) {
            const QPointF local = bm.toLocal(QPointF(x + 0.5, y + 0.5));
            const double c = std::clamp(cov(local), 0.0, 1.0);
            if (c >= 1.0)
                continue;
            QRgb before = 0;
            if (!snapshot.isNull()) {
                const QPointF sp = snapshot.toPixel(local);
                const int sx = int(std::floor(sp.x())), sy = int(std::floor(sp.y()));
                if (sx >= 0 && sy >= 0 && sx < snapshot.image.width() && sy < snapshot.image.height())
                    before = reinterpret_cast<const QRgb *>(snapshot.image.constScanLine(sy))[sx];
            }
            const QRgb cur = row[x];
            auto lerp = [c](int a, int b) { return int(std::lround(a + (b - a) * c)); };
            row[x] = qRgba(lerp(qRed(before), qRed(cur)), lerp(qGreen(before), qGreen(cur)),
                lerp(qBlue(before), qBlue(cur)), lerp(qAlpha(before), qAlpha(cur)));
        }
    }
}

void PencilTool::redrawBitmap()
{
    m_edit.restoreBitmap();
    const QVector<StrokePoint> pts = effectivePoints();
    for (int i = 0; i < pts.size(); ++i) {
        if (i == 0)
            drawBitmapSegment(pts[0], pts[0], true);
        else
            drawBitmapSegment(pts[i - 1], pts[i], false);
    }
    m_edit.wrote(std::exchange(m_changed, QRectF()));
    m_edit.touch(); // What was there before is gone too: repaint it all
}

VectorStroke PencilTool::makeStroke(const QVector<StrokePoint> &localPoints) const
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.color = strokeColor();
    const double scale = m_edit.isActive() ? std::max(1e-6, m_edit.stageScale()) : 1.0;
    s.width = float(m_settings.size / scale);
    s.minWidth = float(m_settings.pressureSize ? s.width * m_settings.minSizeRatio : s.width);
    s.cap = capFromIndex(m_settings.cap);
    s.join = joinFromIndex(m_settings.join);
    s.points = localPoints;
    return s;
}

bool PencilTool::mergeWithExisting(ArtContent &art, VectorStroke &stroke)
{
    if (!m_settings.lineBuilding || stroke.points.size() < 2)
        return false;
    const double viewScale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    const double tol = 4.0 / viewScale / std::max(1e-6, m_edit.stageScale());
    const QPointF start = stroke.points.first().pos;
    for (int i = int(art.strokes.size()) - 1; i >= 0; --i) {
        VectorStroke &ex = art.strokes[i];
        if (ex.type != StrokeType::Pencil || ex.closed || ex.points.size() < 2
            || ex.color != stroke.color || std::abs(ex.width - stroke.width) > 1e-3f)
            continue;
        if (QLineF(ex.points.last().pos, start).length() <= tol) {
            // Append after the existing end.
        } else if (QLineF(ex.points.first().pos, start).length() <= tol) {
            std::reverse(ex.points.begin(), ex.points.end());
        } else {
            continue;
        }
        ex.points.removeLast();
        ex.points += stroke.points;
        return true;
    }
    return false;
}

void PencilTool::finishVector()
{
    QVector<StrokePoint> stage = effectivePoints();
    if (stage.isEmpty()) {
        m_edit.cancel();
        return;
    }
    const bool straight = m_straight || !m_shape.isEmpty();
    QVector<StrokePoint> local;
    local.reserve(stage.size());
    for (const StrokePoint &p : stage) {
        StrokePoint q = p;
        q.pos = m_edit.toLocal(p.pos);
        local.push_back(q);
    }
    if (!straight) {
        local = geom::smoothPoints(local, m_settings.smoothing, 2);
        local = geom::simplifyPoints(local, 0.15 / std::max(0.05, m_edit.stageScale()));
    }
    {
        geom::MagnetSettings magnet;
        magnet.snapEnds = m_settings.snapEnds;
        magnet.snapRadius = m_settings.snapRadius;
        magnet.postCorrection = m_settings.postCorrection && !straight;
        magnet.correctionStrength = m_settings.postStrength;
        if (magnet.snapEnds || magnet.postCorrection)
            geom::applyMagnet(local, m_edit.art().strokes, magnet,
                canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0, m_edit.stageScale());
    }

    ArtContent &art = m_edit.art();
    const auto &mirrors = m_copies;
    VectorStroke stroke = makeStroke(local);
    if (!m_shape.isEmpty()) {
        stroke.smooth = false;
        if (m_hold.isClosed() && local.size() > 3) {
            stroke.closed = true;
            if (QLineF(local.first().pos, local.last().pos).length() < 1e-6)
                stroke.points.removeLast();
        }
    }
    if (!stroke.closed && mirrors.isEmpty() && !m_settings.drawBehind && mergeWithExisting(art, stroke)) {
        m_edit.commit(tr("Pencil Line"));
        return;
    }
    QVector<VectorStroke> strokes { stroke };
    for (const QTransform &m : mirrors) {
        const QTransform localMirror = m_edit.localToStage() * m * m_edit.stageToLocal();
        VectorStroke copy = geom::transformedStroke(stroke, localMirror);
        copy.uid = newUid();
        strokes.push_back(copy);
    }
    if (m_settings.drawBehind)
        art.strokes = strokes + art.strokes;
    else
        art.strokes += strokes;
    m_edit.commit(tr("Pencil Line"));
}

std::optional<StrokeLead> PencilTool::strokeLead() const
{
    if (!m_active || m_straight || !m_shape.isEmpty() || m_stagePoints.isEmpty() || m_edit.isMaskEdit()
        || m_overflow.restrict || m_stabilizer.mode() == Stabilizer::Mode::PullString)
        return std::nullopt;
    const StrokePoint &tip = m_stagePoints.last();
    const double factor = m_settings.pressureSize
        ? m_settings.minSizeRatio + (1 - m_settings.minSizeRatio) * std::clamp(double(tip.pressure), 0.0, 1.0)
        : 1.0;
    return StrokeLead { tip.pos, m_settings.size * factor, document()->scene().palettes.colorOf(strokeColor()) };
}

std::optional<QRectF> PencilTool::overlayArea(const CanvasView &view) const
{
    if (!m_active || m_bitmap)
        return QRectF();
    if (m_straight || !m_shape.isEmpty() || !m_copies.isEmpty())
        return std::nullopt;
    // The line only changes at its end.
    QPolygonF tail;
    for (qsizetype i = std::max<qsizetype>(0, m_stagePoints.size() - 8); i < m_stagePoints.size(); ++i)
        tail << m_stagePoints[i].pos;
    const double pad = m_settings.size + 2;
    return view.stageToView().mapRect(tail.boundingRect().adjusted(-pad, -pad, pad, pad));
}

void PencilTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || m_bitmap)
        return;
    const QVector<StrokePoint> pts = effectivePoints();
    if (pts.isEmpty())
        return;
    VectorStroke s;
    s.type = StrokeType::Pencil;
    s.width = float(m_settings.size);
    s.minWidth = float(m_settings.pressureSize ? m_settings.size * m_settings.minSizeRatio
                                               : m_settings.size);
    s.cap = capFromIndex(m_settings.cap);
    s.join = joinFromIndex(m_settings.join);
    s.points = pts;
    const QColor c = document()->scene().palettes.colorOf(strokeColor());
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.setTransform(view.stageToView(), true);
    const QPainterPath outline = geom::strokeOutline(s);
    p.drawPath(outline);
    for (const QTransform &m : m_copies)
        p.drawPath(m.map(outline));
    p.restore();
}

void PencilTool::notifyOptions()
{
    if (!m_notifyTimer) {
        m_notifyTimer = new QTimer(this);
        m_notifyTimer->setSingleShot(true);
        m_notifyTimer->setInterval(300);
        connect(m_notifyTimer, &QTimer::timeout, this, &PencilTool::optionsChanged);
    }
    m_notifyTimer->start();
}

QWidget *PencilTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    const QVector<PresetBar::Preset> builtins = {
        { tr("Fine Liner"),
            { { "size", 1.5 }, { "minSizeRatio", 0.5 }, { "pressureSize", true }, { "cap", 0 },
                { "join", 0 }, { "smoothing", 0.4 }, { "stabilizerMode", 1 },
                { "stabilizerAmount", 0.3 }, { "lineBuilding", true } } },
        { tr("Inking"),
            { { "size", 4.0 }, { "minSizeRatio", 0.1 }, { "pressureSize", true }, { "cap", 0 },
                { "join", 0 }, { "smoothing", 0.5 }, { "stabilizerMode", 2 },
                { "stabilizerAmount", 0.35 }, { "lineBuilding", false } } },
        { tr("Sketch"),
            { { "size", 2.5 }, { "minSizeRatio", 0.25 }, { "pressureSize", true }, { "cap", 0 },
                { "join", 0 }, { "smoothing", 0.1 }, { "stabilizerMode", 0 },
                { "stabilizerAmount", 0.0 }, { "lineBuilding", false } } },
    };
    auto *bar = new PresetBar(
        id(), [this]() { return toVariant(); }, builtins, f);
    connect(bar, &PresetBar::presetChosen, this, [this](const QVariantMap &m) {
        fromVariant(m);
        // Rebuild the form after the sender's slot has returned.
        QTimer::singleShot(0, this, [this]() { emit optionsChanged(); });
    });
    f->addFullWidthWidget(bar);

    f->addSlider(
        tr("Size"), 0.1, 100, m_settings.size, 1,
        [this](double v) {
            m_settings.size = v;
            notifyOptions();
            requestRepaint();
        },
        tr(" px"));
    f->addCheck(tr("Pen pressure controls size"), m_settings.pressureSize,
        [this](bool v) { m_settings.pressureSize = v; notifyOptions(); });
    f->addCombo(tr("Stabilizer"), { tr("Off"), tr("Average"), tr("Pull String") },
        m_settings.stabilizerMode, [this](int i) { m_settings.stabilizerMode = i; notifyOptions(); });
    f->addSlider(
        tr("Strength"), 0, 100, m_settings.stabilizerAmount * 100, 0,
        [this](double v) { m_settings.stabilizerAmount = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addCheck(
        tr("Hold to shape"), m_settings.smartShape,
        [this](bool on) { m_settings.smartShape = on; notifyOptions(); },
        tr("Keep the pen still at the end of a stroke for a clean line, arc, ellipse or polygon."));

    f->addSection(tr("More"), true);
    f->addSlider(
        tr("Hold time"), 0.2, 2.0, holdshape::holdTimeMs() / 1000.0, 2,
        [](double v) { holdshape::setHoldTimeMs(int(v * 1000)); }, tr(" s"));
    f->addSlider(
        tr("Min size"), 0, 100, m_settings.minSizeRatio * 100, 0,
        [this](double v) { m_settings.minSizeRatio = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addCombo(tr("Cap"), { tr("Round"), tr("Flat"), tr("Square") }, m_settings.cap,
        [this](int i) { m_settings.cap = i; notifyOptions(); });
    f->addCombo(tr("Join"), { tr("Round"), tr("Miter"), tr("Bevel") }, m_settings.join,
        [this](int i) { m_settings.join = i; notifyOptions(); });
    f->addSlider(
        tr("Smooth stroke"), 0, 100, m_settings.smoothing * 100, 0,
        [this](double v) { m_settings.smoothing = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addCheck(
        tr("Line building"), m_settings.lineBuilding,
        [this](bool v) { m_settings.lineBuilding = v; notifyOptions(); },
        tr("A line that starts at the end of a pencil line of the same colour continues it."));
    f->addCheck(
        tr("Draw behind"), m_settings.drawBehind, [this](bool v) { m_settings.drawBehind = v; notifyOptions(); },
        tr("New strokes go under the existing art of the layer."));
    f->addCheck(
        tr("Stay inside lines"), m_settings.stayInside,
        [this](bool v) { m_settings.stayInside = v; notifyOptions(); },
        tr("Bitmap art: paint only inside the closed area under the start of the stroke."));
    f->addCombo(tr("Lines from"), { tr("Reference layers"), tr("Other visible layers") },
        m_settings.stayInsideRefer, [this](int i) { m_settings.stayInsideRefer = i; notifyOptions(); });
    f->addCheck(tr("Snap ends to lines"), m_settings.snapEnds,
        [this](bool v) { m_settings.snapEnds = v; notifyOptions(); },
        tr("Vector art: the start and end of the stroke snap to the nearest point of nearby "
           "strokes of the same art layer."));
    f->addSlider(
        tr("Snap radius"), 1, 60, m_settings.snapRadius, 0,
        [this](double v) { m_settings.snapRadius = v; notifyOptions(); }, tr(" px"));
    f->addCheck(tr("Post correction"), m_settings.postCorrection,
        [this](bool v) { m_settings.postCorrection = v; notifyOptions(); },
        tr("Vector art: simplify and smooth the finished stroke."));
    f->addSlider(
        tr("Correction strength"), 0, 100, m_settings.postStrength * 100, 0,
        [this](double v) { m_settings.postStrength = v / 100.0; notifyOptions(); }, tr(" %"));
    f->addCombo(tr("Trace line"),
        { tr("Off"), tr("Red (highlight)"), tr("Blue (shadow)"), tr("Green (secondary)") },
        m_settings.traceLine, [this](int i) { setTraceLine(i); });
    f->addStretch();
    return f;
}

QWidget *PencilTool::createOptionsBar(QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    auto *size = new BarSlider(tr("Size"), 0.1, 100, m_settings.size, 1, tr(" px"), 2.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) {
        m_settings.size = v;
        notifyOptions();
        requestRepaint();
    });
    h->addWidget(size);
    auto *pressure = makeBarButton(
        QStringLiteral("shell/pressure"), tr("Pen pressure controls width"), true, w);
    pressure->setChecked(m_settings.pressureSize);
    connect(pressure, &QToolButton::toggled, this,
        [this](bool on) { m_settings.pressureSize = on; notifyOptions(); });
    h->addWidget(pressure);
    h->addWidget(makeBarSeparator(w));
    auto *strength = new BarSlider(
        tr("Strength"), 0, 100, m_settings.stabilizerAmount * 100, 0, tr(" %"), 1.0, w);
    strength->setEnabled(m_settings.stabilizerMode != 0);
    connect(strength, &BarSlider::valueChanged, this,
        [this](double v) { m_settings.stabilizerAmount = v / 100.0; notifyOptions(); });
    h->addWidget(makeBarCombo(
        tr("Stabilizer"), { tr("Off"), tr("Average"), tr("Pull String") }, m_settings.stabilizerMode,
        [this, strength](int i) {
            m_settings.stabilizerMode = i;
            notifyOptions();
            strength->setEnabled(i != 0);
        },
        nullptr, w));
    h->addWidget(strength);
    h->addWidget(makeBarSeparator(w));
    {
        auto *stay = makeBarButton(QStringLiteral("actions/check"),
            tr("Stay inside lines (anti-overflow)"), true, w);
        stay->setChecked(m_settings.stayInside);
        connect(stay, &QToolButton::toggled, this,
            [this](bool on) { m_settings.stayInside = on; notifyOptions(); });
        h->addWidget(stay);
        h->addWidget(makeBarCombo(tr("Lines from"), { tr("Reference"), tr("Other layers") },
            m_settings.stayInsideRefer,
            [this](int i) { m_settings.stayInsideRefer = i; notifyOptions(); }, nullptr, w));
    }
    h->addWidget(makeBarSeparator(w));
    {
        auto *snap = makeBarButton(QStringLiteral("tools/close-gap"),
            tr("Snap ends to lines (vector magnet)"), true, w);
        snap->setChecked(m_settings.snapEnds);
        connect(snap, &QToolButton::toggled, this,
            [this](bool on) { m_settings.snapEnds = on; notifyOptions(); });
        h->addWidget(snap);
        auto *post = makeBarButton(QStringLiteral("tools/smooth-editor"),
            tr("Post correction (simplify and smooth)"), true, w);
        post->setChecked(m_settings.postCorrection);
        connect(post, &QToolButton::toggled, this,
            [this](bool on) { m_settings.postCorrection = on; notifyOptions(); });
        h->addWidget(post);
    }
    h->addWidget(makeBarSeparator(w));
    h->addWidget(makeBarCombo(
        tr("Trace"), { tr("Off"), tr("Red"), tr("Blue"), tr("Green") }, m_settings.traceLine,
        [this](int i) { setTraceLine(i); }, nullptr, w));
    return w;
}

void PencilTool::saveSettings(QSettings &s) const
{
    const QVariantMap m = toVariant();
    for (auto it = m.begin(); it != m.end(); ++it)
        s.setValue(it.key(), it.value());
}

void PencilTool::loadSettings(QSettings &s)
{
    QVariantMap m;
    for (const QString &k : s.childKeys())
        m[k] = s.value(k);
    fromVariant(m);
}

} // namespace wp
