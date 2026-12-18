#include "tools/BrushTool.h"

#include "app/ActionManager.h"
#include "app/Theme.h"
#include "app/shell/BarWidgets.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "geom/BrushVectorStroke.h"
#include "geom/StrokeGeometry.h"
#include "geom/VectorMagnet.h"
#include "guides/GuideMath.h"
#include "tools/StayInside.h"
#include "tools/ToolManager.h"
#include "tools/ToolRegistry.h"
#include "tools/drawing/BarSupport.h"
#include "widgets/OptionsForm.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLineF>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(BrushTool)

namespace {

const QString kToolId = QStringLiteral("brush");
const QString kFallbackGroup = QString::fromLatin1(brushgroup::Pen);

bool needsBitmap(BrushBlend b)
{
    return b == BrushBlend::Smudge || b == BrushBlend::Blur || b == BrushBlend::Erase;
}

} // namespace

BrushTool::BrushTool()
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &BrushTool::flushPreset);
    m_notifyTimer.setSingleShot(true);
    m_notifyTimer.setInterval(300);
    connect(&m_notifyTimer, &QTimer::timeout, this, &Tool::optionsChanged);

    BrushLibrary *lib = BrushLibrary::instance();
    connect(lib, &BrushLibrary::currentPresetChanged, this, [this](const QString &tool, const QString &) {
        if (tool == kToolId) {
            // Edits of the preset that was current still go to that preset,
            // not lost and not written onto the newly selected one.
            if (m_saveTimer.isActive())
                flushPreset();
            reloadPreset();
            emit optionsChanged();
            requestRepaint();
        }
    });
    connect(lib, &BrushLibrary::presetChanged, this, [this](const QString &id) {
        if (!m_flushing && m_loaded && id == m_preset.id && !m_saveTimer.isActive()) {
            reloadPreset();
            emit optionsChanged();
            requestRepaint();
        }
    });
    connect(lib, &BrushLibrary::presetsChanged, this, [this]() {
        if (!m_flushing && !m_saveTimer.isActive()) {
            reloadPreset();
            emit optionsChanged();
        }
    });
}

BrushTool::~BrushTool()
{
    // Edits made in the last 400 ms before the tool goes away are kept.
    if (m_saveTimer.isActive())
        flushPreset();
}

void BrushTool::reloadPreset()
{
    BrushLibrary *lib = BrushLibrary::instance();
    const BrushPreset *p = lib->preset(lib->currentPresetId(kToolId, kFallbackGroup));
    m_preset = p ? *p : BrushPreset::defaultPen();
    m_loaded = true;
}

const BrushPreset &BrushTool::preset() const
{
    if (!m_loaded) {
        BrushLibrary *lib = BrushLibrary::instance();
        const BrushPreset *p = lib->preset(lib->currentPresetId(kToolId, kFallbackGroup));
        m_preset = p ? *p : BrushPreset::defaultPen();
        m_loaded = true;
    }
    return m_preset;
}

void BrushTool::editPreset(const std::function<void(BrushPreset &)> &change)
{
    preset(); // Make sure it is loaded
    change(m_preset);
    m_saveTimer.start();
    requestRepaint();
}

void BrushTool::flushPreset()
{
    m_saveTimer.stop();
    if (!m_loaded)
        return;
    BrushLibrary *lib = BrushLibrary::instance();
    if (lib->preset(m_preset.id)) {
        // Our own write must not reload the preset and rebuild the option
        // bars that are showing it.
        m_flushing = true;
        lib->updatePreset(m_preset);
        m_flushing = false;
    }
}

void BrushTool::notifyOptions()
{
    m_notifyTimer.start();
}

void BrushTool::setBrushSize(double size)
{
    const double v = std::clamp(size, 0.5, brushSizeMaximum());
    editPreset([v](BrushPreset &p) { p.size = v; });
    emit optionsChanged();
}

void BrushTool::setBrushOpacity(double opacity)
{
    const double v = std::clamp(opacity, 0.01, 1.0);
    editPreset([v](BrushPreset &p) { p.opacity = v; });
    emit optionsChanged();
}

