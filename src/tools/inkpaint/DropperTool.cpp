#include "tools/inkpaint/DropperTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/StrokeGeometry.h"
#include "render/Renderer.h"
#include "tools/ToolRegistry.h"
#include "widgets/OptionsForm.h"

#include <QFontMetricsF>
#include <QImage>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

WP_REGISTER_TOOL(DropperTool)

DropperTool::Settings &DropperTool::settings()
{
    static Settings s;
    return s;
}

DropperTool::Sample DropperTool::sample(const QPointF &stage) const
{
    Sample out;
    Document *doc = document();
    if (!doc)
        return out;
    const Scene &scene = doc->scene();
    const int frame = doc->currentFrame();
    const double scale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    const bool all = settings().allLayers;
    Uid onlyLayer = doc->currentLayerUid();

    // 1. Vector art under the point, front to back.
    for (Layer *l : scene.layersInOrder()) {
        if (!l->isDrawingLayer() || !l->isEffectivelyVisible())
            continue;
        if (!all && l->uid != onlyLayer)
            continue;
        const Drawing *d = l->drawingAt(frame);
        if (!d)
            continue;
        bool ok = false;
        const QTransform world = l->worldTransform(frame);
        const QTransform inv = world.inverted(&ok);
        if (!ok)
            continue;
        const QPointF local = inv.map(stage);
        const double stageScale = std::sqrt(std::abs(world.determinant()));
        const double tol = 1.5 / scale / std::max(1e-6, stageScale);
        // The selected sub-layer of the current layer is looked at first.
        QVector<const ArtContent *> sources;
        if (const Uid sub = doc->currentSubLayer(); sub && l->uid == doc->currentLayerUid()) {
            const SubLayerDef *def = l->subLayer(sub);
            const auto it = d->subArt.find(sub);
            if (def && def->mode == ArtMode::Vector && it != d->subArt.end())
                sources << &it->second;
        }
        for (ArtLayer a : { ArtLayer::Overlay, ArtLayer::Line, ArtLayer::Colour, ArtLayer::Underlay }) {
            if (l->artMode[size_t(int(a))] != ArtMode::Vector)
                continue;
            sources << &d->layer(a);
        }
        for (const ArtContent *src : std::as_const(sources)) {
            const ArtContent &art = *src;
            for (int i = int(art.strokes.size()) - 1; i >= 0; --i) {
                const VectorStroke &s = art.strokes[i];
                if (s.type == StrokeType::Invisible || !geom::hitStroke(s, local, tol))
                    continue;
                out.valid = out.fromArt = true;
                out.id = s.color;
                out.color = scene.palettes.colorOf(s.color);
                return out;
            }
            for (int i = int(art.fills.size()) - 1; i >= 0; --i) {
                if (!art.fills[i].path.contains(local))
                    continue;
                out.valid = out.fromArt = true;
                out.id = art.fills[i].color;
                out.color = scene.palettes.colorOf(art.fills[i].color);
                return out;
            }
        }
    }

    // 2. The rendered pixel (bitmap art, gradients, effects).
    QImage img(3, 3, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.translate(1.5 - stage.x(), 1.5 - stage.y());
        Renderer::Options opt;
        opt.drawBackground = true;
        if (!all)
            opt.filter = [onlyLayer](const Layer &l) { return l.uid == onlyLayer; };
        Renderer::drawStage(p, scene, frame, opt);
    }
    const QColor c = QColor::fromRgba(img.pixel(1, 1));
    if (c.alpha() == 0)
        return out;
    out.valid = true;
    out.color = QColor(c.red(), c.green(), c.blue());
    out.id = scene.palettes.findColor(out.color);
    return out;
}

