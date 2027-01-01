#include "panels/timeline/MultiFrame.h"

#include "app/CelRangeOps.h"
#include "core/Scene.h"

#include <QCoreApplication>
#include <QPainter>

#include <algorithm>

namespace wp::multiframe {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::MultiFrame", text); }

    // Runs `change` on every drawing of the range, as one step.
    int edit(Document &doc, const QString &text, const std::function<void(ArtContent &)> &change)
    {
        const CellSelection range = cells(doc);
        if (range.isEmpty())
            return 0;
        const Uid uid = range.layers.first();
        const Layer *l = doc.scene().findLayer(uid);
        const QStringList names = drawingsInRange(*l, range.from, range.to);
        int count = 0;
        for (const QString &name : names) {
            const Drawing *original = l->findDrawing(name);
            if (!original || original->isEmpty())
                continue;
            Drawing d = *original;
            for (ArtContent &art : d.art)
                change(art);
            for (auto &[key, art] : d.subArt)
                change(art);
            if (!count++)
                doc.beginMacro(text);
            doc.setDrawing(uid, d, text);
        }
        if (count)
            doc.endMacro();
        return count;
    }

} // namespace

bool isOn(const Document &doc)
{
    return doc.viewOptions().multiFrame;
}

void setOn(Document &doc, bool on)
{
    ViewOptions v = doc.viewOptions();
    v.multiFrame = on;
    doc.setViewOptions(v);
}

void setReach(Document &doc, int before, int after)
{
    ViewOptions v = doc.viewOptions();
    v.multiBefore = std::clamp(before, 0, 999);
    v.multiAfter = std::clamp(after, 0, 999);
    doc.setViewOptions(v);
}

CellSelection cells(const Document &doc)
{
    CellSelection range;
    const Layer *l = doc.currentLayer();
    if (!isOn(doc) || !l || !l->isDrawingLayer() || l->isEffectivelyLocked())
        return range;
    const int last = doc.scene().frameCount - 1;
    range.layers << l->uid;
    range.from = std::max(0, doc.currentFrame() - doc.viewOptions().multiBefore);
    range.to = std::min(last, doc.currentFrame() + doc.viewOptions().multiAfter);
    return range;
}

int clear(Document &doc)
{
    return edit(doc, tr("Clear All Frames in Range"), [](ArtContent &art) { art.clear(); });
}

int recolour(Document &doc)
{
    const ColorId id = doc.currentColor();
    const QColor colour = doc.scene().palettes.colorOf(id);
    return edit(doc, tr("Recolour All Frames in Range"), [id, colour](ArtContent &art) {
        for (VectorStroke &s : art.strokes)
            s.color = id;
        for (FillRegion &f : art.fills)
            f.color = id;
        if (!art.bitmap.isNull()) {
            QPainter p(&art.bitmap.image);
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(art.bitmap.image.rect(), colour);
        }
    });
}

} // namespace wp::multiframe
