#include "panels/timeline/CelClipboard.h"

#include "core/CellOps.h"

#include <QCoreApplication>

#include <algorithm>

namespace wp::cels {

namespace {

    QString tr(const char *text) { return QCoreApplication::translate("wp::Cels", text); }

    // Drawing layers of the selection that may be changed, with its range.
    QVector<Layer *> editable(const Document &doc, const CellSelection &cells)
    {
        QVector<Layer *> out;
        if (cells.isEmpty())
            return out;
        for (Uid uid : cells.layers) {
            Layer *l = doc.scene().findLayer(uid);
            if (l && l->isDrawingLayer() && !l->isEffectivelyLocked())
                out << l;
        }
        return out;
    }

    void grow(Document &doc, int frames)
    {
        const Scene &s = doc.scene();
        if (frames > s.frameCount)
            doc.setSceneSettings(s.width, s.height, s.fps, frames, s.backgroundColor);
    }

    int usedLength(const QVector<QString> &exposure)
    {
        int n = int(exposure.size());
        while (n > 0 && exposure[n - 1].isEmpty())
            --n;
        return n;
    }

} // namespace

namespace {
    Block &held()
    {
        static Block block;
        return block;
    }
} // namespace

const Block &clipboard()
{
    return held();
}

void setClipboard(Block block)
{
    held() = std::move(block);
    emit clipboardNotifier()->changed();
}

ClipboardNotifier *clipboardNotifier()
{
    static ClipboardNotifier notifier;
    return &notifier;
}

Block copy(const Document &doc, const CellSelection &cells)
{
    Block block;
    if (cells.isEmpty())
        return block;
    for (Uid uid : cells.layers) {
        const Layer *l = doc.scene().findLayer(uid);
        if (!l || !l->isDrawingLayer())
            continue;
        Column c;
        c.source = uid;
        for (int f = cells.from; f <= cells.to; ++f) {
            const QString name = l->drawingNameAt(f);
            c.cells << name;
            if (const Drawing *d = name.isEmpty() ? nullptr : l->findDrawing(name))
                c.drawings.emplace(name, *d);
        }
        block.columns << c;
    }
    return block;
}

QVector<Uid> targetLayers(const Document &doc, int columns, Uid top)
{
    QVector<Uid> out;
    if (!top)
        top = doc.currentLayerUid();
    bool found = false;
    for (const Layer *l : doc.scene().layersInOrder(false)) {
        found = found || l->uid == top;
        if (found && l->isDrawingLayer() && out.size() < columns)
            out << l->uid;
    }
    return out;
}

CellSelection paste(Document &doc, const Block &block, const QVector<Uid> &layers, int frame,
    const QString &text, bool insert)
{
    CellSelection done;
    if (block.isEmpty() || frame < 0)
        return done;
    const int count = int(std::min(block.columns.size(), layers.size()));
    bool open = false;
    for (int i = 0; i < count; ++i) {
        Layer *l = doc.scene().findLayer(layers[i]);
        if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked())
            continue;
        const Column &column = block.columns[i];
        if (!open) {
            doc.beginMacro(text);
            open = true;
        }
        // Drawings the target lacks are copied over; a name that is taken by
        // another picture gets the next free one.
        std::map<QString, QString> names;
        for (const auto &[name, drawing] : column.drawings) {
            if (l->uid == column.source && l->findDrawing(name)) {
                names[name] = name;
                continue;
            }
            Drawing d = drawing;
            if (l->findDrawing(name))
                d.name = l->nextDrawingName();
            names[name] = d.name;
            doc.setDrawing(l->uid, d, text);
        }
        const int frames = int(column.cells.size());
        QVector<QString> exposure = l->exposure;
        if (insert && frame < exposure.size())
            exposure.insert(frame, frames, QString());
        if (exposure.size() < frame + frames)
            exposure.resize(frame + frames);
        for (int f = 0; f < frames; ++f) {
            const auto it = names.find(column.cells[f]);
            exposure[frame + f] = it == names.end() ? QString() : it->second;
        }
        grow(doc, std::max(frame + frames, insert ? usedLength(exposure) : 0));
        doc.setExposure(l->uid, exposure, text);
        done.layers << l->uid;
        done.from = frame;
        done.to = frame + frames - 1;
    }
    if (open)
        doc.endMacro();
    return done;
}

