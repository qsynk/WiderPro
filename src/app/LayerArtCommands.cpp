#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "render/Renderer.h"

#include <QMainWindow>
#include <QPainter>
#include <QProgressDialog>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <vector>

namespace wp {
namespace {

    Layer *adjacent(const AppContext &ctx, int step)
    {
        if (!ctx.doc)
            return nullptr;
        const auto rows = ctx.doc->scene().layersInOrder(true);
        int i = int(rows.indexOf(ctx.doc->currentLayer()));
        if (i < 0)
            return nullptr;
        for (i += step; i >= 0 && i < rows.size(); i += step) {
            bool hidden = false;
            if (ctx.doc->viewOptions().hideShyLayers) {
                for (Layer *a = rows[i]; a && a->parent; a = a->parent)
                    hidden |= a->shy;
            }
            if (!hidden)
                return rows[i];
        }
        return nullptr;
    }

    void selectAdjacent(const AppContext &ctx, int step)
    {
        if (Layer *next = adjacent(ctx, step))
            ctx.doc->setCurrentLayer(next->uid);
    }

    bool editable(const AppContext &ctx)
    {
        return ctx.doc && !ctx.doc->editingMask() && ctx.doc->canEditCurrentLayer()
            && !ctx.doc->currentLayer()->selectionStore;
    }

    enum class Change { Rasterize, Recolour };

    // Build the whole change before pushing any undo commands. An oversized cel
    // must never leave the layer half converted or clear its original vectors.
    bool convertArt(ArtContent &art, const PaletteList &palettes, Change change, QColor colour,
        qint64 &remaining, bool &changed)
    {
        if (change == Change::Recolour) {
            if (art.bitmap.isNull())
                return true;
            QImage &image = art.bitmap.edit();
            if (image.sizeInBytes() > remaining)
                return false;
            remaining -= image.sizeInBytes();
            colour.setAlpha(255);
            QPainter painter(&image);
            if (!painter.isActive())
                return false;
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(image.rect(), colour);
            changed = true;
            return true;
        }
        if (art.strokes.isEmpty() && art.fills.isEmpty())
            return true;
        const QRectF bounds = art.bounds();
        if (!bounds.isEmpty()) {
            const double scale = art.bitmap.isNull() ? 1.0 : std::min(1.0, art.bitmap.scale);
            if (scale <= 0 || !std::isfinite(scale))
                return false;
            const double x = std::floor(bounds.left() / scale) - 2;
            const double y = std::floor(bounds.top() / scale) - 2;
            const double w = std::ceil(bounds.right() / scale) - x + 2;
            const double h = std::ceil(bounds.bottom() / scale) - y + 2;
            if (!(w > 0 && h > 0 && w <= 32767 && h <= 32767 && w * h * 4 <= remaining))
                return false;
            QImage image(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
            if (image.isNull())
                return false;
            remaining -= image.sizeInBytes();
            image.fill(Qt::transparent);
            {
                QPainter p(&image);
                p.setRenderHint(QPainter::Antialiasing);
                p.translate(-x, -y);
                p.scale(1 / scale, 1 / scale);
                Renderer::drawArt(p, art, palettes);
            }
            art.bitmap = { image, QPointF(x * scale, y * scale), scale };
        }
        art.strokes.clear();
        art.fills.clear();
        changed = true;
        return true;
    }

    void convert(const AppContext &ctx, Change change)
    {
        if (!editable(ctx))
            return;
        Document &doc = *ctx.doc;
        const Layer *layer = doc.currentLayer();
        const Uid uid = layer->uid;
        const auto serial = doc.editSerial();
        const bool raster = change == Change::Rasterize;
        const QString text
            = raster ? QObject::tr("Rasterize Layer") : QObject::tr("Convert to Drawing Colour");
        auto report = [&](const QString &message) {
            if (ctx.window)
                ctx.window->statusBar()->showMessage(message, 5000);
        };
        const auto &palettes = doc.scene().palettes;
        const QColor colour = palettes.colorOf(doc.currentColor());
        std::vector<Drawing> updates;
        qint64 remaining = qint64(512) * 1024 * 1024;
        QProgressDialog progress(
            text, QObject::tr("Cancel"), 0, int(layer->drawings.size()), ctx.window);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(350);
        int done = 0;
        for (const auto &[name, original] : layer->drawings) {
            progress.setValue(done++);
            if (progress.wasCanceled() || doc.editSerial() != serial)
                return;
            Drawing d = original;
            bool changed = false;
            auto apply = [&](ArtContent &art) {
                if (convertArt(art, palettes, change, colour, remaining, changed))
                    return true;
                report(QObject::tr("The layer is too large to convert. No drawings were changed."));
                return false;
            };
            for (auto &art : d.art)
                if (!apply(art))
                    return;
            for (auto &[id, art] : d.subArt) {
                const auto *sub = layer->subLayer(id);
                if (sub && !sub->locked && !apply(art))
                    return;
            }
            if (changed)
                updates.push_back(std::move(d));
        }
        const bool switchMode = raster
            && (std::any_of(layer->artMode.begin(), layer->artMode.end(),
                    [](ArtMode m) { return m == ArtMode::Vector; })
                || std::any_of(layer->subLayers.cbegin(), layer->subLayers.cend(),
                    [](const SubLayerDef &s) { return !s.locked && s.mode == ArtMode::Vector; }));
        if (updates.empty() && !switchMode) {
            report(raster ? QObject::tr("The layer is already rasterized.")
                          : QObject::tr("There are no bitmap pixels to recolour."));
            return;
        }
        doc.beginMacro(text);
        for (const Drawing &drawing : updates)
            doc.setDrawing(uid, drawing, text);
        if (switchMode)
            doc.modifyLayer(uid, text, [](Layer &l) {
                l.artMode.fill(ArtMode::Bitmap);
                for (SubLayerDef &sub : l.subLayers)
                    if (!sub.locked)
                        sub.mode = ArtMode::Bitmap;
            });
        doc.endMacro();
    }

} // namespace

// Menu enabled states are refreshed on menu open. Keep the shortcuts active
// at either end so the opposite direction works immediately after moving.
WP_REGISTER_COMMAND({ "layer.selectAbove", QT_TRANSLATE_NOOP("wp::Commands", "Select Layer Above"),
    "Layer/Arrange", 320, "Ctrl+Up", [](const AppContext &c) { selectAdjacent(c, -1); } })
WP_REGISTER_COMMAND({ "layer.selectBelow", QT_TRANSLATE_NOOP("wp::Commands", "Select Layer Below"),
    "Layer/Arrange", 321, "Ctrl+Down", [](const AppContext &c) { selectAdjacent(c, 1); } })
WP_REGISTER_COMMAND({ "layer.rasterize", QT_TRANSLATE_NOOP("wp::Commands", "Rasterize Layer"),
    "Layer", 330, { }, [](const AppContext &c) { convert(c, Change::Rasterize); }, editable })
WP_REGISTER_COMMAND(
    { "layer.convertToDrawingColor", QT_TRANSLATE_NOOP("wp::Commands", "Convert to Drawing Colour"),
        "Layer", 331, { }, [](const AppContext &c) { convert(c, Change::Recolour); }, editable })

} // namespace wp