bool DropperTool::apply(const Sample &s)
{
    Document *doc = document();
    if (!doc || !s.valid)
        return false;
    if (s.id != 0) {
        doc->setCurrentColor(s.id);
        showMessage(tr("Picked %1").arg(s.color.name()), 1500);
        return true;
    }
    if (!settings().addNewSwatch) {
        showMessage(tr("No swatch matches %1").arg(s.color.name()));
        return false;
    }
    ColorId newId = 0;
    const QColor c = s.color;
    doc->modifyPalettes(tr("Add Swatch"), [&](PaletteList &list) {
        if (list.palettes.isEmpty()) {
            Palette p;
            p.uid = newUid();
            p.name = tr("Palette");
            list.palettes.push_back(p);
        }
        newId = list.palettes.first().addSolid(tr("Picked %1").arg(c.name()), c);
    });
    if (newId == 0)
        return false;
    doc->setCurrentColor(newId);
    showMessage(tr("Added swatch %1").arg(c.name()), 1500);
    return true;
}

bool DropperTool::pick(const QPointF &stage)
{
    const Sample s = sample(stage);
    if (!s.valid) {
        showMessage(tr("Nothing to pick here."));
        return false;
    }
    return apply(s);
}

void DropperTool::press(const ToolEvent &e)
{
    if (e.button != Qt::LeftButton)
        return;
    m_active = true;
    m_viewPos = e.viewPos;
    m_sample = sample(e.stagePos);
    requestRepaint();
}

void DropperTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_viewPos = e.viewPos;
    m_sample = sample(e.stagePos);
    requestRepaint();
}

void DropperTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    const Sample s = sample(e.stagePos);
    m_sample = {};
    requestRepaint();
    if (!s.valid) {
        showMessage(tr("Nothing to pick here."));
        return;
    }
    apply(s);
}

void DropperTool::cancel()
{
    m_active = false;
    m_sample = {};
    requestRepaint();
}

void DropperTool::paintOverlay(QPainter &p, const CanvasView &)
{
    if (!m_active || !m_sample.valid)
        return;
    const ThemeColors &t = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c = m_viewPos + QPointF(24, -24);
    p.setPen(QPen(t.border, 3));
    p.setBrush(m_sample.color);
    p.drawEllipse(c, 16, 16);
    p.setPen(QPen(Qt::white, 1.5));
    p.drawEllipse(c, 16, 16);
    const QString label = m_sample.color.name().toUpper()
        + (m_sample.id == 0 && settings().addNewSwatch ? tr("  (new)") : QString());
    const QFontMetricsF fm(p.font());
    QRectF box(c + QPointF(-fm.horizontalAdvance(label) / 2 - 6, 20),
        QSizeF(fm.horizontalAdvance(label) + 12, fm.height() + 4));
    QColor bg = t.panel;
    bg.setAlpha(230);
    p.setPen(QPen(t.border, 1));
    p.setBrush(bg);
    p.drawRoundedRect(box, 4, 4);
    p.setPen(t.text);
    p.drawText(box, Qt::AlignCenter, label);
    p.restore();
}

QWidget *DropperTool::createOptionsWidget(QWidget *parent)
{
    auto *f = new OptionsForm(parent);
    Settings &s = settings();
    f->addSection(tr("Sampling"));
    f->addCombo(tr("Sample"), { tr("Current layer only"), tr("All layers") }, s.allLayers ? 1 : 0,
        [&s](int i) { s.allLayers = i == 1; });
    f->addCheck(
        tr("Add new swatch when no match"), s.addNewSwatch, [&s](bool v) { s.addNewSwatch = v; },
        tr("Pixels that match no swatch are added to the first palette."));
    f->addStretch();
    return f;
}

void DropperTool::saveSettings(QSettings &s) const
{
    s.setValue("addNewSwatch", settings().addNewSwatch);
    s.setValue("allLayers", settings().allLayers);
}

void DropperTool::loadSettings(QSettings &s)
{
    settings().addNewSwatch = s.value("addNewSwatch", true).toBool();
    settings().allLayers = s.value("allLayers", true).toBool();
}

} // namespace wp
