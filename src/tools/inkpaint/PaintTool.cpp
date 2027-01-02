#include "tools/inkpaint/PaintTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "tools/inkpaint/OnionSkinSample.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineF>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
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
} // namespace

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
    connect(&m_preview, &FillPreview::changed, this, [this]() { requestRepaint(); });
    m_notify.setSingleShot(true);
    m_notify.setInterval(300);
    connect(&m_notify, &QTimer::timeout, this, &Tool::optionsChanged);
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

fillops::FillSettings PaintTool::fillSettings() const
{
    const PaintSettings &st = settings();
    fillops::FillSettings f;
    f.mode = m_mode;
    f.color = document() ? document()->currentColor() : 0;
    f.gapStage = st.gapPixels() / viewScale(); // View pixels -> stage units
    f.tolerance = st.tolerance;
    f.region.darkest = st.darkest;
    f.region.similar = st.extent == 1;
    f.region.outside = st.extent == 2;
    if (document() && st.extent != 0) {
        const auto &scene = document()->scene();
        f.frame = scene.cameraMatrixAt(document()->currentFrame())
                      .map(QPolygonF(QRectF(
                          -scene.width / 2., -scene.height / 2., scene.width, scene.height)));
    }
    f.refer = fillops::Refer(std::clamp(st.referTo, 0, 2));
    f.areaScale = st.areaScale;
    f.narrow = st.narrow;
    f.recolourTolStage = 1.5 / viewScale();
    f.recolourStrokes = !f.region.outside && (m_mode == Mode::Paint || m_mode == Mode::Repaint);
    return f;
}

void PaintTool::changed()
{
    m_notify.start();
}

fillops::AsyncQueue::Work PaintTool::prepareWork(const Op &op, std::shared_ptr<bool> ok)
{
    Document *doc = document();
    if (!doc)
        return {};
    if (doc->editingMask()) {
        showMessage(tr("The paint tools do not work on a layer mask."));
        return {};
    }
    QString why;
    const fillops::FillSettings fs = fillSettings();
    const bool refer = fs.refer != fillops::Refer::Editing;
    // A zone can be filled on an empty cell when the lines come from other layers.
    const QVector<fillops::TargetInfo> targets
        = fillops::rangeTargets(*doc, settings().effectiveApplyTo(), refer, &why);
    if (targets.isEmpty()) {
        showMessage(why.isEmpty() ? tr("There is no drawing in this cell.") : why);
        return {};
    }
    Layer *layer = doc->currentLayer();
    if (const SubLayerDef *subDef = layer->subLayer(doc->currentSubLayer());
        subDef && (!subDef->visible || subDef->locked)) {
        showMessage(subDef->visible ? tr("The sub-layer \"%1\" is locked.").arg(subDef->name)
                                    : tr("The sub-layer \"%1\" is hidden.").arg(subDef->name));
        return {};
    }
    const QString text = name();
    std::shared_ptr<fillops::PreparedFill> job
        = fillops::prepareFill(*doc, targets, fs.refer, text);
    QPointer<Document> docPtr(doc);
    QPointer<PaintTool> self(this);
    return [job, op, docPtr, self, ok]() -> fillops::AsyncQueue::Apply {
        auto outcome = std::make_shared<fillops::FillOutcome>(fillops::runPrepared(*job, op));
        return [job, outcome, docPtr, self, ok]() {
            if (!docPtr)
                return;
            QString why;
            const bool done = fillops::commitFill(*docPtr, *job, *outcome, &why);
            if (ok)
                *ok = done;
            if (!self)
                return;
            if (!done) {
                self->showMessage(why);
                return;
            }
            const paintops::Result &total = outcome->total;
            QString msg;
            if (total.created)
                msg = tr("Painted %n area(s)", nullptr, total.created);
            else if (total.recoloured)
                msg = tr("Repainted %n area(s)", nullptr, total.recoloured);
            else
                msg = tr("Removed %n area(s)", nullptr, total.removed);
            if (total.protectedSkipped)
                msg += tr(" (%n protected skipped)", nullptr, total.protectedSkipped);
            self->showMessage(msg, 1500);
        };
    };
}

