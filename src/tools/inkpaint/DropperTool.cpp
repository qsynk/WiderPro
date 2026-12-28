#include "tools/inkpaint/DropperTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/StrokeGeometry.h"
#include "render/Renderer.h"
#include "tools/ToolRegistry.h"
#include "tools/inkpaint/OnionSkinSample.h"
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

DropperTool::Sample DropperTool::sampleOnionSkin(const QPointF &stage) const
{
    Sample out;
    Document *doc = document();
    if (!doc || !doc->onionSkin().enabled)
        return out;
    const double scale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    const onionskin::Sample os
        = onionskin::sampleFillColor(*doc, stage, settings().allLayers, scale, true);
    if (!os.valid)
        return out;
    out.valid = true;
    out.id = os.id;
    out.color = os.color;
    out.fromArt = os.id != 0;
    out.fromOnionSkin = true;
    out.onionFrame = os.frame;
    out.onionDrawing = os.drawingName;
    return out;
}

DropperTool::Sample DropperTool::sample(const QPointF &stage, bool preferOnionSkin) const
{
    Sample out;
    Document *doc = document();
    if (!doc)
        return out;
    const Scene &scene = doc->scene();
    const int frame = doc->currentFrame();
    const double scale = canvas() ? std::max(1e-6, canvas()->viewScale()) : 1.0;
    const bool all = settings().allLayers;
    const Uid onlyLayer = doc->currentLayerUid();
    const OnionSkinMode onionMode = preferOnionSkin ? OnionSkinMode::Prefer : settings().onionSkinMode;

    // Optional: prefer active onion skins ahead of current-frame artwork.
    if (onionMode == OnionSkinMode::Prefer && doc->onionSkin().enabled) {
        const Sample os = sampleOnionSkin(stage);
        if (os.valid)
            return os;
    }

    // 1. Vector art under the point, front to back.
    for (Layer *l : scene.layersInOrder()) {
        if (!l->isDrawingLayer() || !l->isEffectivelyVisible())
            continue;
        if (!all && l->uid != onlyLayer)
            continue;
        const Drawing *d = l->drawingAt(l->sourceFrame(frame));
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

    // 2a. Rendered current-frame artwork without canvas background (bitmap art,
    // gradients, effects), so unpainted empty areas can fall back to onion skins.
    auto sampleStage = [&](bool drawBackground) -> QColor {
        QImage img(3, 3, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.translate(1.5 - stage.x(), 1.5 - stage.y());
            Renderer::Options opt;
            opt.drawBackground = drawBackground;
            if (!all)
                opt.filter = [onlyLayer](const Layer &l) { return l.uid == onlyLayer; };
            Renderer::drawStage(p, scene, frame, opt);
        }
        const QRgb raw = qUnpremultiply(img.pixel(1, 1));
        return QColor::fromRgba(raw);
    };

    const QColor artPx = sampleStage(false);
    if (artPx.alpha() > 0) {
        out.valid = true;
        out.color = QColor(artPx.red(), artPx.green(), artPx.blue());
        out.id = scene.palettes.findColor(out.color);
        return out;
    }

    // 2b. Fallback to active onion skins when the current frame is empty here.
    if (onionMode == OnionSkinMode::Fallback && doc->onionSkin().enabled) {
        const Sample os = sampleOnionSkin(stage);
        if (os.valid)
            return os;
    }

    // 3. Canvas background pixel.
    const QColor bgPx = sampleStage(true);
    if (bgPx.alpha() == 0)
        return out;
    out.valid = true;
    out.color = QColor(bgPx.red(), bgPx.green(), bgPx.blue());
    out.id = scene.palettes.findColor(out.color);
    return out;
}

bool DropperTool::apply(const Sample &s)
{
    Document *doc = document();
    if (!doc || !s.valid)
        return false;
    const QString onionNote = s.fromOnionSkin
        ? (s.onionFrame >= 0 ? tr(" from onion skin (frame %1)").arg(s.onionFrame + 1)
                             : tr(" from onion skin"))
        : QString();
    if (s.id != 0) {
        doc->setCurrentColor(s.id);
        showMessage(tr("Picked %1%2").arg(s.color.name(), onionNote), 1500);
        return true;
    }
    if (!settings().addNewSwatch) {
        doc->setCurrentColor(freeColor(s.color));
        showMessage(tr("Picked %1%2").arg(s.color.name(), onionNote), 1500);
        return true;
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
    showMessage(tr("Added swatch %1%2").arg(c.name(), onionNote), 1500);
    return true;
}

bool DropperTool::pick(const QPointF &stage, bool preferOnionSkin)
{
    const Sample s = sample(stage, preferOnionSkin);
    if (!s.valid) {
        showMessage(tr("Nothing to pick here."));
        return false;
    }
    return apply(s);
}

bool DropperTool::pickFromOnionSkin(const QPointF &stage)
{
    const Sample s = sampleOnionSkin(stage);
    if (!s.valid) {
        showMessage(document() && !document()->onionSkin().enabled
                ? tr("Onion skin is off.")
                : tr("No colour under this point in the onion skins."));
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
    m_sample = sample(e.stagePos, e.modifiers.testFlag(Qt::ShiftModifier));
    requestRepaint();
}

void DropperTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_viewPos = e.viewPos;
    m_sample = sample(e.stagePos, e.modifiers.testFlag(Qt::ShiftModifier));
    requestRepaint();
}

void DropperTool::release(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_active = false;
    const Sample s = sample(e.stagePos, e.modifiers.testFlag(Qt::ShiftModifier));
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
    QString label = m_sample.color.name().toUpper();
    if (m_sample.fromOnionSkin) {
        label += m_sample.onionFrame >= 0 ? tr("  (onion F%1)").arg(m_sample.onionFrame + 1)
                                          : tr("  (onion)");
    }
    if (m_sample.id == 0 && settings().addNewSwatch)
        label += tr("  (new)");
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
    f->addCombo(tr("Onion skins"),
        { tr("Off"), tr("When current frame is empty"), tr("Prefer onion skins") },
        int(s.onionSkinMode),
        [&s](int i) { s.onionSkinMode = OnionSkinMode(std::clamp(i, 0, 2)); });
    f->addCheck(
        tr("Add new colours to the palette"), s.addNewSwatch, [&s](bool v) { s.addNewSwatch = v; },
        tr("A colour that is in no palette gets a swatch in the first one."));
    f->addNote(tr("Hold Shift while clicking to pick directly from active onion skins."));
    f->addStretch();
    return f;
}

void DropperTool::saveSettings(QSettings &s) const
{
    s.setValue("keepPicked", settings().addNewSwatch);
    s.setValue("allLayers", settings().allLayers);
    s.setValue("onionSkinMode", int(settings().onionSkinMode));
}

void DropperTool::loadSettings(QSettings &s)
{
    settings().addNewSwatch = s.value("keepPicked", false).toBool();
    settings().allLayers = s.value("allLayers", true).toBool();
    settings().onionSkinMode
        = OnionSkinMode(std::clamp(s.value("onionSkinMode", int(OnionSkinMode::Fallback)).toInt(), 0, 2));
}

} // namespace wp