CellSelection pasteClipboard(Document &doc)
{
    if (clipboard().isEmpty())
        return {};
    const CellSelection sel = doc.effectiveCellSelection();
    Uid top = doc.currentLayerUid();
    int frame = doc.currentFrame();
    if (!sel.isEmpty()) {
        frame = sel.from;
        for (const Layer *l : doc.scene().layersInOrder(false))
            if (sel.layers.contains(l->uid)) {
                top = l->uid;
                break;
            }
    }
    const CellSelection done = paste(doc, clipboard(),
        targetLayers(doc, int(clipboard().columns.size()), top), frame, tr("Paste Cels"));
    if (!done.isEmpty())
        doc.setCellSelection(done);
    return done;
}

bool clear(Document &doc, const CellSelection &cells)
{
    const QVector<Layer *> layers = editable(doc, cells);
    if (layers.isEmpty())
        return false;
    doc.beginMacro(tr("Clear Cels"));
    for (Layer *l : layers)
        doc.clearCells(l->uid, cells.from, cells.to);
    doc.endMacro();
    return true;
}

bool cut(Document &doc, const CellSelection &cells)
{
    setClipboard(copy(doc, cells));
    return clear(doc, cells);
}

bool remove(Document &doc, const CellSelection &cells)
{
    const QVector<Layer *> layers = editable(doc, cells);
    if (layers.isEmpty())
        return false;
    doc.beginMacro(tr("Delete Cels"));
    for (Layer *l : layers)
        doc.removeCells(l->uid, cells.from, cells.to - cells.from + 1);
    doc.endMacro();
    return true;
}

CellSelection duplicate(Document &doc, const CellSelection &cells)
{
    const Block block = copy(doc, cells);
    QVector<Uid> layers;
    for (const Column &c : block.columns)
        layers << c.source;
    return paste(doc, block, layers, cells.to + 1, tr("Duplicate Cels"), true);
}

bool reverse(Document &doc, const CellSelection &cells)
{
    return !cells.isEmpty() && doc.applyCellOp(cells.layers, cells.from, cells.to, CellOp::Reverse);
}

bool extend(Document &doc, const CellSelection &cells)
{
    const QVector<Layer *> layers = editable(doc, cells);
    bool open = false;
    for (Layer *l : layers) {
        QVector<QString> exposure = l->exposure;
        QString held = cells.from > 0 ? l->drawingNameAt(cells.from - 1) : QString();
        for (int f = cells.from; f <= cells.to && f < exposure.size(); ++f) {
            if (!exposure[f].isEmpty())
                held = exposure[f];
            else
                exposure[f] = held;
        }
        if (exposure == l->exposure)
            continue;
        if (!open)
            doc.beginMacro(tr("Extend Cels"));
        open = true;
        doc.setExposure(l->uid, exposure, tr("Extend Cels"));
    }
    if (open)
        doc.endMacro();
    return open;
}

CellSelection move(Document &doc, const CellSelection &cells, int frame, Uid top, bool keep)
{
    if (cells.isEmpty() || frame < 0)
        return {};
    CellSelection source = cells;
    source.layers.clear();
    for (const Layer *l : editable(doc, cells))
        source.layers << l->uid;
    if (source.layers.isEmpty())
        return {};
    const Block block = copy(doc, source);
    // A block that stays on its layers keeps them even when others lie between.
    const QVector<Uid> targets
        = top == 0 || top == source.layers.first()
        ? source.layers
        : targetLayers(doc, int(block.columns.size()), top);
    if (targets.size() < block.columns.size())
        return {};
    for (Uid uid : targets) {
        const Layer *l = doc.scene().findLayer(uid);
        if (!l || l->isEffectivelyLocked())
            return {};
    }
    const QString text = keep ? tr("Copy Cels") : tr("Move Cels");
    doc.beginMacro(text);
    if (!keep)
        clear(doc, source);
    const CellSelection done = paste(doc, block, targets, frame, text);
    doc.endMacro();
    return done;
}