fillops::AsyncQueue::Work PaintTool::prepareOnionPickWork(
    const QPointF &stage, std::shared_ptr<bool> ok)
{
    Document *doc = document();
    if (!doc)
        return {};
    if (doc->editingMask()) {
        showMessage(tr("The paint tools do not work on a layer mask."));
        return {};
    }
    QString why;
    fillops::FillSettings fs = fillSettings();
    const bool refer = fs.refer != fillops::Refer::Editing;
    const QVector<fillops::TargetInfo> targets
        = fillops::rangeTargets(*doc, settings().effectiveApplyTo(), refer, &why);
    if (targets.isEmpty()) {
        showMessage(why.isEmpty() ? tr("There is no drawing in this cell.") : why);
        return {};
    }
    Layer *layer = doc->currentLayer();
    if (const SubLayerDef *subDef = layer->subLayer(doc->currentSubLayer());
        subDef && (!subDef->visible || subDef->locked)) {
        showMessage(subDef->visible ? tr("The sub-layer \"%1\" is locked.").arg(subDef->name)
                                    : tr("The sub-layer \"%1\" is hidden.").arg(subDef->name));
        return {};
    }
    if (!doc->onionSkin().enabled) {
        showMessage(tr("Onion skin is off."));
        return {};
    }
    const bool referAll = settings().referTo == 1;
    const onionskin::Sample picked
        = onionskin::sampleFillColor(*doc, stage, referAll, viewScale(), false);
    if (!picked.valid) {
        showMessage(tr("No fill colour under this point in the onion skins."));
        return {};
    }

    const QString text = tr("%1 (Onion Skin)").arg(name());
    std::shared_ptr<fillops::PreparedFill> job
        = fillops::prepareFill(*doc, targets, fs.refer, text);

    const bool needNewSwatch = (picked.id == 0);
    const ColorId effectiveId = needNewSwatch ? newUid() : picked.id;
    fs.color = effectiveId;
    if (needNewSwatch) {
        // Inject the pending swatch into the worker's palette copy so runPrepared
        // computes the fill without mutating the document unless the fill succeeds.
        if (job->ctx.palettes.palettes.isEmpty()) {
            Palette p;
            p.uid = newUid();
            p.name = tr("Palette");
            job->ctx.palettes.palettes.push_back(p);
        }
        Swatch sw;
        sw.id = effectiveId;
        sw.name = tr("Onion %1").arg(picked.color.name());
        sw.color = picked.color;
        job->ctx.palettes.palettes.first().swatches.push_back(sw);
    }

    const Op op = [stage, fs](
                      Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
        return fillops::fillAt(d, t, c, stage, fs);
    };

    QPointer<Document> docPtr(doc);
    QPointer<PaintTool> self(this);
    const QColor pickedColor = picked.color;
    return [job, op, docPtr, self, ok, needNewSwatch, effectiveId, pickedColor, text]()
        -> fillops::AsyncQueue::Apply {
        auto outcome = std::make_shared<fillops::FillOutcome>(fillops::runPrepared(*job, op));
        return [job, outcome, docPtr, self, ok, needNewSwatch, effectiveId, pickedColor, text]() {
            if (!docPtr)
                return;
            if (outcome->changed.isEmpty()) {
                if (ok)
                    *ok = false;
                if (self)
                    self->showMessage(
                        outcome->error.isEmpty() ? tr("Nothing to change here.") : outcome->error);
                return;
            }
            if (docPtr->editSerial() != job->editSerial) {
                if (ok)
                    *ok = false;
                if (self)
                    self->showMessage(tr("The drawing changed while the fill was running; the "
                                         "fill was dropped."));
                return;
            }

            bool done = false;
            QString why;
            if (needNewSwatch) {
                docPtr->beginMacro(text);
                docPtr->modifyPalettes(tr("Add Swatch"), [&](PaletteList &list) {
                    if (list.palettes.isEmpty()) {
                        Palette p;
                        p.uid = newUid();
                        p.name = tr("Palette");
                        list.palettes.push_back(p);
                    }
                    Swatch sw;
                    sw.id = effectiveId;
                    sw.name = tr("Onion %1").arg(pickedColor.name());
                    sw.color = pickedColor;
                    list.palettes.first().swatches.push_back(sw);
                });
                job->editSerial = docPtr->editSerial();
                done = fillops::commitFill(*docPtr, *job, *outcome, &why);
                docPtr->endMacro();
            } else {
                done = fillops::commitFill(*docPtr, *job, *outcome, &why);
            }
            if (ok)
                *ok = done;
            if (done)
                docPtr->setCurrentColor(effectiveId);
            if (!self)
                return;
            if (!done) {
                self->showMessage(why);
                return;
            }
            const paintops::Result &total = outcome->total;
            QString msg = total.created ? tr("Painted %n area(s) from onion skin", nullptr, total.created)
                                        : tr("Repainted %n area(s) from onion skin", nullptr, total.recoloured);
            if (total.protectedSkipped)
                msg += tr(" (%n protected skipped)", nullptr, total.protectedSkipped);
            self->showMessage(msg, 1500);
        };
    };
}

