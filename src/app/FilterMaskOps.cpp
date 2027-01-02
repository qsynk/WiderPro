#include "app/FilterMaskOps.h"

#include "core/Document.h"
#include "core/Selection.h"

#include <QObject>
#include <QPainter>
#include <QTransform>

namespace wp {

namespace {

    Layer *editableLayer(Document &doc, Uid layerUid)
    {
        Layer *l = doc.scene().findLayer(layerUid);
        if (!l || l->isEffectivelyLocked())
            return nullptr;
        return l;
    }

    bool validEffect(const Layer *l, int effectIndex)
    {
        return l && effectIndex >= 0 && effectIndex < l->effects.size();
    }

    bool validMask(const Layer *l, int effectIndex)
    {
        return validEffect(l, effectIndex) && l->effects[effectIndex].mask.has_value();
    }

} // namespace

LayerMask filterMaskFromSelection(
    const SelectionMask &sel, const Layer &layer, int frame, bool linked)
{
    LayerMask mask;
    mask.enabled = true;
    mask.linked = linked;
    mask.outsideVisible = sel.outsideSelected;

    if (sel.isEmpty()) {
        mask.fill(sel.outsideSelected);
        return mask;
    }

    const int w = sel.alpha.width();
    const int h = sel.alpha.height();
    QImage src(w, h, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) {
        const uchar *in = sel.alpha.constScanLine(y);
        auto *out = reinterpret_cast<QRgb *>(src.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const uchar a = sel.outsideSelected ? uchar(255 - in[x]) : in[x];
            out[x] = qRgba(a, a, a, a);
        }
    }

    const double selScale = sel.scale > 0.0 ? sel.scale : 1.0;
    bool ok = true;
    const QTransform stageToMask = linked ? layer.worldTransform(frame).inverted(&ok) : QTransform();
    if (!ok || stageToMask.isIdentity()) {
        mask.art.bitmap.setImage(src);
        mask.art.bitmap.origin = sel.origin;
        mask.art.bitmap.scale = selScale;
        return mask;
    }

    const QRectF stageRect(sel.origin, QSizeF(w * selScale, h * selScale));
    const QRectF localRect = stageToMask.mapRect(stageRect).adjusted(-selScale, -selScale, selScale, selScale);
    mask.art.bitmap.scale = selScale;
    if (!mask.art.bitmap.ensureCovers(localRect))
        return mask;

    const QTransform srcToStage = QTransform::fromScale(selScale, selScale)
        * QTransform::fromTranslate(sel.origin.x(), sel.origin.y());
    const QTransform localToMaskPix = QTransform::fromTranslate(-mask.art.bitmap.origin.x(), -mask.art.bitmap.origin.y())
        * QTransform::fromScale(1.0 / mask.art.bitmap.scale, 1.0 / mask.art.bitmap.scale);

    QPainter p(&mask.art.bitmap.edit());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.setTransform(srcToStage * stageToMask * localToMaskPix);
    p.drawImage(0, 0, src);
    p.end();
    return mask;
}

bool addFilterMask(
    Document &doc, Uid layerUid, int effectIndex, bool revealAll, bool enterEdit)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validEffect(l, effectIndex) || l->effects[effectIndex].mask.has_value())
        return false;

    const QString text = revealAll ? QObject::tr("Add Filter Mask (Mask Out Area)")
                                   : QObject::tr("Add Filter Mask (Paint Area)");
    doc.modifyLayer(layerUid, text, [effectIndex, revealAll](Layer &x) {
        if (effectIndex < 0 || effectIndex >= x.effects.size())
            return;
        LayerMask m;
        m.fill(revealAll);
        x.effects[effectIndex].mask = m;
    });
    if (enterEdit && doc.currentLayerUid() == layerUid)
        doc.setEditingEffectMask(effectIndex);
    return true;
}

bool addFilterMaskFromSelection(Document &doc, Uid layerUid, int effectIndex, bool enterEdit)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validEffect(l, effectIndex) || !doc.hasSelection())
        return false;

    const LayerMask mask = filterMaskFromSelection(doc.selection(), *l, doc.currentFrame(), true);
    doc.modifyLayer(layerUid, QObject::tr("Add Filter Mask from Selection"),
        [effectIndex, mask](Layer &x) {
            if (effectIndex < 0 || effectIndex >= x.effects.size())
                return;
            x.effects[effectIndex].mask = mask;
        });
    if (enterEdit && doc.currentLayerUid() == layerUid)
        doc.setEditingEffectMask(effectIndex);
    return true;
}