void BrushTool::openBrushSettings()
{
    if (QAction *a = ActionManager::instance()->action(QStringLiteral("brush.editSettings")))
        a->trigger();
    else
        showMessage(tr("The brush editor is not available."));
}

void BrushTool::activate()
{
    reloadPreset();
}

void BrushTool::deactivate()
{
    flushPreset();
}

BrushPreset BrushTool::activePreset() const
{
    BrushPreset p = preset();
    if (m_settings.drawBehind && p.blend == BrushBlend::Normal)
        p.blend = BrushBlend::Behind;
    return p;
}

PenSample BrushTool::sampleFor(const StrokePoint &stage) const
{
    PenSample s;
    s.pos = stage.pos;
    s.pressure = stage.pressure;
    s.tiltX = stage.tiltX;
    s.tiltY = stage.tiltY;
    s.rotation = m_rotation;
    s.timeMs = m_timeMs;
    return s;
}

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
    if (m_active)
        cancel();
    m_edit.setDocument(document());
    QString error;
    m_edit.setWrapPadding(true);
    m_edit.setExtendOnDraw(true);
    if (!m_edit.begin(&error)) {
        showMessage(error);
        return;
    }
    m_bitmap = m_edit.artMode() == ArtMode::Bitmap;
    m_strokePreset = activePreset();
    if (!m_bitmap && needsBitmap(m_strokePreset.blend)) {
        m_edit.cancel();
        showMessage(tr("\"%1\" works on bitmap art. Switch the layer to bitmap art or pick "
                       "another brush.")
                        .arg(m_strokePreset.name));
        return;
    }
    m_active = true;
    m_stageSamples.clear();
    m_strokeStartStage = snapToGrid(*document(), e.stagePos);
    if (document()->viewOptions().alignWithGuides)
        m_strokeStartStage = guides::constrain(document()->scene().guides, m_strokeStartStage, m_strokeStartStage);
    m_lastPointerStage = e.stagePos;
    m_rotation = e.rotation;
    m_timeMs = e.timestampMs;

    StrokePoint first;
    first.pos = m_strokeStartStage;
    first.pressure = e.pressure;
    first.tiltX = e.tiltX;
    first.tiltY = e.tiltY;
    m_stabilizer.setMode(Stabilizer::Mode(m_strokePreset.stabilizerMode));
    m_stabilizer.setAmount(m_strokePreset.stabilizerAmount);
    m_stabilizer.begin(first, canvas() ? 1.0 / canvas()->viewScale() : 1.0);

    if (m_bitmap) {
        m_paintColor = document()->scene().palettes.colorOf(document()->currentColor());
        m_rasterChanged = false;
        beginRaster(sampleFor(first));
        if (!m_raster->takeChangedRect().isEmpty()) {
            m_rasterChanged = true;
            m_edit.touch();
        }
    }
    m_stageSamples.push_back(sampleFor(first));
    requestRepaint();
}

void BrushTool::beginRaster(PenSample first, double tipTurn)
{
    // On a reveal-all mask the bitmap marks hidden pixels, so the brush
    // (which reveals) removes marks.
    BrushPreset preset = m_strokePreset;
    // Stroke-direction tips already follow the rotated sample path.
    if (preset.tip.angleInput != PenInput::StrokeDirection)
        preset.tip.angle += tipTurn;
    if (m_edit.maskInvertsPaint()
        && (preset.blend == BrushBlend::Normal || preset.blend == BrushBlend::Behind))
        preset.blend = BrushBlend::Erase;
    m_raster = std::make_unique<RasterBrushStroke>(
        preset, m_paintColor, 1.0 / std::max(1e-6, m_edit.stageScale()));
    m_raster->setLockAlpha(m_edit.locksAlpha());
    auto clip = m_edit.selectionClip();
    if (clip)
        m_edit.setSelectionClippedLive(true);
    if (m_settings.stayInside && !m_edit.isMaskEdit()) {
        const stayinside::Region region = stayinside::regionAt(*document(),
            stayinside::Refer(std::clamp(m_settings.stayInsideRefer, 0, 1)), first.pos);
        clip = stayinside::coverage(region, m_edit.localToStage(), std::move(clip));
    }
    if (clip)
        m_raster->setClip(std::move(clip));
    first.pos = m_edit.toLocal(first.pos);
    m_raster->begin(m_edit.art().bitmap, first);
}

