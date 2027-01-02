#include "tools/SelectionSteps.h"

#include "core/Document.h"
#include "tools/ToolSupport.h"
#include "tools/select/EditTools.h"

#include <QCoreApplication>
#include <QPainter>

namespace wp::selsteps {

namespace {
    QString tr(const char *text)
    {
        return QCoreApplication::translate("wp::SelectionBar", text);
    }

    bool paintArea(Document &doc, CutterTool *cutter, bool clear, QString *why)
    {
        QString reason;
        if (!doc.hasSelection())
            return false;
        if (!doc.canEditCurrentLayer(&reason)) {
            if (why)
                *why = reason;
            return false;
        }
        const QPainterPath outline = doc.selection().outline();
        DrawingEdit edit(&doc);
        if (!edit.begin(&reason, !clear)) {
            if (why)
                *why = reason;
            return false;
        }
        if (clear && edit.artMode() == ArtMode::Vector) {
            edit.cancel();
            return cutter && cutter->cutArea(outline);
        }
        const QColor colour = doc.scene().palettes.colorOf(doc.currentColor());
        if (edit.artMode() == ArtMode::Vector) {
            FillRegion region;
            region.uid = newUid();
            region.color = doc.currentColor();
            region.path = edit.stageToLocal().map(outline);
            edit.art().fills << region;
        } else {
            // The whole of it is painted; committing keeps what is selected.
            BitmapCanvas &bm = edit.art().bitmap;
            if (clear && bm.isNull()) {
                edit.cancel();
                return false;
            }
            if (!clear) {
                QRectF area = doc.selection().bounds();
                if (doc.selection().outsideSelected)
                    area = area.united(doc.scene().cameraRect());
                bm.ensureCovers(edit.stageToLocal().mapRect(area).adjusted(-2, -2, 2, 2));
            }
            QPainter p(&bm.image);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(bm.image.rect(), clear ? QColor(Qt::transparent) : colour);
        }
        edit.touch();
        edit.commit(clear ? tr("Clear Selected Area") : tr("Fill Selection"));
        return true;
    }
}

bool fill(Document &doc, QString *why)
{
    return paintArea(doc, nullptr, false, why);
}

bool clear(Document &doc, CutterTool *cutter, QString *why)
{
    return paintArea(doc, cutter, true, why);
}

bool copyToLayer(Document &doc, QString *why)
{
    if (!doc.hasSelection())
        return false;
    Layer *from = doc.currentLayer();
    const Drawing *drawing = doc.currentDrawing();
    if (!from || !from->isDrawingLayer() || !drawing || !from->parent)
        return false;
    const int frame = doc.currentFrame();
    const QTransform toStage = from->worldTransform(frame);
    const SelectionMask selection = doc.selection();

    auto layer = std::make_unique<Layer>(LayerType::Drawing,
        doc.scene().uniqueLayerName(tr("%1 copy").arg(from->name)));
    layer->artMode = from->artMode;
    layer->transform = from->transform;
    Drawing copy;
    copy.name = QStringLiteral("1");
    bool any = false;
    for (int a = 0; a < kArtLayerCount; ++a) {
        const BitmapCanvas &source = drawing->art[a].bitmap;
        if (source.isNull())
            continue;
        BitmapCanvas cut = source;
        cut.image = source.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        bool kept = false;
        for (int y = 0; y < cut.image.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(cut.image.scanLine(y));
            for (int x = 0; x < cut.image.width(); ++x) {
                if (!line[x])
                    continue;
                const int in = selection.valueAt(toStage.map(source.toLocal(QPointF(x + 0.5, y + 0.5))));
                // Premultiplied: every channel takes the same share.
                const QRgb p = line[x];
                line[x] = qRgba(qRed(p) * in / 255, qGreen(p) * in / 255, qBlue(p) * in / 255,
                    qAlpha(p) * in / 255);
                kept = kept || line[x];
            }
        }
        if (kept) {
            copy.art[a].bitmap = cut;
            any = true;
        }
    }
    if (!any) {
        if (why)
            *why = tr("There are no pixels of this layer in the selection.");
        return false;
    }
    layer->drawings.emplace(copy.name, copy);
    const QString shown = from->drawingNameAt(frame);
    layer->exposure.resize(from->exposure.size());
    for (int i = 0; i < from->exposure.size(); ++i)
        if (from->exposure[i] == shown)
            layer->exposure[i] = copy.name;
    return doc.insertLayer(std::move(layer), from->parent->uid, from->indexInParent(),
               tr("Copy to New Layer"))
        != nullptr;
}

} // namespace wp::selsteps