bool PaintTool::run(const Op &op, bool async)
{
    auto ok = std::make_shared<bool>(false);
    if (!async) {
        const fillops::AsyncQueue::Work work = prepareWork(op, ok);
        if (!work)
            return false;
        const fillops::AsyncQueue::Apply apply = work();
        if (apply)
            apply();
        return *ok;
    }
    QPointer<PaintTool> self(this);
    const bool queued = fillops::AsyncQueue::instance().submit(
        [self, op]() -> fillops::AsyncQueue::Work {
            return self ? self->prepareWork(op, nullptr) : fillops::AsyncQueue::Work();
        });
    if (!queued)
        showMessage(tr("Too many fills are waiting; wait a moment."));
    return queued;
}

bool PaintTool::runOnionPick(const QPointF &stage, bool async)
{
    auto ok = std::make_shared<bool>(false);
    if (!async) {
        const fillops::AsyncQueue::Work work = prepareOnionPickWork(stage, ok);
        if (!work)
            return false;
        const fillops::AsyncQueue::Apply apply = work();
        if (apply)
            apply();
        return *ok;
    }
    QPointer<PaintTool> self(this);
    const bool queued = fillops::AsyncQueue::instance().submit(
        [self, stage]() -> fillops::AsyncQueue::Work {
            return self ? self->prepareOnionPickWork(stage, nullptr) : fillops::AsyncQueue::Work();
        });
    if (!queued)
        showMessage(tr("Too many fills are waiting; wait a moment."));
    return queued;
}

bool PaintTool::applyAt(const QPointF &stage)
{
    if (settings().onionSkinColour && m_mode != Mode::Unpaint)
        return runOnionPick(stage, false);
    const fillops::FillSettings fs = fillSettings();
    return run(
        [stage, fs](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            return fillops::fillAt(d, t, c, stage, fs);
        },
        false);
}

bool PaintTool::applyAtAsync(const QPointF &stage)
{
    if (settings().onionSkinColour && m_mode != Mode::Unpaint)
        return runOnionPick(stage, true);
    const fillops::FillSettings fs = fillSettings();
    return run(
        [stage, fs](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            return fillops::fillAt(d, t, c, stage, fs);
        },
        true);
}

bool PaintTool::applyLasso(const QVector<QPointF> &stagePoints)
{
    const fillops::FillSettings fs = fillSettings();
    return run(
        [stagePoints, fs](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            return fillops::fillLasso(d, t, c, stagePoints, fs);
        },
        false);
}

bool PaintTool::applyLassoAsync(const QVector<QPointF> &stagePoints)
{
    const fillops::FillSettings fs = fillSettings();
    return run(
        [stagePoints, fs](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            return fillops::fillLasso(d, t, c, stagePoints, fs);
        },
        true);
}

bool PaintTool::applyShape(const QVector<QPointF> &stagePoints, bool async)
{
    Document *doc = document();
    if (!doc || stagePoints.size() < 3)
        return false;
    const Mode mode = m_mode;
    const ColorId color = doc->currentColor();
    return run(
        [stagePoints, mode, color](
            Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            paintops::Result result;
            // Like a click: pixels stay on the layer in use, vector areas go to Colour.
            const bool bitmap = t.mode == ArtMode::Bitmap;
            const ArtLayer layer = bitmap ? t.art : paintops::fillTargetLayer(t.art);
            ArtContent &art = t.subLayer ? d.subArt[t.subLayer] : d.layer(layer);
            QPainterPath path;
            path.addPolygon(t.toLocal.map(QPolygonF(stagePoints)));
            path.closeSubpath();
            if (bitmap) {
                const BitmapCanvas before = art.bitmap;
                paintops::paintPathIntoBitmap(
                    art, path, c.palettes.colorOf(color), mode == Mode::Unpaint);
                // Lines stay on top of a fill; so does paint when only filling gaps.
                if (mode != Mode::Unpaint && !before.isNull()
                    && (mode == Mode::PaintUnpainted || t.art == ArtLayer::Line)) {
                    QPainter p(&art.bitmap.edit());
                    p.drawImage((before.origin - art.bitmap.origin) / art.bitmap.scale, before.image());
                }
            } else if (mode == Mode::Unpaint) {
                for (int i = int(art.fills.size()) - 1; i >= 0; --i) {
                    art.fills[i].path = art.fills[i].path.subtracted(path);
                    if (art.fills[i].path.isEmpty())
                        art.fills.remove(i);
                }
                result.removed = 1;
                return result;
            } else {
                FillRegion f;
                f.uid = newUid();
                f.color = color;
                f.path = path;
                if (mode == Mode::PaintUnpainted) {
                    for (const FillRegion &other : std::as_const(art.fills))
                        f.path = f.path.subtracted(other.path);
                    if (f.path.isEmpty())
                        return result;
                }
                art.fills.push_back(f);
            }
            if (mode == Mode::Unpaint)
                result.removed = 1;
            else
                result.created = 1;
            return result;
        },
        async);
}