void BrushTool::finishRasterCopies()
{
    if (m_stageSamples.isEmpty())
        return;
    // Replay one sector at a time. Each raster brush owns a coverage buffer,
    // so keeping a brush per sector could multiply canvas memory by hundreds.
    const auto copies = guides::symmetryTransforms(document()->scene().guides, m_strokeStartStage);
    for (const auto &transform : copies) {
        auto first = m_stageSamples.first();
        first.pos = transform.map(first.pos);
        if (m_stageSamples.size() == 1 && QLineF(first.pos, m_strokeStartStage).length() < 1e-6)
            continue;
        const double turn = transform.determinant() > 0
            ? QLineF(QPointF(), QPointF(transform.m11(), transform.m12())).angle()
            : 0.;
        beginRaster(first, turn);
        for (qsizetype i = 1; i < m_stageSamples.size(); ++i) {
            auto sample = m_stageSamples.at(i);
            sample.pos = m_edit.toLocal(transform.map(sample.pos));
            m_raster->add(sample);
        }
        m_raster->end();
        if (!m_raster->takeChangedRect().isEmpty())
            m_rasterChanged = true;
        m_raster.reset();
    }
}

void BrushTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_rotation = e.rotation;
    m_timeMs = e.timestampMs;
    m_lastPointerStage = e.stagePos;
    StrokePoint p;
    p.pos = e.stagePos;
    if (document()->viewOptions().alignWithGuides)
        p.pos = guides::constrain(document()->scene().guides, m_strokeStartStage, p.pos);
    p.pressure = e.pressure;
    p.tiltX = e.tiltX;
    p.tiltY = e.tiltY;
    addPoints(m_stabilizer.add(p));
}

void BrushTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_rotation = e.rotation;
    if (e.timestampMs > 0)
        m_timeMs = e.timestampMs;
    // A release can be the only event after a fast press. Feed any remaining
    // distance through the normal guide and stabilizer path exactly once.
    if (e.stagePos != m_lastPointerStage) {
        ToolEvent last = e;
        if (last.pressure <= 0)
            last.pressure = m_stabilizer.lastRaw().pressure;
        last.timestampMs = m_timeMs;
        move(last);
    }
    addPoints(m_stabilizer.finish());
    m_active = false;
    if (m_bitmap) {
        if (m_raster) {
            m_raster->end();
            m_raster->takeChangedRect();
            m_raster.reset();
            finishRasterCopies();
        }
        if (m_rasterChanged)
            m_edit.commit(tr("Paint"));
        else
            m_edit.cancel(); // A click that only picked up smudge colour: no undo step
    } else {
        finishVector();
    }
    m_stageSamples.clear();
    requestRepaint();
}

void BrushTool::cancel()
{
    if (m_active) {
        m_active = false;
        m_raster.reset();
        m_edit.cancel();
        m_stageSamples.clear();
        requestRepaint();
    }
}

void BrushTool::addPoints(const QVector<StrokePoint> &pts)
{
    if (pts.isEmpty())
        return;
    for (const StrokePoint &p : pts) {
        PenSample s = sampleFor(p);
        m_stageSamples.push_back(s);
        if (m_bitmap && m_raster) {
            s.pos = m_edit.toLocal(p.pos);
            m_raster->add(s);
        }
    }
    if (m_bitmap && m_raster && !m_raster->takeChangedRect().isEmpty()) {
        m_rasterChanged = true;
        m_edit.touch();
    }
    requestRepaint();
}

