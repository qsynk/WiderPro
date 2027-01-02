#include "core/Symbols.h"

#include "core/Commands.h"
#include "core/Document.h"
#include "core/PageImport.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QHash>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace wp::symbols {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::Symbols", s);
    }

    const Scene &bookOf(const Scene &scene)
    {
        return scene.book ? *scene.book : scene;
    }

    void each(const Layer &layer, const std::function<void(const Layer &)> &fn)
    {
        fn(layer);
        for (const auto &child : layer.children)
            each(*child, fn);
    }

    void each(Layer &layer, const std::function<void(Layer &)> &fn)
    {
        fn(layer);
        for (const auto &child : layer.children)
            each(*child, fn);
    }

    bool showsAt(const Scene &book, Uid outer, Uid inner, int depth)
    {
        if (outer == inner)
            return true;
        const Scene *sym = find(book, outer);
        if (!sym || depth >= kMostNested)
            return false;
        bool found = false;
        each(*sym->root, [&](const Layer &l) {
            if (!found && l.type == LayerType::Instance)
                found = showsAt(book, l.instance.symbol, inner, depth + 1);
        });
        return found;
    }

    QString freeName(const Scene &scene, const QString &wanted)
    {
        QString base = wanted.simplified().left(80);
        if (base.isEmpty())
            base = tr("Symbol");
        const Scene &book = bookOf(scene);
        const auto taken = [&](const QString &n) {
            return n == book.timelineName || book.otherTimelines.contains(n);
        };
        QString name = base;
        for (int i = 2; taken(name); ++i)
            name = QStringLiteral("%1 %2").arg(base).arg(i);
        return name;
    }

    std::unique_ptr<Scene> emptySymbol(const Scene &like, const QString &name, int frames)
    {
        auto s = std::make_unique<Scene>();
        s->symbol = true;
        s->symbolId = newUid();
        s->timelineName = name;
        s->width = like.width;
        s->height = like.height;
        s->fps = like.fps;
        s->backgroundColor = like.backgroundColor;
        s->frameCount = std::max(1, frames);
        return s;
    }

    // The frames one drawing layer needs: its last drawing is held as long as
    // the one before it, so that a cycle on twos goes round evenly.
    int framesOfExposure(const QVector<QString> &e)
    {
        int last = int(e.size()) - 1;
        while (last >= 0 && e[last].isEmpty())
            --last;
        if (last < 0)
            return 0;
        int start = last;
        while (start > 0 && e[start - 1] == e[last])
            --start;
        if (last + 1 < e.size())
            return last + 1; // It ends before the timeline does
        int before = start - 1;
        while (before >= 0 && e[before] == e[start - 1])
            --before;
        return start > 0 ? start + (start - 1 - before) : 1;
    }

    int framesOf(const Scene &scene, const Layer &layer)
    {
        int frames = 1;
        each(layer, [&](const Layer &l) {
            if (l.isDrawingLayer()) {
                if (l.playback.mode == CelPlayback::Mode::Normal)
                    frames = std::max(frames, framesOfExposure(l.exposure));
                else
                    frames = std::max(frames, scene.frameCount);
            }
            if (l.type == LayerType::Instance)
                if (const Scene *inner = find(scene, l.instance.symbol))
                    frames = std::max(frames, inner->frameCount);
            if (l.rig || l.type == LayerType::Generator)
                frames = std::max(frames, scene.frameCount);
            const QList<int> keys = l.transform.keyFrames();
            if (!keys.isEmpty())
                frames = std::max(frames, keys.last() + 1);
        });
        return std::min(frames, scene.frameCount);
    }

    // Inserting and taking out a symbol, as an undo command.
    void pushSymbol(Document &doc, std::unique_ptr<Scene> symbol, const QString &text)
    {
        const QString name = symbol->timelineName;
        auto held = std::make_shared<std::unique_ptr<Scene>>(std::move(symbol));
        Document *d = &doc;
        doc.undoStack()->push(new SnapshotCommand<bool>(text, false, true, [d, name, held](bool add) {
            Scene &scene = d->scene();
            if (add)
                scene.otherTimelines.emplace(name, std::move(*held));
            else
                *held = std::move(scene.otherTimelines.extract(name).mapped());
            link(scene);
            d->notifySceneSettingsChanged();
        }));
    }

    // The symbol scene of the open project, for changing.
    Scene *own(Document &doc, Uid id)
    {
        Scene &scene = doc.scene();
        if (scene.symbol && scene.symbolId == id)
            return &scene;
        for (const auto &[name, other] : scene.otherTimelines)
            if (other->symbol && other->symbolId == id)
                return other.get();
        return nullptr;
    }

    // Writes what one layer of a symbol does over the frames of the picture.
    void spread(Layer &into, const Layer &from, const QVector<int> &local)
    {
        const int frames = int(local.size());
        if (from.isDrawingLayer()) {
            into.exposure = QVector<QString>(frames);
            for (int f = 0; f < frames; ++f)
                into.exposure[f] = from.drawingNameAt(from.sourceFrame(local[f]));
            into.playback = CelPlayback();
            into.followLength = false;
        }
        for (int c = 0; c < kChannelCount; ++c) {
            const AnimatedValue &src = from.transform.channels[c];
            if (!src.isAnimated())
                continue;
            AnimatedValue out(src.baseValue());
            out.setDefaultInterpolation(Interpolation::Constant);
            for (int f = 0; f < frames; ++f) {
                const double v = src.valueAt(local[f]);
                if (f == 0 || v != out.valueAt(f - 1))
                    out.setKey(f, v);
            }
            into.transform.channels[c] = out;
        }
        if (from.type == LayerType::Instance) {
            // It counted the symbol's frames; now it is told which to show.
            into.instance.play = SymbolInstance::Play::Single;
            into.instance.keys.clear();
        }
        for (size_t i = 0; i < into.children.size(); ++i)
            spread(*into.children[i], *from.children[i], local);
    }

    void keepShown(const Scene &book, Layer &into, const Layer &from, const QVector<int> &local)
    {
        if (from.type == LayerType::Instance) {
            if (const Scene *inner = find(book, from.instance.symbol)) {
                int last = -1;
                for (int f = 0; f < local.size(); ++f) {
                    const int shown = from.instance.localFrame(local[f], inner->frameCount);
                    if (shown != last)
                        into.instance.keys.insert(f, shown);
                    last = shown;
                }
            }
        }
        for (size_t i = 0; i < into.children.size(); ++i)
            keepShown(book, *into.children[i], *from.children[i], local);
    }

    QRectF layerBounds(const Scene &book, const Layer &layer, int frames, int depth);

    QRectF symbolBounds(const Scene &book, const Scene &sym, int depth)
    {
        QRectF r;
        for (const auto &child : sym.root->children)
            r |= layerBounds(book, *child, sym.frameCount, depth);
        return r;
    }

    // Over `frames` frames, in the coordinates of the layer's parent tree.
    QRectF layerBounds(const Scene &book, const Layer &layer, int frames, int depth)
    {
        QRectF out;
        if (!layer.visible || layer.selectionStore)
            return out;
        const bool moves = [&] {
            for (const Layer *l = &layer; l; l = l->parent)
                if (l->rig || l->transform.isAnimated())
                    return true;
            return false;
        }();
        if (layer.isDrawingLayer()) {
            QHash<QString, QRectF> known;
            QString before;
            for (int f = 0; f < frames; ++f) {
                const Drawing *d = layer.drawingAt(layer.sourceFrame(f));
                if (!d || (!moves && d->name == before))
                    continue;
                before = d->name;
                if (!known.contains(d->name))
                    known.insert(d->name, d->bounds());
                const QRectF &b = known[d->name];
                if (!b.isEmpty())
                    out |= layer.worldTransform(f).mapRect(b);
            }
        } else if (layer.type == LayerType::Instance) {
            const Scene *inner = find(book, layer.instance.symbol);
            if (inner && depth < kMostNested) {
                const QRectF b = symbolBounds(book, *inner, depth + 1);
                for (int f = 0; f < (moves ? frames : 1); ++f)
                    if (!b.isEmpty())
                        out |= layer.worldTransform(f).mapRect(b);
            }
        }
        for (const auto &child : layer.children)
            out |= layerBounds(book, *child, frames, depth);
        return out;
    }

} // namespace

