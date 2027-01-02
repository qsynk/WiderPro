#include "app/LayerOps.h"

#include "core/Commands.h"

#include <QCoreApplication>
#include <QSettings>
#include <QUndoCommand>

#include <algorithm>

namespace wp::layerops {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::LayerOps", text); }

    class OpacityCommand : public QUndoCommand {
    public:
        struct Item {
            Uid uid;
            LayerTransform before, after;
        };

        OpacityCommand(Document *doc, QVector<Item> items, int drag, int frame)
            : QUndoCommand(tr("Layer Opacity"))
            , m_doc(doc)
            , m_items(std::move(items))
            , m_drag(drag)
            , m_frame(frame)
        {
        }
        void redo() override { apply(false); }
        void undo() override { apply(true); }
        int id() const override { return m_drag ? 0x1a7e0000 : -1; }
        bool mergeWith(const QUndoCommand *other) override
        {
            const auto *o = static_cast<const OpacityCommand *>(other);
            if (o->m_drag != m_drag || o->m_frame != m_frame || o->m_items.size() != m_items.size())
                return false;
            for (int i = 0; i < m_items.size(); ++i) {
                if (m_items[i].uid != o->m_items[i].uid)
                    return false;
            }
            for (int i = 0; i < m_items.size(); ++i)
                m_items[i].after = o->m_items[i].after;
            return true;
        }

    private:
        void apply(bool back)
        {
            for (const Item &item : m_items) {
                if (Layer *l = m_doc->scene().findLayer(item.uid)) {
                    l->transform = back ? item.before : item.after;
                    m_doc->notifyLayerChanged(item.uid);
                }
            }
        }
        Document *m_doc;
        QVector<Item> m_items;
        int m_drag;
        int m_frame;
    };

    class PropsCommand : public QUndoCommand {
    public:
        struct Item {
            Uid uid;
            LayerProps before, after;
        };

        PropsCommand(Document *doc, const QString &text, QVector<Item> items, int drag)
            : QUndoCommand(text)
            , m_doc(doc)
            , m_items(std::move(items))
            , m_drag(drag)
        {
        }
        void redo() override { apply(false); }
        void undo() override { apply(true); }
        int id() const override { return 0x1a7e0001; }
        bool mergeWith(const QUndoCommand *other) override
        {
            const auto *o = static_cast<const PropsCommand *>(other);
            if (o->m_drag != m_drag || o->m_items.size() != m_items.size())
                return false;
            for (int i = 0; i < m_items.size(); ++i) {
                if (m_items[i].uid != o->m_items[i].uid)
                    return false;
            }
            for (int i = 0; i < m_items.size(); ++i)
                m_items[i].after = o->m_items[i].after;
            return true;
        }

    private:
        void apply(bool back)
        {
            for (const Item &item : m_items) {
                if (Layer *l = m_doc->scene().findLayer(item.uid)) {
                    (back ? item.before : item.after).applyTo(*l);
                    m_doc->notifyLayerChanged(item.uid);
                }
            }
        }
        Document *m_doc;
        QVector<Item> m_items;
        int m_drag;
    };

} // namespace

void modifyDragged(Document &doc, const QVector<Uid> &uids, const QString &text,
    const std::function<void(Layer &)> &fn, int drag)
{
    QVector<PropsCommand::Item> items;
    for (Uid uid : uids) {
        if (Layer *l = doc.layer(uid)) {
            PropsCommand::Item item { uid, LayerProps::from(*l), {} };
            fn(*l);
            item.after = LayerProps::from(*l);
            items.push_back(std::move(item));
        }
    }
    if (!items.isEmpty())
        doc.undoStack()->push(new PropsCommand(&doc, text, std::move(items), drag));
}

namespace {

    // Holds the last drawing of a layer to the end, as part of the open step.
    void holdToEnd(Document &doc, Uid uid)
    {
        const Layer *l = doc.layer(uid);
        QVector<QString> exposure = l->exposure;
        Layer::holdLastDrawing(exposure);
        if (exposure != l->exposure)
            doc.setExposure(uid, exposure, tr("Follow Scene Length"));
    }

} // namespace

void setFollowLength(Document &doc, const QVector<Uid> &uids, bool on)
{
    const QString text = tr("Follow Scene Length");
    doc.beginMacro(text);
    for (Uid uid : uids) {
        const Layer *l = doc.layer(uid);
        if (!l || !l->isDrawingLayer())
            continue;
        doc.modifyLayer(uid, text, [on](Layer &x) {
            x.followLength = on;
            if (on)
                x.playback = {};
        });
        if (on)
            holdToEnd(doc, uid);
    }
    doc.endMacro();
}