bool applySelectionToFilterMask(Document &doc, Uid layerUid, int effectIndex)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validMask(l, effectIndex) || !doc.hasSelection())
        return false;

    const bool linked = l->effects[effectIndex].mask->linked;
    const bool enabled = l->effects[effectIndex].mask->enabled;
    LayerMask mask = filterMaskFromSelection(doc.selection(), *l, doc.currentFrame(), linked);
    mask.enabled = enabled;

    doc.modifyLayer(layerUid, QObject::tr("Apply Selection to Filter Mask"),
        [effectIndex, mask](Layer &x) {
            if (effectIndex < 0 || effectIndex >= x.effects.size())
                return;
            x.effects[effectIndex].mask = mask;
        });
    return true;
}

bool setFilterMaskEnabled(Document &doc, Uid layerUid, int effectIndex, bool enabled)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validMask(l, effectIndex) || l->effects[effectIndex].mask->enabled == enabled)
        return false;

    const QString text = enabled ? QObject::tr("Enable Filter Mask")
                                 : QObject::tr("Disable Filter Mask");
    doc.modifyLayer(layerUid, text, [effectIndex, enabled](Layer &x) {
        if (effectIndex >= 0 && effectIndex < x.effects.size() && x.effects[effectIndex].mask)
            x.effects[effectIndex].mask->enabled = enabled;
    });
    return true;
}

bool setFilterMaskLinked(Document &doc, Uid layerUid, int effectIndex, bool linked)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validMask(l, effectIndex) || l->effects[effectIndex].mask->linked == linked)
        return false;

    const QString text = linked ? QObject::tr("Link Filter Mask to Layer")
                                : QObject::tr("Unlink Filter Mask from Layer");
    doc.modifyLayer(layerUid, text, [effectIndex, linked](Layer &x) {
        if (effectIndex >= 0 && effectIndex < x.effects.size() && x.effects[effectIndex].mask)
            x.effects[effectIndex].mask->linked = linked;
    });
    return true;
}

bool invertFilterMask(Document &doc, Uid layerUid, int effectIndex)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validMask(l, effectIndex))
        return false;

    doc.modifyLayer(layerUid, QObject::tr("Invert Filter Mask"), [effectIndex](Layer &x) {
        if (effectIndex >= 0 && effectIndex < x.effects.size() && x.effects[effectIndex].mask)
            x.effects[effectIndex].mask->invert();
    });
    return true;
}

bool fillFilterMask(Document &doc, Uid layerUid, int effectIndex, bool visible)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validMask(l, effectIndex))
        return false;

    const QString text = visible ? QObject::tr("Fill Filter Mask")
                                 : QObject::tr("Clear Filter Mask");
    doc.modifyLayer(layerUid, text, [effectIndex, visible](Layer &x) {
        if (effectIndex >= 0 && effectIndex < x.effects.size() && x.effects[effectIndex].mask)
            x.effects[effectIndex].mask->fill(visible);
    });
    return true;
}

bool deleteFilterMask(Document &doc, Uid layerUid, int effectIndex)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!validMask(l, effectIndex))
        return false;

    if (doc.currentLayerUid() == layerUid && doc.editingEffectMask() == effectIndex)
        doc.setEditingEffectMask(-1);
    doc.modifyLayer(layerUid, QObject::tr("Delete Filter Mask"), [effectIndex](Layer &x) {
        if (effectIndex >= 0 && effectIndex < x.effects.size())
            x.effects[effectIndex].mask.reset();
    });
    return true;
}

bool createFilterMaskEffect(Document &doc, Uid layerUid, LayerEffect::Type type,
    bool revealAll, bool fromSelection, bool enterEdit)
{
    Layer *l = editableLayer(doc, layerUid);
    if (!l)
        return false;

    LayerEffect fx = LayerEffect::create(type);
    if (fromSelection && doc.hasSelection()) {
        fx.mask = filterMaskFromSelection(doc.selection(), *l, doc.currentFrame(), true);
    } else {
        LayerMask m;
        m.fill(revealAll);
        fx.mask = m;
    }

    const int newIndex = int(l->effects.size());
    doc.modifyLayer(layerUid,
        QObject::tr("Add %1 Filter Mask").arg(LayerEffect::typeName(type)),
        [fx](Layer &x) { x.effects.push_back(fx); });
    if (enterEdit && doc.currentLayerUid() == layerUid)
        doc.setEditingEffectMask(newIndex);
    return true;
}

} // namespace wp