bool PaintTool::fillAllAreas(bool async)
{
    Document *doc = document();
    if (!doc)
        return false;
    const QRectF all = doc->scene().cameraRect().adjusted(-4, -4, 4, 4);
    const QVector<QPointF> around { all.topLeft(), all.topRight(), all.bottomRight(),
        all.bottomLeft() };
    fillops::FillSettings fs = fillSettings();
    fs.mode = Mode::PaintUnpainted;
    return run(
        [around, fs](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            return fillops::fillLasso(d, t, c, around, fs);
        },
        async);
}

void PaintTool::hover(const ToolEvent &e)
{
    m_hover = e.stagePos;
    if (!m_polygon.isEmpty()) {
        requestRepaint();
        return;
    }
    if (!settings().preview || settings().onionSkinColour || fillBusy()) {
        m_preview.clear();
        return;
    }
    auto fs = fillSettings();
    fs.region.helpers = std::make_shared<QVector<QLineF>>();
    const QPointF stage = e.stagePos;
    m_preview.request(
        document(), stage, fs.refer,
        [stage, fs](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
            return fillops::fillAt(d, t, c, stage, fs);
        },
        fs.region.helpers, m_active && settings().drag == 3);
}

void PaintTool::finishPolygon()
{
    const QVector<QPointF> corners = m_polygon;
    m_polygon.clear();
    requestRepaint();
    if (corners.size() >= 3)
        applyShape(corners, true);
}

void PaintTool::doubleClick(const ToolEvent &)
{
    finishPolygon();
}

bool PaintTool::wantsKey(const QKeyEvent *e) const
{
    return !m_polygon.isEmpty()
        && (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter
            || e->key() == Qt::Key_Backspace);
}

bool PaintTool::keyPress(QKeyEvent *e)
{
    if (!wantsKey(e))
        return false;
    if (e->key() == Qt::Key_Escape)
        m_polygon.clear();
    else if (e->key() == Qt::Key_Backspace)
        m_polygon.removeLast();
    else
        finishPolygon();
    requestRepaint();
    return true;
}

void PaintTool::deactivate()
{
    m_preview.clear();
    m_polygon.clear();
}

void PaintTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_preview.clear();
    if (settings().drag == 2) {
        // Corner by corner; the first corner closes the shape.
        if (m_polygon.size() >= 3
            && QLineF(m_polygon.first(), e.stagePos).length() * viewScale() < 8) {
            finishPolygon();
            return;
        }
        if (m_polygon.isEmpty())
            showMessage(tr("Click the corners. Click the first one or press Enter to fill."));
        m_polygon.push_back(e.stagePos);
        m_hover = e.stagePos;
        requestRepaint();
        return;
    }
    m_active = true;
    m_pressView = m_lastView = e.viewPos;
    m_pressStage = e.stagePos;
    m_startTolerance = settings().tolerance;
    m_dragLength = 0;
    m_lasso = { e.stagePos };
}

void PaintTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    if (settings().drag == 3) {
        settings().tolerance
            = std::clamp(m_startTolerance + qRound(e.viewPos.x() - m_pressView.x()), 0, 255);
        ToolEvent seed = e;
        seed.stagePos = m_pressStage;
        hover(seed);
        requestRepaint();
        return;
    }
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
    m_preview.clear();
    const bool isLasso = m_lasso.size() > 2 && m_dragLength >= kLassoStartPx;
    QVector<QPointF> lasso = m_lasso;
    m_lasso.clear();
    requestRepaint();
    if (isLasso) {
        if (lasso.last() != e.stagePos)
            lasso.push_back(e.stagePos);
        if (settings().drag == 1 && m_mode != Mode::Repaint)
            applyShape(lasso, true);
        else
            applyLassoAsync(lasso);
    } else {
        applyAtAsync(m_pressStage);
    }
}