void link(Scene &scene)
{
    scene.book = nullptr;
    for (const auto &[name, other] : scene.otherTimelines)
        other->book = &scene;
}

const Scene *find(const Scene &scene, Uid id)
{
    if (!id)
        return nullptr;
    const Scene &book = bookOf(scene);
    if (book.symbol && book.symbolId == id)
        return &book;
    for (const auto &[name, other] : book.otherTimelines)
        if (other->symbol && other->symbolId == id)
            return other.get();
    return nullptr;
}

QVector<const Scene *> all(const Scene &scene)
{
    const Scene &book = bookOf(scene);
    QVector<const Scene *> out;
    if (book.symbol)
        out << &book;
    for (const auto &[name, other] : book.otherTimelines)
        if (other->symbol)
            out << other.get();
    std::sort(out.begin(), out.end(), [](const Scene *a, const Scene *b) {
        return a->timelineName.localeAwareCompare(b->timelineName) < 0;
    });
    return out;
}

bool shows(const Scene &scene, Uid outer, Uid inner)
{
    return showsAt(bookOf(scene), outer, inner, 0);
}

int uses(const Scene &scene, Uid id)
{
    const Scene &book = bookOf(scene);
    int n = 0;
    const auto count = [&](const Layer &l) {
        if (l.type == LayerType::Instance && l.instance.symbol == id)
            ++n;
    };
    each(*book.root, count);
    for (const auto &[name, other] : book.otherTimelines)
        each(*other->root, count);
    return n;
}