void setLoop(Document &doc, const QVector<Uid> &uids, bool on)
{
    modify(doc, uids, on ? tr("Loop Drawings") : tr("Stop Looping"), [on](Layer &x) {
        if (!x.isDrawingLayer())
            return;
        x.playback = {};
        if (!on)
            return;
        x.followLength = false;
        int first = 0;
        int last = int(x.exposure.size()) - 1;
        while (first < last && x.exposure[first].isEmpty())
            ++first;
        while (last > first && x.exposure[last].isEmpty())
            --last;
        x.playback.mode = CelPlayback::Mode::Offset;
        x.playback.first = first;
        x.playback.last = last;
    });
}

QVector<Uid> inOrder(const Document &doc, const QVector<Uid> &uids)
{
    QVector<Uid> out;
    if (uids.size() == 1)
        return doc.layer(uids.first()) ? uids : out;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (uids.contains(l->uid))
            out.push_back(l->uid);
    }
    return out;
}

QVector<Uid> selected(const Document &doc)
{
    const Uid current = doc.currentLayerUid();
    for (const QVector<Uid> &chosen : { doc.layerSelection(), doc.cellSelection().layers }) {
        if (chosen.size() > 1 && chosen.contains(current)) {
            const QVector<Uid> out = inOrder(doc, chosen);
            if (out.size() > 1)
                return out;
        }
    }
    return doc.currentLayer() ? QVector<Uid> { current } : QVector<Uid> {};
}

QVector<Uid> targets(const Document &doc, Uid uid)
{
    const QVector<Uid> chosen = doc.layerSelection();
    if (chosen.size() > 1 && chosen.contains(uid))
        return inOrder(doc, chosen);
    return doc.layer(uid) ? QVector<Uid> { uid } : QVector<Uid> {};
}

QVector<Uid> outermost(const Document &doc, const QVector<Uid> &uids)
{
    QVector<Uid> out;
    for (Uid uid : uids) {
        const Layer *l = doc.layer(uid);
        if (!l || l == doc.rootLayer())
            continue;
        bool inside = false;
        for (const Layer *p = l->parent; p && !inside; p = p->parent)
            inside = p != doc.rootLayer() && uids.contains(p->uid);
        if (!inside)
            out.push_back(uid);
    }
    return out;
}

void modify(Document &doc, const QVector<Uid> &uids, const QString &text,
    const std::function<void(Layer &)> &fn)
{
    if (uids.isEmpty())
        return;
    if (uids.size() > 1)
        doc.beginMacro(text);
    for (Uid uid : uids)
        doc.modifyLayer(uid, text, fn);
    if (uids.size() > 1)
        doc.endMacro();
}

int newDragSerial()
{
    static int serial = 0;
    return ++serial;
}

void setOpacity(Document &doc, const QVector<Uid> &uids, double percent, int drag)
{
    percent = std::clamp(percent, 0.0, 100.0);
    const int frame = doc.currentFrame();
    const bool animate = doc.viewOptions().animateMode;
    QVector<OpacityCommand::Item> items;
    bool changes = false;
    for (Uid uid : uids) {
        const Layer *l = doc.layer(uid);
        if (!l)
            continue;
        OpacityCommand::Item item { uid, l->transform, l->transform };
        AnimatedValue &v = item.after.channel(Channel::Opacity);
        changes = changes || l->transform.opacityAt(frame) * 100.0 != percent
            || ((animate || v.isAnimated()) && !l->transform.hasKeyAt(frame));
        v.setValue(frame, percent, animate || v.isAnimated());
        items.push_back(std::move(item));
    }
    if (changes && !items.isEmpty())
        doc.undoStack()->push(new OpacityCommand(&doc, std::move(items), drag, frame));
}

void remove(Document &doc, const QVector<Uid> &uids)
{
    const QVector<Uid> list = outermost(doc, uids);
    if (list.isEmpty())
        return;
    if (list.size() > 1)
        doc.beginMacro(tr("Delete Layers"));
    for (Uid uid : list)
        doc.removeLayer(uid);
    if (list.size() > 1)
        doc.endMacro();
}