void BrushTool::finishVector()
{
    if (m_stageSamples.isEmpty()) {
        m_edit.cancel();
        return;
    }
    QVector<PenSample> local = m_stageSamples;
    for (PenSample &s : local)
        s.pos = m_edit.toLocal(s.pos);
    VectorStroke stroke = geom::buildBrushVectorStroke(
        m_strokePreset, local, document()->currentColor(), 1.0 / std::max(1e-6, m_edit.stageScale()));
    if (m_settings.snapEnds || m_settings.postCorrection) {
        geom::MagnetSettings magnet;
        magnet.snapEnds = m_settings.snapEnds;
        magnet.snapRadius = m_settings.snapRadius;
        magnet.postCorrection = m_settings.postCorrection;
        magnet.correctionStrength = m_settings.postStrength;
        geom::applyMagnet(stroke.points, m_edit.art().strokes, magnet,
            canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0, m_edit.stageScale());
    }

    QVector<VectorStroke> strokes { stroke };
    // Symmetry guides: mirrored copies (mirror in stage space).
    for (const QTransform &m : guides::symmetryTransforms(document()->scene().guides, m_strokeStartStage)) {
        const QTransform localMirror = m_edit.localToStage() * m * m_edit.stageToLocal();
        VectorStroke copy = geom::transformedStroke(strokes.first(), localMirror);
        copy.uid = newUid();
        strokes.push_back(copy);
    }
    ArtContent &art = m_edit.art();
    if (m_settings.drawBehind || m_strokePreset.blend == BrushBlend::Behind)
        art.strokes = strokes + art.strokes;
    else
        art.strokes += strokes;
    m_edit.commit(tr("Brush Stroke"));
}

void BrushTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || m_bitmap || m_stageSamples.isEmpty())
        return;
    // Live preview: the same builder as the final stroke, in stage space.
    const VectorStroke s = geom::buildBrushVectorStroke(
        m_strokePreset, m_stageSamples, document()->currentColor(), 1.0);
    QColor c = document()->scene().palettes.colorOf(document()->currentColor());
    c.setAlphaF(float(c.alphaF() * s.opacity));
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.setTransform(view.stageToView(), true);
    const QPainterPath outline = geom::strokeOutline(s);
    p.drawPath(outline);
    for (const QTransform &m : guides::symmetryTransforms(document()->scene().guides, m_strokeStartStage))
        p.drawPath(m.map(outline));
}