bool isStill(const Scene &scene, const SymbolInstance &instance)
{
    const Scene *sym = find(scene, instance.symbol);
    if (!sym)
        return true;
    bool moves = false;
    each(*sym->root, [&](const Layer &l) {
        if (l.rig || l.transform.isAnimated() || l.type == LayerType::Generator
            || l.type == LayerType::Adjustment || !l.effects.isEmpty())
            moves = true;
        if (l.isDrawingLayer()) {
            for (int f = 1; f < sym->frameCount && !moves; ++f)
                moves = l.drawingNameAt(l.sourceFrame(f)) != l.drawingNameAt(l.sourceFrame(0));
            for (const auto &[name, d] : l.drawings)
                for (const ArtContent &art : d.art)
                    for (const VectorStroke &s : art.strokes)
                        moves = moves || s.modifiers.animated();
        }
        if (l.type == LayerType::Instance && !isStill(scene, l.instance))
            moves = true;
    });
    return !moves;
}

QRectF bounds(const Scene &scene, const Scene &symbol)
{
    return symbolBounds(bookOf(scene), symbol, 0);
}

QImage picture(const Scene &scene, const Scene &symbol, int frame, const QSize &size,
    const QColor &background)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(background);
    QRectF b = bounds(scene, symbol);
    if (b.isEmpty())
        return img;
    const double margin = std::max(b.width(), b.height()) * 0.05;
    b.adjust(-margin, -margin, margin, margin);
    const double s = std::min(size.width() / b.width(), size.height() / b.height());
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.translate(size.width() / 2.0, size.height() / 2.0);
    p.scale(s, s);
    p.translate(-b.center());
    Renderer::Options options;
    options.output = true;
    options.includeRoughs = true;
    options.palettes = &bookOf(scene).palettes;
    Renderer::drawLayer(p, symbol, *symbol.root, frame, options);
    return img;
}