void PaintTool::cancel()
{
    fillops::AsyncQueue::instance().cancelAll();
    m_preview.clear();
    m_polygon.clear();
    if (m_active) {
        m_active = false;
        m_lasso.clear();
        requestRepaint();
    }
}

void PaintTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_preview.image().isNull() && (!m_active || settings().drag == 3) && m_polygon.isEmpty()) {
        p.save();
        p.setOpacity(0.55);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(view.stageToView(), true);
        p.drawImage(m_preview.origin(), m_preview.image());
        p.setOpacity(1.);
        QPen pen(Theme::colors().accent, 3, Qt::SolidLine, Qt::RoundCap);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.drawLines(m_preview.helpers());
        p.restore();
    }
    if (m_active && settings().drag == 3) {
        p.save();
        const auto &theme = Theme::colors();
        const auto label = tr("Tolerance %1").arg(settings().tolerance);
        const QFontMetricsF fm(p.font());
        const QSizeF size(fm.horizontalAdvance(label) + kit::px(16), fm.height() + kit::px(8));
        QRectF box(m_pressView + QPointF(kit::px(12), -kit::px(12) - size.height()), size);
        if (box.right() > view.width())
            box.moveRight(m_pressView.x() - kit::px(12));
        if (box.top() < 0)
            box.moveTop(m_pressView.y() + kit::px(12));
        p.setPen(theme.border);
        p.setBrush(theme.panel);
        p.drawRoundedRect(box, kit::px(4), kit::px(4));
        p.setPen(theme.text);
        p.drawText(box, Qt::AlignCenter, label);
        p.restore();
    }
    QVector<QPointF> outline = m_polygon;
    if (!outline.isEmpty())
        outline.push_back(m_hover);
    else if (m_active)
        outline = m_lasso;
    if (outline.size() < 2)
        return;
    QPolygonF poly;
    for (const QPointF &s : std::as_const(outline))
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
    h->addWidget(makeBarSeparator(w));
    h->addWidget(makeBarCombo(tr("Refer to"), referNames(), s.referTo,
        [this](int i) {
            settings().referTo = std::clamp(i, 0, 2);
            changed();
        },
        nullptr, w));
    auto *area = new BarSlider(tr("Area"), -10, 10, s.areaScale, 0, tr(" px"), 1.0, w);
    area->setToolTip(tr("Area scaling: grow (+) or shrink (-) the fill under the lines"));
    connect(area, &BarSlider::valueChanged, this, [this](double v) {
        settings().areaScale = int(v);
        changed();
    });
    h->addWidget(area);
    auto *narrow = new BarSlider(tr("Narrow"), 0, 20, s.narrow, 0, tr(" px"), 1.0, w);
    narrow->setToolTip(tr("Also fill gaps narrower than this (bitmap)"));
    connect(narrow, &BarSlider::valueChanged, this, [this](double v) {
        settings().narrow = int(v);
        changed();
    });
    h->addWidget(narrow);
    h->addWidget(makeBarCombo(tr("Apply to"), applyNames(),
        s.allDrawings ? 2 : s.applyTo,
        [this](int i) {
            settings().applyTo = std::clamp(i, 0, 2);
            settings().allDrawings = i == 2;
            changed();
        },
        nullptr, w));
    if (m_mode != Mode::Unpaint) {
        h->addWidget(makeBarSeparator(w));
        auto *onion = new QCheckBox(tr("Onion skin"), w);
        onion->setChecked(s.onionSkinColour);
        onion->setToolTip(
            tr("Pick the fill colour from the visible onion skin at the click point"));
        connect(onion, &QCheckBox::toggled, this, [this](bool v) {
            settings().onionSkinColour = v;
            changed();
        });
        h->addWidget(onion);
    }
    return w;
}