QWidget *BrushTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    BrushLibrary *lib = BrushLibrary::instance();
    const BrushPreset &cur = preset();

    // Preset chooser (group of the current preset).
    QStringList names;
    QStringList ids;
    int index = 0;
    for (const BrushPreset *p : lib->presets(cur.group)) {
        if (p->id == cur.id)
            index = int(names.size());
        names << p->name;
        ids << p->id;
    }
    if (!names.isEmpty())
        f->addCombo(tr("Brush"), names, index, [this, ids](int i) {
            if (i >= 0 && i < ids.size()) {
                flushPreset();
                BrushLibrary::instance()->setCurrentPresetId(kToolId, ids.at(i));
            }
        });
    auto *settingsButton = new QPushButton(tr("Brush Settings..."));
    connect(settingsButton, &QPushButton::clicked, this, [this]() { openBrushSettings(); });
    f->addFullWidthWidget(settingsButton);

    f->addSection(tr("Tip"));
    f->addSlider(
        tr("Size"), 0.5, brushSizeMaximum(), cur.size, 1,
        [this](double v) {
            editPreset([v](BrushPreset &p) { p.size = v; });
            notifyOptions();
        },
        tr(" px"));
    f->addSlider(
        tr("Opacity"), 1, 100, cur.opacity * 100, 0,
        [this](double v) {
            editPreset([v](BrushPreset &p) { p.opacity = v / 100.0; });
            notifyOptions();
        },
        tr(" %"));
    f->addCheck(tr("Pen pressure controls size"), cur.sizeDynamic.input == PenInput::Pressure,
        [this](bool on) {
            editPreset([on](BrushPreset &p) {
                p.sizeDynamic.input = on ? PenInput::Pressure : PenInput::None;
            });
            notifyOptions();
        });
    f->addSlider(
        tr("Min size"), 0, 100, cur.sizeDynamic.minimum * 100, 0,
        [this](double v) { editPreset([v](BrushPreset &p) { p.sizeDynamic.minimum = v / 100.0; }); },
        tr(" %"));
    f->addSlider(
        tr("Spacing"), 2, 100, cur.spacing * 100, 0,
        [this](double v) { editPreset([v](BrushPreset &p) { p.spacing = v / 100.0; }); }, tr(" %"));
    f->addSection(tr("Stroke"));
    f->addSlider(
        tr("Start taper"), 0, 200, cur.taperStart, 0,
        [this](double v) { editPreset([v](BrushPreset &p) { p.taperStart = v; }); }, tr(" px"));
    f->addSlider(
        tr("End taper"), 0, 200, cur.taperEnd, 0,
        [this](double v) { editPreset([v](BrushPreset &p) { p.taperEnd = v; }); }, tr(" px"));
    f->addSection(tr("Smoothing"));
    f->addCombo(tr("Stabilizer"), { tr("Off"), tr("Average"), tr("Pull String") },
        cur.stabilizerMode, [this](int i) { editPreset([i](BrushPreset &p) { p.stabilizerMode = i; }); });
    f->addSlider(
        tr("Strength"), 0, 100, cur.stabilizerAmount * 100, 0,
        [this](double v) { editPreset([v](BrushPreset &p) { p.stabilizerAmount = v / 100.0; }); },
        tr(" %"));
    f->addSlider(
        tr("Smooth stroke"), 0, 100, cur.smoothing * 100, 0,
        [this](double v) { editPreset([v](BrushPreset &p) { p.smoothing = v / 100.0; }); },
        tr(" %"));
    f->addSection(tr("Options"));
    f->addCheck(
        tr("Draw behind"), m_settings.drawBehind, [this](bool v) { m_settings.drawBehind = v; },
        tr("New strokes go under the existing art of the layer."));
    f->addCheck(
        tr("Stay inside lines"), m_settings.stayInside,
        [this](bool v) {
            m_settings.stayInside = v;
            notifyOptions();
        },
        tr("Bitmap art: paint only inside the closed area under the start of the stroke."));
    f->addCombo(tr("Lines from"), { tr("Reference layers"), tr("Other visible layers") },
        m_settings.stayInsideRefer, [this](int i) {
            m_settings.stayInsideRefer = i;
            notifyOptions();
        });
    f->addSection(tr("Vector magnet"));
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
    f->addStretch();
    return f;
}