int retimed(int length, Timing op, int value)
{
    value = std::max(value, op == Timing::Add || op == Timing::Subtract ? 0 : 1);
    qint64 n = length;
    switch (op) {
    case Timing::Set:
        n = value;
        break;
    case Timing::Multiply:
        n = qint64(length) * value;
        break;
    case Timing::Divide:
        n = (length + value / 2) / value;
        break;
    case Timing::Add:
        n = qint64(length) + value;
        break;
    case Timing::Subtract:
        n = qint64(length) - value;
        break;
    }
    return int(std::clamp(n, qint64(1), qint64(100000)));
}

CellSelection retime(Document &doc, const CellSelection &cells, Timing op, int value)
{
    CellSelection done;
    bool open = false;
    int longest = 0, start = -1;
    for (Layer *l : editable(doc, cells)) {
        const QVector<QString> &old = l->exposure;
        const int used = usedLength(old);
        if (cells.from >= used)
            continue;
        const int first = l->exposureStart(cells.from);
        const int lastIn = std::min(cells.to, used - 1);
        const int end = std::min(used, l->exposureStart(lastIn) + l->exposureLength(lastIn));
        QVector<QString> exposure = old.mid(0, first);
        for (int f = first; f < end;) {
            int e = f + 1;
            while (e < end && old[e] == old[f])
                ++e;
            const int length = retimed(e - f, op, value);
            if (exposure.size() + length > 100000)
                break;
            exposure.insert(exposure.size(), length, old[f]);
            f = e;
        }
        const int total = int(exposure.size()) - first;
        exposure += old.mid(end);
        done.layers << l->uid;
        start = start < 0 ? first : std::min(start, first);
        longest = std::max(longest, total);
        QVector<QString> padded = exposure;
        padded.resize(std::max(padded.size(), old.size()));
        if (padded == old)
            continue;
        if (!open)
            doc.beginMacro(tr("Change Timing"));
        open = true;
        grow(doc, usedLength(exposure));
        doc.setExposure(l->uid, exposure, tr("Change Timing"));
    }
    if (!open)
        return {};
    doc.endMacro();
    done.from = start;
    done.to = start + longest - 1;
    return done;
}

bool repeat(Document &doc, const CellSelection &cells, Repeat mode)
{
    bool open = false;
    for (Layer *l : editable(doc, cells)) {
        QVector<QString> exposure = l->exposure;
        const int size = int(exposure.size());
        if (cells.to >= size)
            continue;
        const QVector<QString> block = exposure.mid(cells.from, cells.to - cells.from + 1);
        // An earlier repeat is taken away first, so the choice can be changed.
        int end = cells.to + 1;
        while (end < size && (exposure[end].isEmpty() || block.contains(exposure[end])))
            exposure[end++].clear();
        QVector<QString> turn = block;
        if (mode == Repeat::PingPong) {
            // Back again without showing the turning drawings twice.
            QVector<QString> back = block;
            std::reverse(back.begin(), back.end());
            const int head = l->exposureLength(cells.from), tail = l->exposureLength(cells.to);
            back = back.mid(std::min(tail, int(back.size())));
            back.resize(std::max(0, int(back.size()) - head));
            turn = back + block;
        }
        for (int f = cells.to + 1; f < end && mode != Repeat::None; ++f)
            exposure[f] = mode == Repeat::Hold ? block.last() : turn[(f - cells.to - 1) % turn.size()];
        if (exposure == l->exposure)
            continue;
        if (!open)
            doc.beginMacro(tr("Repeat Cels"));
        open = true;
        doc.setExposure(l->uid, exposure, tr("Repeat Cels"));
    }
    if (open)
        doc.endMacro();
    return open;
}

bool blankAfter(Document &doc, const CellSelection &cells)
{
    bool open = false;
    for (Layer *l : editable(doc, cells)) {
        if (cells.to >= l->exposure.size())
            continue;
        const int at = l->exposureStart(cells.to) + l->exposureLength(cells.to);
        QVector<QString> exposure = l->exposure;
        exposure.insert(std::min(at, int(exposure.size())), QString());
        if (!open)
            doc.beginMacro(tr("Blank After"));
        open = true;
        grow(doc, usedLength(exposure));
        doc.setExposure(l->uid, exposure, tr("Blank After"));
    }
    if (open)
        doc.endMacro();
    return open;
}

} // namespace wp::cels
