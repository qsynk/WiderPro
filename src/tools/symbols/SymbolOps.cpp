#include "tools/symbols/SymbolOps.h"

#include "app/LayerOps.h"
#include "core/Document.h"
#include "core/Selection.h"
#include "core/Symbols.h"

#include <QCoreApplication>

namespace wp::symbolops {

namespace {

    // Moves what lies inside the selection from `rest` into `part`.
    bool takeSelected(ArtContent &rest, ArtContent &part, const SelectionMask &selection,
        const QTransform &toStage)
    {
        bool any = false;
        const auto chosen = [&](const QRectF &box) {
            return selection.coverageAt(toStage.map(box.center())) >= 0.5;
        };
        for (qsizetype i = 0; i < rest.fills.size();) {
            if (chosen(rest.fills[i].path.boundingRect())) {
                part.fills << rest.fills.takeAt(i);
                any = true;
            } else {
                ++i;
            }
        }
        for (qsizetype i = 0; i < rest.strokes.size();) {
            if (chosen(rest.strokes[i].bounds())) {
                part.strokes << rest.strokes.takeAt(i);
                any = true;
            } else {
                ++i;
            }
        }
        if (!rest.bitmap.isNull()) {
            part.bitmap = rest.bitmap;
            clipBitmapToSelection(part.bitmap, nullptr, selection, toStage);
            const BitmapCanvas whole = rest.bitmap;
            rest.bitmap.edit().fill(Qt::transparent);
            clipBitmapToSelection(rest.bitmap, &whole, selection, toStage);
            if (part.bitmap.image() != QImage() && ArtContent { {}, {}, part.bitmap }.isEmpty())
                part.bitmap = BitmapCanvas();
            else
                any = any || whole.image() != rest.bitmap.image();
        }
        return any;
    }

} // namespace

bool canMake(const Document &doc)
{
    const Layer *l = doc.currentLayer();
    return l && l != doc.rootLayer() && !l->selectionStore;
}

Layer *makeFromChoice(Document &doc, const QString &name, QString *error)
{
    Layer *layer = doc.currentLayer();
    const QVector<Uid> chosen = layerops::targets(doc, doc.currentLayerUid());
    if (!layer || !doc.hasSelection() || !layer->isDrawingLayer() || chosen.size() > 1)
        return symbols::make(doc, chosen, name, error);
    const int frame = doc.currentFrame();
    const Drawing *drawing = layer->drawingAt(layer->sourceFrame(frame));
    const auto nothing = [error] {
        if (error)
            *error = QCoreApplication::translate("wp::Symbols", "Nothing of this drawing is selected.");
        return nullptr;
    };
    if (!drawing || layer->isEffectivelyLocked())
        return nothing();
    const QTransform toStage = layer->worldTransform(frame);
    Drawing rest = *drawing;
    Drawing part;
    part.name = drawing->name;
    part.pivot = drawing->pivot;
    bool any = false;
    for (int i = 0; i < kArtLayerCount; ++i)
        any |= takeSelected(rest.art[size_t(i)], part.art[size_t(i)], doc.selection(), toStage);
    for (auto &[uid, art] : rest.subArt)
        any |= takeSelected(art, part.subArt[uid], doc.selection(), toStage);
    if (!any)
        return nothing();

    auto cut = std::make_unique<Layer>(LayerType::Drawing,
        doc.scene().uniqueLayerName(name.isEmpty() ? layer->name : name));
    cut->artMode = layer->artMode;
    cut->subLayers = layer->subLayers;
    cut->transform = layer->transform;
    cut->drawings.emplace(part.name, std::move(part));
    cut->exposure = QVector<QString>(doc.scene().frameCount, drawing->name);
    const Uid parent = layer->parent->uid;
    const int at = layer->indexInParent();
    doc.beginMacro(QCoreApplication::translate("wp::Symbols", "Make a Symbol"));
    doc.setDrawing(layer->uid, rest, QCoreApplication::translate("wp::Symbols", "Make a Symbol"));
    doc.clearSelection();
    Layer *added = doc.insertLayer(std::move(cut), parent, at,
        QCoreApplication::translate("wp::Symbols", "Make a Symbol"));
    Layer *made = added ? symbols::make(doc, { added->uid }, name, error) : nullptr;
    doc.endMacro();
    return made;
}

} // namespace wp::symbolops