Layer *make(Document &doc, const QVector<Uid> &chosen, const QString &name, QString *error)
{
    const auto fail = [error](const QString &why) -> Layer * {
        if (error)
            *error = why;
        return nullptr;
    };
    const Scene &scene = doc.scene();
    QVector<Layer *> layers;
    for (Uid uid : chosen) {
        Layer *l = scene.findLayer(uid);
        if (!l || l == scene.root.get() || l->selectionStore)
            continue;
        const bool inside = std::any_of(chosen.begin(), chosen.end(), [&](Uid other) {
            const Layer *o = scene.findLayer(other);
            return o && o != l && o->isAncestorOf(l);
        });
        if (!inside && !layers.contains(l))
            layers << l;
    }
    if (layers.isEmpty())
        return fail(tr("Choose the layers that become the symbol."));
    Layer *parent = layers.first()->parent;
    if (std::any_of(layers.begin(), layers.end(), [parent](Layer *l) { return l->parent != parent; }))
        return fail(tr("Choose layers that lie in the same folder."));
    // Front to back, as they lie.
    std::sort(layers.begin(), layers.end(),
        [](Layer *a, Layer *b) { return a->indexInParent() < b->indexInParent(); });

    int frames = 1;
    for (Layer *l : layers)
        frames = std::max(frames, framesOf(scene, *l));
    auto sym = emptySymbol(scene, freeName(scene, name.isEmpty() ? layers.first()->name : name), frames);
    for (Layer *l : layers)
        sym->root->addChild(l->clone(false));
    sym->root->stage = sym.get();
    sym->setFrameCount(sym->frameCount);
    const QRectF content = symbols::bounds(scene, *sym);

    auto instance = std::make_unique<Layer>(LayerType::Instance, QString());
    const QString called = sym->timelineName;
    instance->instance.symbol = sym->symbolId;
    instance->clipToBelow = layers.first()->clipToBelow;
    // Turns and grows about its middle.
    if (!content.isEmpty()) {
        instance->transform.channel(Channel::PivotX).setBaseValue(std::round(content.center().x()));
        instance->transform.channel(Channel::PivotY).setBaseValue(std::round(content.center().y()));
    }
    instance->resizeExposure(scene.frameCount);

    const Uid parentUid = parent->uid;
    const int at = layers.first()->indexInParent();
    doc.beginMacro(tr("Make a Symbol"));
    pushSymbol(doc, std::move(sym), tr("Make a Symbol"));
    for (Layer *l : layers)
        doc.removeLayer(l->uid);
    instance->name = doc.scene().uniqueLayerName(called); // The layers it was made of are gone
    Layer *added = doc.insertLayer(std::move(instance), parentUid, at, tr("Make a Symbol"));
    doc.endMacro();
    if (added) {
        doc.setLayerSelection({});
        doc.setCurrentLayer(added->uid);
    }
    return added;
}

Layer *place(Document &doc, Uid id, const QPointF *stage, QString *error)
{
    const Scene &scene = doc.scene();
    const Scene *sym = find(scene, id);
    if (!sym || (scene.symbol && shows(scene, id, scene.symbolId))) {
        if (error)
            *error = sym ? tr("A symbol cannot contain itself.") : tr("There is no such symbol.");
        return nullptr;
    }
    auto instance = std::make_unique<Layer>(LayerType::Instance, scene.uniqueLayerName(sym->timelineName));
    instance->instance.symbol = id;
    const QRectF content = bounds(scene, *sym);
    if (!content.isEmpty()) {
        const QPointF middle(std::round(content.center().x()), std::round(content.center().y()));
        instance->transform.channel(Channel::PivotX).setBaseValue(middle.x());
        instance->transform.channel(Channel::PivotY).setBaseValue(middle.y());
        if (stage) {
            instance->transform.channel(Channel::PosX).setBaseValue(std::round(stage->x() - middle.x()));
            instance->transform.channel(Channel::PosY).setBaseValue(std::round(stage->y() - middle.y()));
        }
    }
    instance->resizeExposure(scene.frameCount);
    Uid parent = scene.root->uid;
    int index = 0;
    if (const Layer *cur = doc.currentLayer(); cur && cur->parent) {
        parent = cur->parent->uid;
        index = cur->indexInParent();
    }
    Layer *added = doc.insertLayer(std::move(instance), parent, index, tr("Place Symbol"));
    if (added)
        doc.setCurrentLayer(added->uid);
    return added;
}