QWidget *BrushTool::createOptionsBar(QWidget *parent)
{
    auto *w = new QWidget(parent);
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    const BrushPreset &cur = preset();

    // Preset name with a dropdown of the group's presets.
    auto *presetButton = new QToolButton(w);
    presetButton->setObjectName(QStringLiteral("brushPresetButton"));
    presetButton->setText(cur.name);
    presetButton->setToolTip(tr("Brush preset"));
    presetButton->setPopupMode(QToolButton::InstantPopup);
    presetButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    presetButton->setMinimumWidth(110);
    auto *menu = new QMenu(presetButton);
    for (const BrushPreset *p : BrushLibrary::instance()->presets(cur.group)) {
        QAction *a = menu->addAction(p->name);
        a->setCheckable(true);
        a->setChecked(p->id == cur.id);
        const QString id = p->id;
        connect(a, &QAction::triggered, this, [this, id]() {
            flushPreset();
            BrushLibrary::instance()->setCurrentPresetId(kToolId, id);
        });
    }
    presetButton->setMenu(menu);
    h->addWidget(presetButton);

    auto *size = new BarSlider(tr("Size"), 0.5, brushSizeMaximum(), cur.size, 1, tr(" px"), 2.0, w);
    connect(size, &BarSlider::valueChanged, this, [this](double v) {
        editPreset([v](BrushPreset &p) { p.size = v; });
        notifyOptions();
    });
    h->addWidget(size);

    auto *opacity = new BarSlider(tr("Opacity"), 1, 100, cur.opacity * 100, 0, tr(" %"), 1.0, w);
    connect(opacity, &BarSlider::valueChanged, this, [this](double v) {
        editPreset([v](BrushPreset &p) { p.opacity = v / 100.0; });
        notifyOptions();
    });
    h->addWidget(opacity);

    auto *pressure
        = makeBarButton(QStringLiteral("shell/pressure"), tr("Pen pressure controls size"), true, w);
    pressure->setChecked(cur.sizeDynamic.input == PenInput::Pressure);
    connect(pressure, &QToolButton::toggled, this, [this](bool on) {
        editPreset([on](BrushPreset &p) {
            p.sizeDynamic.input = on ? PenInput::Pressure : PenInput::None;
        });
    });
    h->addWidget(pressure);

    h->addWidget(makeBarSeparator(w));

    auto *strength = new BarSlider(tr("Strength"), 0, 100, cur.stabilizerAmount * 100, 0, tr(" %"),
        1.0, w);
    strength->setEnabled(cur.stabilizerMode != 0);
    connect(strength, &BarSlider::valueChanged, this, [this](double v) {
        editPreset([v](BrushPreset &p) { p.stabilizerAmount = v / 100.0; });
    });
    QWidget *mode = makeBarCombo(tr("Stabilizer"), { tr("Off"), tr("Average"), tr("Pull String") },
        cur.stabilizerMode,
        [this, strength](int i) {
            editPreset([i](BrushPreset &p) { p.stabilizerMode = i; });
            strength->setEnabled(i != 0);
        },
        nullptr, w);
    h->addWidget(mode);
    h->addWidget(strength);

    h->addWidget(makeBarSeparator(w));
    h->addWidget(bar::toggle(w, QStringLiteral("actions/check"), tr("Stay inside lines (anti-overflow)"),
        m_settings.stayInside, [this](bool on) {
            m_settings.stayInside = on;
            notifyOptions();
        }));
    h->addWidget(makeBarCombo(tr("Lines from"), { tr("Reference"), tr("Other layers") },
        m_settings.stayInsideRefer,
        [this](int i) {
            m_settings.stayInsideRefer = i;
            notifyOptions();
        },
        nullptr, w));
    h->addWidget(makeBarSeparator(w));
    h->addWidget(bar::toggle(w, QStringLiteral("tools/close-gap"),
        tr("Snap ends to lines (vector magnet)"), m_settings.snapEnds, [this](bool on) {
            m_settings.snapEnds = on;
            notifyOptions();
        }));
    h->addWidget(bar::toggle(w, QStringLiteral("tools/smooth-editor"),
        tr("Post correction (simplify and smooth)"), m_settings.postCorrection, [this](bool on) {
            m_settings.postCorrection = on;
            notifyOptions();
        }));
    h->addWidget(makeBarSeparator(w));
    auto *edit = new QToolButton(w);
    edit->setText(tr("Brush Settings..."));
    edit->setToolTip(tr("Open the brush editor for this preset"));
    connect(edit, &QToolButton::clicked, this, [this]() { openBrushSettings(); });
    h->addWidget(edit);
    return w;
}

void BrushTool::saveSettings(QSettings &s) const
{
    s.setValue("drawBehind", m_settings.drawBehind);
    s.setValue("stayInside", m_settings.stayInside);
    s.setValue("stayInsideRefer", m_settings.stayInsideRefer);
    s.setValue("snapEnds", m_settings.snapEnds);
    s.setValue("snapRadius", m_settings.snapRadius);
    s.setValue("postCorrection", m_settings.postCorrection);
    s.setValue("postStrength", m_settings.postStrength);
}

void BrushTool::loadSettings(QSettings &s)
{
    m_settings.drawBehind = s.value("drawBehind", m_settings.drawBehind).toBool();
    m_settings.stayInside = s.value("stayInside", m_settings.stayInside).toBool();
    m_settings.stayInsideRefer
        = std::clamp(s.value("stayInsideRefer", m_settings.stayInsideRefer).toInt(), 0, 1);
    m_settings.snapEnds = s.value("snapEnds", m_settings.snapEnds).toBool();
    m_settings.snapRadius = std::clamp(s.value("snapRadius", m_settings.snapRadius).toDouble(), 1.0, 60.0);
    m_settings.postCorrection = s.value("postCorrection", m_settings.postCorrection).toBool();
    m_settings.postStrength = std::clamp(s.value("postStrength", m_settings.postStrength).toDouble(), 0.0, 1.0);
}

} // namespace wp