void duplicate(Document &doc, const QVector<Uid> &uids)
{
    const QVector<Uid> list = outermost(doc, inOrder(doc, uids));
    if (list.isEmpty())
        return;
    if (list.size() > 1)
        doc.beginMacro(tr("Duplicate Layers"));
    QVector<Uid> copies;
    for (Uid uid : list) {
        if (const Layer *copy = doc.duplicateLayer(uid))
            copies.push_back(copy->uid);
    }
    if (list.size() > 1)
        doc.endMacro();
    doc.setLayerSelection(copies);
    if (!copies.isEmpty())
        doc.setCurrentLayer(copies.first());
}

bool move(Document &doc, const QVector<Uid> &uids, Uid parentUid, Uid before)
{
    Layer *parent = doc.layer(parentUid);
    if (!parent || (parent != doc.rootLayer() && !parent->isContainer()))
        return false;
    QVector<Uid> list;
    for (Uid uid : outermost(doc, inOrder(doc, uids))) {
        const Layer *l = doc.layer(uid);
        if (l != parent && !l->isAncestorOf(parent))
            list.push_back(uid);
    }
    if (list.isEmpty())
        return false;
    // The anchor must stay put: take the next layer that is not moved.
    const Layer *anchor = before ? doc.layer(before) : nullptr;
    while (anchor && list.contains(anchor->uid)) {
        const int next = anchor->indexInParent() + 1;
        anchor = next < int(parent->children.size()) ? parent->children[size_t(next)].get()
                                                     : nullptr;
    }
    const Uid anchorUid = anchor ? anchor->uid : 0;
    auto indexFor = [&doc, parentUid, anchorUid](const Layer *l) {
        const Layer *p = doc.layer(parentUid);
        const Layer *a = anchorUid ? doc.layer(anchorUid) : nullptr;
        int index = a ? a->indexInParent() : int(p->children.size());
        if (l->parent == p && l->indexInParent() < index)
            --index;
        return index;
    };
    const bool single = list.size() == 1;
    if (single) {
        const Layer *l = doc.layer(list.first());
        if (l->parent == parent && indexFor(l) == l->indexInParent())
            return false;
    } else {
        doc.beginMacro(tr("Move Layers"));
    }
    for (Uid uid : list) {
        const Layer *l = doc.layer(uid);
        const int index = indexFor(l);
        if (l->parent != doc.layer(parentUid) || index != l->indexInParent())
            doc.moveLayer(uid, parentUid, index);
    }
    if (!single)
        doc.endMacro();
    if (parentUid != doc.rootLayer()->uid && !doc.layer(parentUid)->expanded)
        doc.setLayerExpanded(parentUid, true);
    return true;
}

Uid group(Document &doc, const QVector<Uid> &uids)
{
    const QVector<Uid> list = outermost(doc, inOrder(doc, uids));
    if (list.isEmpty())
        return 0;
    const Layer *front = doc.layer(list.first());
    const Uid parent = front->parent->uid;
    const int index = front->indexInParent();
    doc.beginMacro(tr("Group Layers"));
    Layer *folder = doc.addLayer(LayerType::Group, {}, parent, index);
    const Uid uid = folder ? folder->uid : 0;
    if (uid)
        move(doc, list, uid, 0);
    doc.endMacro();
    if (uid) {
        doc.setLayerSelection({ uid });
        doc.setCurrentLayer(uid);
    }
    return uid;
}

namespace {

    void clearArt(Layer &l)
    {
        for (auto &[name, d] : l.drawings) {
            for (ArtContent &art : d.art)
                art.clear();
            d.subArt.clear();
            d.references.clear();
        }
        l.fileSource.clear();
        l.fileDrawing.clear();
        for (auto &child : l.children)
            clearArt(*child);
    }

    bool painted(const ArtContent &art)
    {
        if (!art.strokes.isEmpty() || !art.fills.isEmpty())
            return true;
        const QImage &image = art.bitmap.image();
        for (int y = 0; y < image.height(); ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            if (std::any_of(line, line + image.width(), [](QRgb p) { return qAlpha(p) != 0; }))
                return true;
        }
        return false;
    }

    bool drawnOn(const Layer &l)
    {
        for (const auto &[name, d] : l.drawings) {
            if (std::any_of(d.art.begin(), d.art.end(), painted))
                return true;
            for (const auto &[uid, art] : d.subArt)
                if (painted(art))
                    return true;
        }
        return false;
    }

} // namespace