bool makeUnique(Document &doc, Uid uid)
{
    Layer *layer = doc.scene().findLayer(uid);
    if (!layer || layer->type != LayerType::Instance)
        return false;
    const Scene *src = find(doc.scene(), layer->instance.symbol);
    if (!src)
        return false;
    auto copy = src->snapshot();
    copy->otherTimelines.clear();
    copy->book = nullptr;
    copy->symbolId = newUid();
    copy->timelineName = freeName(doc.scene(), src->timelineName);
    copy->root->stage = copy.get();
    const Uid id = copy->symbolId;
    doc.beginMacro(tr("Make Unique"));
    pushSymbol(doc, std::move(copy), tr("Make Unique"));
    doc.modifyLayer(uid, tr("Make Unique"), [id](Layer &l) { l.instance.symbol = id; });
    doc.endMacro();
    return true;
}

Layer *unpack(Document &doc, Uid uid)
{
    const Scene &scene = doc.scene();
    const Layer *layer = scene.findLayer(uid);
    if (!layer || layer->type != LayerType::Instance || !layer->parent)
        return nullptr;
    const Scene *sym = find(scene, layer->instance.symbol);
    if (!sym)
        return nullptr;
    auto group = std::make_unique<Layer>(LayerType::Group, layer->name);
    group->blend = layer->blend == BlendMode::Normal && layer->effects.isEmpty() && !layer->tint.isValid()
        ? BlendMode::PassThrough
        : layer->blend;
    group->transform = layer->transform;
    group->effects = layer->effects;
    group->tint = layer->tint;
    group->tintAmount = layer->tintAmount;
    group->mask = layer->mask;
    group->visible = layer->visible;
    group->locked = layer->locked;
    group->clipToBelow = layer->clipToBelow;
    QVector<int> local(scene.frameCount);
    for (int f = 0; f < scene.frameCount; ++f)
        local[f] = layer->instance.localFrame(f, sym->frameCount);
    for (const auto &child : sym->root->children) {
        auto copy = child->clone(true);
        spread(*copy, *child, local);
        keepShown(scene, *copy, *child, local);
        group->addChild(std::move(copy));
    }
    const Uid parent = layer->parent->uid;
    const int at = layer->indexInParent();
    doc.beginMacro(tr("Turn into Layers"));
    doc.removeLayer(uid);
    Layer *added = doc.insertLayer(std::move(group), parent, at, tr("Turn into Layers"));
    doc.endMacro();
    if (added)
        doc.setCurrentLayer(added->uid);
    return added;
}

bool rename(Document &doc, Uid id, const QString &wanted)
{
    Scene *sym = own(doc, id);
    const QString base = wanted.simplified().left(80);
    if (!sym || base.isEmpty() || base == sym->timelineName)
        return false;
    const QString name = freeName(doc.scene(), base);
    Document *d = &doc;
    doc.undoStack()->push(new SnapshotCommand<QString>(
        tr("Rename Symbol"), sym->timelineName, name, [d, id](const QString &to) {
            Scene &scene = d->scene();
            if (scene.symbol && scene.symbolId == id) {
                scene.timelineName = to;
            } else {
                for (auto &[key, other] : scene.otherTimelines)
                    if (other->symbolId == id) {
                        auto node = scene.otherTimelines.extract(key);
                        node.key() = to;
                        node.mapped()->timelineName = to;
                        scene.otherTimelines.insert(std::move(node));
                        break;
                    }
            }
            d->notifySceneSettingsChanged();
        }));
    return true;
}

