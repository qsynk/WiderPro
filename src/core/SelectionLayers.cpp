#include "core/SelectionLayers.h"

#include <QCoreApplication>

namespace wp::selectionlayer {

Layer *save(Document &doc, const QString &name)
{
    const SelectionMask &sel = doc.selection();
    if (sel.isEmpty())
        return nullptr;
    const QString text = QCoreApplication::translate("wp::selectionlayer", "Save Selection as Layer");
    auto layer = std::make_unique<Layer>(LayerType::Drawing,
        doc.scene().uniqueLayerName(
            name.isEmpty() ? QCoreApplication::translate("wp::selectionlayer", "Selection") : name));
    layer->uid = newUid();
    layer->visible = false;
    layer->selectionStore = true;
    layer->selectionOutside = sel.outsideSelected;
    layer->artMode.fill(ArtMode::Bitmap);

    // Alpha8 selection -> black premultiplied pixels with that alpha.
    QImage img(sel.alpha.size(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < img.height(); ++y) {
        const uchar *src = sel.alpha.constScanLine(y);
        QRgb *dst = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x)
            dst[x] = qRgba(0, 0, 0, src[x]);
    }
    Drawing d;
    d.name = QStringLiteral("1");
    BitmapCanvas &bc = d.art[int(ArtLayer::Line)].bitmap;
    bc.setImage(img);
    bc.origin = sel.origin;
    bc.scale = sel.scale;
    layer->drawings[d.name] = d;
    layer->exposure = QVector<QString>(doc.scene().frameCount, d.name);

    const Uid keep = doc.currentLayerUid();
    Layer *l = doc.insertLayer(std::move(layer), doc.scene().root->uid, 0, text);
    if (keep && doc.layer(keep))
        doc.setCurrentLayer(keep);
    return l;
}

bool load(Document &doc, Uid uid, SelectionMask::Op op)
{
    const Layer *l = doc.layer(uid);
    if (!l || !l->selectionStore)
        return false;
    const Drawing *d = l->drawingAt(0);
    if (!d)
        d = l->drawings.empty() ? nullptr : &l->drawings.begin()->second;
    const BitmapCanvas *bc = d ? &d->art[int(ArtLayer::Line)].bitmap : nullptr;
    SelectionMask m;
    if (bc && !bc->isNull()) {
        m = SelectionMask::fromImage(bc->image(), bc->origin, bc->scale);
        m.outsideSelected = l->selectionOutside;
    }
    SelectionMask result = m;
    if (op != SelectionMask::Op::Replace && !doc.selection().isEmpty())
        result = doc.selection().combine(m, op);
    doc.setSelection(result, QCoreApplication::translate("wp::selectionlayer", "Load Selection from Layer"));
    return true;
}

QVector<Uid> layers(const Document &doc)
{
    QVector<Uid> out;
    for (const Layer *l : doc.scene().layersInOrder())
        if (l->selectionStore)
            out.push_back(l->uid);
    return out;
}

} // namespace wp::selectionlayer
