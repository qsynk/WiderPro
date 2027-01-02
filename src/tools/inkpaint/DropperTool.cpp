#include "tools/inkpaint/DropperTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "geom/StrokeGeometry.h"
#include "render/Renderer.h"
#include "tools/ToolRegistry.h"
#include "tools/inkpaint/OnionSkinSample.h"
#include "widerpro_rs.h"
#include "widgets/OptionsForm.h"

#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>

namespace wp {

namespace {
    constexpr std::array sizes { 1, 3, 5, 11, 31, 101 };
    bool included(const Layer &layer, Uid current)
    {
        const auto &s = DropperTool::settings();
        if (!s.allLayers)
            return layer.uid == current;
        if (s.filter == 2)
            return layer.reference;
        if (s.filter == 1) {
            if (layer.isEffectivelyLocked())
                return false;
            for (auto *l = &layer; l; l = l->parent)
                if (l->draft)
                    return false;
        }
        return true;
    }

    class ScreenPick final : public QPushButton {
    public:
        ScreenPick(QWidget *parent, std::function<void(QColor)> picked)
            : QPushButton(tr("Pick from screen"), parent)
            , receive(std::move(picked))
        {
            connect(this, &QPushButton::clicked, this, [this] {
                grabMouse(Qt::CrossCursor);
                picking = mouseGrabber() == this;
                if (picking)
                    grabKeyboard();
                else
                    receive({ });
            });
        }
        void keyPressEvent(QKeyEvent *e) override
        {
            if (picking && e->key() == Qt::Key_Escape) {
                picking = false;
                releaseMouse();
                releaseKeyboard();
            } else
                QPushButton::keyPressEvent(e);
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            if (!picking) {
                QPushButton::mousePressEvent(e);
                return;
            }
            picking = false;
            releaseMouse();
            releaseKeyboard();
            if (e->button() != Qt::LeftButton)
                return;
            const auto pos = e->globalPosition().toPoint();
            QScreen *screen = QGuiApplication::screenAt(pos);
            if (!screen)
                return;
            const QPoint at = pos - screen->geometry().topLeft();
            const QImage image = screen->grabWindow(0, at.x(), at.y(), 1, 1).toImage();
            receive(image.isNull() ? QColor() : image.pixelColor(0, 0));
        }

    private:
        bool picking = false;
        std::function<void(QColor)> receive;
    };
}

QImage DropperTool::renderSample(const QPointF &stage, int size, bool background) const
{
    QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    if (auto *doc = document()) {
        QPainter p(&img);
        p.translate(size * .5 - stage.x(), size * .5 - stage.y());
        Renderer::Options opt;
        opt.drawBackground = background;
        opt.filter = [id = doc->currentLayerUid()](
                         const Layer &l) { return !l.isDrawingLayer() || included(l, id); };
        Renderer::drawStage(p, doc->scene(), doc->currentFrame(), opt);
    }
    return img;
}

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
    const int size = std::clamp(settings().size, 1, 101);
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
        if (size != 1 || !included(*l, onlyLayer))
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
        const QImage img = renderSample(stage, size, drawBackground);
        const QRgb raw = qUnpremultiply(wp_colour_average(
            reinterpret_cast<const std::uint32_t *>(img.constBits()), std::size_t(size * size)));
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
    m_loupe = renderSample(e.stagePos, 11, true);
    m_sample = sample(e.stagePos, e.modifiers.testFlag(Qt::ShiftModifier));
    requestRepaint();
}

void DropperTool::move(const ToolEvent &e)
{
    if (!m_active)
        return;
    m_viewPos = e.viewPos;
    m_loupe = renderSample(e.stagePos, 11, true);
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

void DropperTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    if (!m_active || !m_sample.valid)
        return;
    const ThemeColors &t = Theme::colors();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const int side = kit::px(88);
    const bool left = m_viewPos.x() + kit::px(80) + side > view.width();
    const double offset = m_viewPos.y() < side + kit::px(4) ? kit::px(50) : -kit::px(42);
    const QPointF c = m_viewPos + QPointF(left ? -kit::px(40) : kit::px(40), offset);
    const QRectF lens(
        c.x() + (left ? -kit::px(36) - side : kit::px(36)), c.y() - side / 2., side, side);
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.drawImage(lens, m_loupe);
    p.setPen(t.border);
    p.drawRect(lens);
    p.setPen(QPen(t.accent, 2));
    p.drawRect(
        QRectF(lens.center() - QPointF(side / 22., side / 22.), QSizeF(side / 11., side / 11.)));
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
    if (box.left() < 0)
        box.moveLeft(0);
    if (box.right() > view.width())
        box.moveRight(view.width());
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
    f->addCombo(tr("Sample"),
        { tr("Current layer only"), tr("All layers"), tr("Skip drafts and locked layers"),
            tr("Reference layers") },
        s.allLayers ? 1 + s.filter : 0, [&s](int i) {
            s.allLayers = i != 0;
            s.filter = std::max(0, i - 1);
        });
    QStringList choices;
    int selected = 0;
    for (int n : sizes) {
        if (n == s.size)
            selected = int(choices.size());
        choices << tr("%1 × %1 px").arg(n);
    }
    f->addCombo(tr("Average"), choices, selected, [&s](int i) {
        if (i >= 0 && i < int(sizes.size()))
            s.size = sizes[std::size_t(i)];
    });
    f->addFullWidthWidget(new ScreenPick(f, [this](QColor colour) {
        if (!colour.isValid()) {
            showMessage(tr("This screen cannot be sampled."));
            return;
        }
        Sample value;
        value.valid = true;
        value.color = colour;
        if (document())
            value.id = document()->scene().palettes.findColor(colour);
        apply(value);
    }));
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
    s.setValue("sampleSize", settings().size);
    s.setValue("sampleFilter", settings().filter);
    s.setValue("onionSkinMode", int(settings().onionSkinMode));
}

void DropperTool::loadSettings(QSettings &s)
{
    settings().addNewSwatch = s.value("keepPicked", false).toBool();
    settings().allLayers = s.value("allLayers", true).toBool();
    const int size = s.value("sampleSize", 1).toInt();
    settings().size = std::find(sizes.begin(), sizes.end(), size) == sizes.end() ? 1 : size;
    settings().filter = std::clamp(s.value("sampleFilter", 0).toInt(), 0, 2);
    settings().onionSkinMode
        = OnionSkinMode(std::clamp(s.value("onionSkinMode", int(OnionSkinMode::Fallback)).toInt(), 0, 2));
}

} // namespace wp
