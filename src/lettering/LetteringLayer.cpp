#include "lettering/Lettering.h"

#include "core/Document.h"
#include "core/Scene.h"

#include <QCoreApplication>

#include <memory>

namespace wp::lettering {

namespace {

    QString layerName() { return QCoreApplication::translate("wp::Lettering", "Lettering"); }

    bool takesShapes(const Layer &l, ArtLayer art)
    {
        return l.isDrawingLayer() && l.artMode[size_t(int(art))] == ArtMode::Vector && !l.isEffectivelyLocked()
            && l.isEffectivelyVisible();
    }

    // The layer to use without making one, or 0.
    Uid there(const Document &doc)
    {
        const ArtLayer art = doc.currentArtLayer();
        const Layer *current = doc.currentLayer();
        if (current && !doc.currentSubLayer() && takesShapes(*current, art))
            return current->uid;
        for (const Layer *l : doc.scene().layersInOrder())
            if (l->name.startsWith(layerName()) && takesShapes(*l, art))
                return l->uid;
        return 0;
    }

} // namespace

bool needsLetteringLayer(const Document &doc)
{
    return !doc.editingMask() && !there(doc);
}

Uid useLetteringLayer(Document &doc, QString *why)
{
    if (doc.editingMask()) {
        if (why)
            *why = QCoreApplication::translate("wp::Lettering", "Leave the mask to add words.");
        return 0;
    }
    if (const Uid uid = there(doc)) {
        doc.setCurrentLayer(uid);
        return uid;
    }
    const Layer *current = doc.currentLayer();
    const Layer *parent = current && current->parent && !current->parent->isEffectivelyLocked()
        ? current->parent
        : doc.rootLayer();
    const int index = current && current->parent == parent ? current->indexInParent() : 0;
    auto layer = std::make_unique<Layer>(LayerType::Drawing, doc.scene().uniqueLayerName(layerName()));
    layer->artMode.fill(ArtMode::Vector);
    Drawing d;
    d.name = QStringLiteral("1");
    layer->drawings[d.name] = d;
    layer->resizeExposure(doc.scene().frameCount);
    for (int frame = doc.currentFrame(); frame < doc.scene().frameCount; ++frame)
        layer->exposure[frame] = d.name;
    layer->followLength = true;
    Layer *added = doc.insertLayer(std::move(layer), parent->uid, index,
        QCoreApplication::translate("wp::Lettering", "Add Lettering Layer"));
    if (!added)
        return 0;
    const Uid uid = added->uid;
    doc.setCurrentLayer(uid);
    return uid;
}

} // namespace wp::lettering