void duplicateWithoutDrawings(Document &doc, const QVector<Uid> &uids)
{
    const QVector<Uid> list = outermost(doc, inOrder(doc, uids));
    if (list.isEmpty())
        return;
    const QString text = tr("Duplicate Without Drawings");
    doc.beginMacro(text);
    QVector<Uid> copies;
    for (Uid uid : list) {
        const Layer *l = doc.layer(uid);
        std::unique_ptr<Layer> copy = l->clone(true);
        clearArt(*copy);
        copy->name = doc.scene().uniqueLayerName(l->name);
        if (const Layer *added
            = doc.insertLayer(std::move(copy), l->parent->uid, l->indexInParent(), text))
            copies.push_back(added->uid);
    }
    doc.endMacro();
    doc.setLayerSelection(copies);
    if (!copies.isEmpty())
        doc.setCurrentLayer(copies.first());
}

QVector<Uid> emptyLayers(const Document &doc)
{
    QVector<Uid> out;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (l->isDrawingLayer() && !l->selectionStore && l->fileSource.isEmpty() && !drawnOn(*l))
            out.push_back(l->uid);
    }
    return out;
}

QVector<Uid> hiddenLayers(const Document &doc)
{
    QVector<Uid> out;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (!l->visible && !l->selectionStore)
            out.push_back(l->uid);
    }
    return out;
}

int removeKeepingOne(Document &doc, const QVector<Uid> &uids)
{
    QVector<Uid> list;
    for (Uid uid : outermost(doc, uids)) {
        if (!doc.layer(uid)->isEffectivelyLocked())
            list.push_back(uid);
    }
    auto goes = [&doc, &list](const Layer *l) {
        for (; l && l != doc.rootLayer(); l = l->parent) {
            if (list.contains(l->uid))
                return true;
        }
        return false;
    };
    const QVector<Layer *> drawing = doc.scene().drawingLayers();
    if (!drawing.isEmpty() && std::all_of(drawing.begin(), drawing.end(), goes)) {
        // Keep the backmost drawing layer (and the folders around it).
        const Layer *keep = drawing.last();
        list.removeIf([&doc, keep](Uid uid) {
            return uid == keep->uid || doc.layer(uid)->isAncestorOf(keep);
        });
    }
    remove(doc, list);
    return int(list.size());
}

QVector<Uid> soloed(const Document &doc)
{
    const ViewOptions &view = doc.viewOptions();
    if (!view.soloLayer)
        return {};
    return QVector<Uid> { view.soloLayer } + view.soloAlso;
}

double savedSoloDim()
{
    return std::clamp(
        QSettings().value(QStringLiteral("layers/soloDim"), 0.0).toDouble(), 0.0, 0.9);
}

void setSolo(Document &doc, const QVector<Uid> &uids)
{
    ViewOptions view = doc.viewOptions();
    view.soloLayer = uids.value(0);
    view.soloAlso = uids.mid(1);
    view.soloDim = savedSoloDim();
    doc.setViewOptions(view);
}

void toggleSolo(Document &doc, Uid uid)
{
    const QVector<Uid> chosen = targets(doc, uid);
    const QVector<Uid> now = soloed(doc);
    const bool on = !chosen.isEmpty()
        && std::all_of(chosen.begin(), chosen.end(), [&now](Uid u) { return now.contains(u); });
    setSolo(doc, on ? QVector<Uid>() : chosen);
}

void setSoloDim(Document &doc, double opacity)
{
    QSettings().setValue(QStringLiteral("layers/soloDim"), std::clamp(opacity, 0.0, 0.9));
    ViewOptions view = doc.viewOptions();
    view.soloDim = savedSoloDim();
    doc.setViewOptions(view);
}

void showOnly(Document &doc, Uid uid)
{
    const Layer *keep = doc.layer(uid);
    if (!keep || keep == doc.rootLayer())
        return;
    QVector<Uid> hide, show;
    for (const Layer *l : doc.scene().layersInOrder()) {
        if (l == keep || l->isAncestorOf(keep)) {
            if (!l->visible)
                show.push_back(l->uid);
        } else if (!keep->isAncestorOf(l) && l->visible && !l->selectionStore) {
            hide.push_back(l->uid);
        }
    }
    const bool restore = hide.isEmpty() && show.isEmpty();
    if (restore) {
        for (const Layer *l : doc.scene().layersInOrder()) {
            if (!l->visible && !l->selectionStore)
                show.push_back(l->uid);
        }
    }
    if (hide.isEmpty() && show.isEmpty())
        return;
    const QString text = restore ? tr("Show All Layers") : tr("Show Only This Layer");
    doc.beginMacro(text);
    for (Uid u : hide)
        doc.modifyLayer(u, text, [](Layer &l) { l.visible = false; });
    for (Uid u : show)
        doc.modifyLayer(u, text, [](Layer &l) { l.visible = true; });
    doc.endMacro();
}

} // namespace wp::layerops
