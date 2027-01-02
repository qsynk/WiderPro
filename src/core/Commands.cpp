#include "core/Commands.h"

#include "core/Document.h"

namespace wp {

LayerProps LayerProps::from(const Layer &l)
{
    LayerProps p;
    p.name = l.name;
    p.visible = l.visible;
    p.locked = l.locked;
    p.shy = l.shy;
    p.tagColor = l.tagColor;
    p.blend = l.blend;
    p.transform = l.transform;
    p.effects = l.effects;
    p.generator = l.generator;
    p.instance = l.instance;
    p.artMode = l.artMode;
    p.subLayers = l.subLayers;
    p.cellNotes = l.cellNotes;
    p.charts = l.charts;
    p.type = l.type;
    p.mask = l.mask;
    p.clipToBelow = l.clipToBelow;
    p.lockAlpha = l.lockAlpha;
    p.reference = l.reference;
    p.draft = l.draft;
    p.tint = l.tint;
    p.tintAmount = l.tintAmount;
    p.followLength = l.followLength;
    p.selectionStore = l.selectionStore;
    p.selectionOutside = l.selectionOutside;
    p.correction = l.correction;
    p.fileSource = l.fileSource;
    p.fileDrawing = l.fileDrawing;
    p.fileScale = l.fileScale;
    p.playback = l.playback;
    p.monochrome = l.monochrome;
    p.wrapAround = l.wrapAround;
    p.wrapTileWidth = l.wrapTileWidth;
    p.wrapTileHeight = l.wrapTileHeight;
    p.comic = l.comic;
    return p;
}

void LayerProps::applyTo(Layer &l) const
{
    l.name = name;
    l.visible = visible;
    l.locked = locked;
    l.shy = shy;
    l.tagColor = tagColor;
    l.blend = blend;
    l.transform = transform;
    l.effects = effects;
    l.generator = generator;
    l.instance = instance;
    l.artMode = artMode;
    l.subLayers = subLayers;
    l.cellNotes = cellNotes;
    l.charts = charts;
    l.type = type;
    l.mask = mask;
    l.clipToBelow = clipToBelow;
    l.lockAlpha = lockAlpha;
    l.reference = reference;
    l.draft = draft;
    l.tint = tint;
    l.tintAmount = tintAmount;
    l.followLength = followLength;
    l.selectionStore = selectionStore;
    l.selectionOutside = selectionOutside;
    l.correction = correction;
    l.fileSource = fileSource;
    l.fileDrawing = fileDrawing;
    l.fileScale = fileScale;
    l.playback = playback;
    l.monochrome = monochrome;
    l.wrapAround = wrapAround;
    l.wrapTileWidth = wrapTileWidth;
    l.wrapTileHeight = wrapTileHeight;
    l.comic = comic;
}

AddLayerCommand::AddLayerCommand(
    Document *doc, std::unique_ptr<Layer> layer, Uid parent, int index, const QString &text)
    : QUndoCommand(text)
    , m_doc(doc)
    , m_layer(std::move(layer))
    , m_raw(m_layer.get())
    , m_parent(parent)
    , m_index(index)
{
}

void AddLayerCommand::redo()
{
    Layer *parent = m_doc->layer(m_parent);
    if (!parent || !m_layer)
        return;
    m_layer->resizeExposure(m_doc->scene().frameCount);
    m_raw = parent->addChild(std::move(m_layer), m_index);
    m_index = m_raw->indexInParent();
    m_doc->notifyLayersChanged();
    m_doc->setCurrentLayer(m_raw->uid);
}

void AddLayerCommand::undo()
{
    Layer *parent = m_doc->layer(m_parent);
    if (!parent)
        return;
    m_layer = parent->takeChild(m_index);
    m_doc->notifyLayersChanged();
}

RemoveLayerCommand::RemoveLayerCommand(Document *doc, Uid uid, const QString &text)
    : QUndoCommand(text)
    , m_doc(doc)
    , m_uid(uid)
{
    if (Layer *l = doc->layer(uid); l && l->parent) {
        m_parent = l->parent->uid;
        m_index = l->indexInParent();
    }
}

void RemoveLayerCommand::redo()
{
    Layer *parent = m_doc->layer(m_parent);
    if (!parent || m_index < 0)
        return;
    m_layer = parent->takeChild(m_index);
    m_doc->notifyLayersChanged();
}

void RemoveLayerCommand::undo()
{
    Layer *parent = m_doc->layer(m_parent);
    if (!parent || !m_layer)
        return;
    parent->addChild(std::move(m_layer), m_index);
    m_doc->notifyLayersChanged();
    m_doc->setCurrentLayer(m_uid);
}

MoveLayerCommand::MoveLayerCommand(
    Document *doc, Uid uid, Uid newParent, int newIndex, const QString &text)
    : QUndoCommand(text)
    , m_doc(doc)
    , m_uid(uid)
    , m_newParent(newParent)
    , m_newIndex(newIndex)
{
    if (Layer *l = doc->layer(uid); l && l->parent) {
        m_oldParent = l->parent->uid;
        m_oldIndex = l->indexInParent();
    }
}

void MoveLayerCommand::move(Uid toParent, int toIndex)
{
    Layer *l = m_doc->layer(m_uid);
    Layer *target = m_doc->layer(toParent);
    if (!l || !l->parent || !target || l == target || l->isAncestorOf(target))
        return;
    std::unique_ptr<Layer> owned = l->parent->takeChild(l->indexInParent());
    target->addChild(std::move(owned), toIndex);
    m_doc->notifyLayersChanged();
}

void MoveLayerCommand::redo()
{
    move(m_newParent, m_newIndex);
}

void MoveLayerCommand::undo()
{
    move(m_oldParent, m_oldIndex);
}

} // namespace wp