QWidget *PaintTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    PaintSettings &s = settings();
    f->addCombo(tr("Fill"), { tr("Connected area"), tr("All similar colours"), tr("Outside") },
        s.extent, [&s](int i) { s.extent = i; });
    f->addCheck(tr("Stop at the darkest pixels"), s.darkest, [&s](bool on) { s.darkest = on; });
    f->addCombo(tr("Close gap"),
        { tr("None"), tr("Small (3)"), tr("Medium (6)"), tr("Large (12)"), tr("Custom") },
        s.gapIndex, [f](int i) {
            settings().gapIndex = i;
            if (auto *sl = f->findChild<SliderSpin *>())
                sl->setEnabled(i == 4);
        });
    SliderSpin *custom = f->addSlider(
        tr("Gap size"), 1, 60, s.customGap, 0, [&s](double v) { s.customGap = v; }, tr(" px"));
    custom->setEnabled(s.gapIndex == 4);
    f->addCombo(tr("Refer to"), referNames(), s.referTo, [this](int i) {
        settings().referTo = std::clamp(i, 0, 2);
        changed();
    });
    if (m_mode != Mode::Repaint)
        f->addCombo(tr("Drag"), { tr("Areas"), tr("Shape"), tr("Polygon"), tr("Tolerance") },
            s.drag, [this](int i) {
                settings().drag = i;
                m_polygon.clear();
                requestRepaint();
            });
    f->addCombo(tr("Apply to"), applyNames(), s.allDrawings ? 2 : s.applyTo, [this](int i) {
        settings().applyTo = std::clamp(i, 0, 2);
        settings().allDrawings = i == 2;
        changed();
    });
    f->addCheck(
        tr("Show what a click fills"), s.preview,
        [this](bool v) {
            settings().preview = v;
            if (!v)
                m_preview.clear();
        },
        tr("Rest the pointer over an area to see it filled before clicking."));
    if (m_mode == Mode::Paint || m_mode == Mode::PaintUnpainted) {
        auto *all = new QPushButton(tr("Fill All Closed Areas"));
        all->setToolTip(tr("Colour every closed area that has no colour yet"));
        connect(all, &QPushButton::clicked, this, [this]() { fillAllAreas(true); });
        f->addFullWidthWidget(all);
    }

    f->addSection(tr("More"), true);
    f->addSlider(
        tr("Area scaling"), -10, 10, s.areaScale, 0,
        [this](double v) {
            settings().areaScale = int(v);
            changed();
        },
        tr(" px"));
    f->addSlider(
        tr("Fill narrow areas"), 0, 20, s.narrow, 0,
        [this](double v) {
            settings().narrow = int(v);
            changed();
        },
        tr(" px"));
    f->addSlider(
        tr("Bitmap tolerance"), 0, 255, s.tolerance, 0, [&s](double v) { s.tolerance = int(v); });
    auto *onion = f->addCheck(
        tr("Pick colour from onion skin"), s.onionSkinColour,
        [this](bool v) {
            settings().onionSkinColour = v;
            changed();
        },
        tr("Samples the untinted colour from visible onion skins at the click point before "
           "filling."));
    onion->setEnabled(m_mode != Mode::Unpaint);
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
    s.setValue("extent", p.extent);
    s.setValue("darkest", p.darkest);
    s.setValue("referTo", p.referTo);
    s.setValue("areaScale", p.areaScale);
    s.setValue("narrow", p.narrow);
    s.setValue("applyTo", p.applyTo);
    s.setValue("onionSkinColour", p.onionSkinColour);
    s.setValue("drag", p.drag);
    s.setValue("preview", p.preview);
}

void PaintTool::loadSettings(QSettings &s)
{
    PaintSettings &p = settings();
    p.gapIndex = std::clamp(s.value("gapIndex", p.gapIndex).toInt(), 0, 4);
    p.customGap = s.value("customGap", p.customGap).toDouble();
    p.allDrawings = s.value("allDrawings", p.allDrawings).toBool();
    p.tolerance = std::clamp(s.value("tolerance", p.tolerance).toInt(), 0, 255);
    p.referTo = std::clamp(s.value("referTo", p.referTo).toInt(), 0, 2);
    p.areaScale = std::clamp(s.value("areaScale", p.areaScale).toInt(), -10, 10);
    p.narrow = std::clamp(s.value("narrow", p.narrow).toInt(), 0, 20);
    p.applyTo = std::clamp(s.value("applyTo", p.applyTo).toInt(), 0, 2);
    if (p.allDrawings)
        p.applyTo = 2;
    p.onionSkinColour = s.value("onionSkinColour", p.onionSkinColour).toBool();
    p.drag = std::clamp(s.value("drag", p.drag).toInt(), 0, 3);
    p.extent = std::clamp(s.value("extent", 0).toInt(), 0, 2);
    p.darkest = s.value("darkest", false).toBool();
    p.preview = s.value("preview", p.preview).toBool();
}

} // namespace wp