bool setFolder(Document &doc, Uid id, const QString &folder)
{
    const Scene *sym = own(doc, id);
    const QString to = folder.simplified().left(80);
    if (!sym || sym->symbolFolder == to)
        return false;
    Document *d = &doc;
    doc.undoStack()->push(new SnapshotCommand<QString>(
        tr("Move Symbol"), sym->symbolFolder, to, [d, id](const QString &f) {
            if (Scene *s = own(*d, id))
                s->symbolFolder = f;
            d->notifySceneSettingsChanged();
        }));
    return true;
}

bool remove(Document &doc, Uid id)
{
    Scene &scene = doc.scene();
    const Scene *sym = own(doc, id);
    if (!sym || sym == &scene || uses(scene, id) > 0)
        return false;
    return doc.removeTimeline(sym->timelineName);
}

Uid add(Document &doc, std::unique_ptr<Scene> symbol)
{
    if (!symbol)
        return 0;
    symbol->symbol = true;
    if (!symbol->symbolId || find(doc.scene(), symbol->symbolId))
        symbol->symbolId = newUid();
    symbol->timelineName = freeName(doc.scene(), symbol->timelineName);
    symbol->otherTimelines.clear();
    symbol->root->stage = symbol.get();
    const Uid id = symbol->symbolId;
    const PaletteList incoming = symbol->palettes;
    doc.beginMacro(tr("Add Symbol"));
    doc.modifyPalettes(tr("Merge Palettes"),
        [&](PaletteList &list) { pageimport::mergePalettes(list, incoming); });
    pushSymbol(doc, std::move(symbol), tr("Add Symbol"));
    doc.endMacro();
    return id;
}

std::unique_ptr<Scene> package(const Scene &scene, Uid id)
{
    const Scene &book = bookOf(scene);
    const Scene *main = find(book, id);
    if (!main)
        return nullptr;
    const auto alone = [&](const Scene &s) {
        auto copy = s.snapshot();
        copy->otherTimelines.clear();
        copy->pageOrder.clear();
        copy->book = nullptr;
        copy->palettes = book.palettes;
        copy->kind = ProjectKind::Animation;
        copy->root->stage = copy.get();
        return copy;
    };
    auto out = alone(*main);
    for (const Scene *other : all(book))
        if (other != main && shows(book, id, other->symbolId))
            out->otherTimelines.emplace(other->timelineName, alone(*other));
    link(*out);
    return out;
}

Uid bring(Document &doc, const Scene &pack)
{
    if (!pack.symbol)
        return 0;
    QVector<const Scene *> parts { &pack };
    for (const auto &[name, other] : pack.otherTimelines)
        if (other->symbol)
            parts << other.get();
    // The ids stay, unless the project has another symbol under one of them.
    QHash<Uid, Uid> ids;
    QSet<Uid> have;
    for (const Scene *part : parts) {
        const Scene *mine = find(doc.scene(), part->symbolId);
        if (mine && mine->timelineName == part->timelineName)
            have.insert(part->symbolId);
        ids.insert(part->symbolId, mine && !have.contains(part->symbolId) ? newUid() : part->symbolId);
    }
    doc.beginMacro(tr("Add Symbol"));
    for (const Scene *part : parts) {
        if (have.contains(part->symbolId))
            continue;
        auto copy = part->snapshot();
        copy->otherTimelines.clear();
        copy->book = nullptr;
        copy->symbolId = ids.value(part->symbolId);
        each(*copy->root, [&ids](Layer &l) {
            if (l.type == LayerType::Instance)
                l.instance.symbol = ids.value(l.instance.symbol, l.instance.symbol);
        });
        add(doc, std::move(copy));
    }
    doc.endMacro();
    return ids.value(pack.symbolId);
}

} // namespace wp::symbols
