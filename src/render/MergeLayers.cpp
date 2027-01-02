#include "render/MergeLayers.h"

#include "render/LayerBlend.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace wp::merge {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("wp::merge", text);
}

constexpr int kMaxMergePixels = 8192;
// All combinations are held (and then copied into the undo stack) at once.
constexpr qint64 kMaxMergeBytes = qint64(768) * 1024 * 1024;

// Temporarily clears the properties of a layer that would keep it out of (or
// distort) a merge render. apply() sets them for one render and restore()
// puts them back at once, so nothing else (repaints during the progress
// callback) ever sees the changed state.
class RenderGuard {
public:
    void add(Layer *l, bool asTarget)
    {
        m_saved.push_back({ l, l->visible, l->blend, l->clipToBelow, asTarget });
    }
    void apply()
    {
        for (const Saved &s : m_saved) {
            if (!s.asTarget)
                continue;
            s.layer->visible = true;
            s.layer->blend = BlendMode::Normal;
            s.layer->clipToBelow = false;
        }
        m_applied = true;
    }
    void restore()
    {
        if (!m_applied)
            return;
        for (const Saved &s : m_saved) {
            s.layer->visible = s.visible;
            s.layer->blend = s.blend;
            s.layer->clipToBelow = s.clip;
        }
        m_applied = false;
    }
    ~RenderGuard() { restore(); }

private:
    struct Saved {
        Layer *layer;
        bool visible;
        BlendMode blend;
        bool clip;
        bool asTarget;
    };
    std::vector<Saved> m_saved;
    bool m_applied = false;
};

bool animatedChain(const Layer *l)
{
    for (; l; l = l->parent)
        if (l->transform.isAnimated())
            return true;
    return false;
}

// Containers that composite on their own (effects, blend, mask) would apply
// them a second time when the merged art stays inside them.
bool hasContainerLook(const Layer *l)
{
    for (const Layer *p = l->parent; p && p->parent; p = p->parent) {
        if (p->hasActiveMask() || p->tint.isValid() || !directGroupBlend(*p))
            return true;
        for (const LayerEffect &e : p->effects)
            if (e.enabled)
                return true;
    }
    return false;
}

// Non-root ancestors of `l` whose opacity is not a constant 100.
std::vector<Layer *> opacityAncestors(const Layer *l)
{
    std::vector<Layer *> out;
    for (Layer *p = l->parent; p && p->parent; p = p->parent) {
        const AnimatedValue &o = p->transform.channel(Channel::Opacity);
        if (o.isAnimated() || o.baseValue() != 100.0)
            out.push_back(p);
    }
    return out;
}

QRect contentRect(const QImage &img)
{
    int minX = img.width(), minY = img.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(row[x]) == 0)
                continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < 0)
        return {};
    return QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
}

struct Combo {
    int firstFrame = 0;
    QStringList names; // Per source, "" when not exposed
    Drawing drawing; // Rendered
    QString name; // Assigned drawing name
};

struct Job {
    std::vector<Layer *> sources; // Visible drawing layers that are drawn
    Layer *transferFrom = nullptr; // Keep the upper layer and clear only its exposed cels.
    Layer *target = nullptr; // Existing target (null = a new layer)
    Uid newParent = 0;
    int newIndex = 0;
    bool wholeScene = false; // Render everything, not only the sources (Flatten)
    QString text;
    QString newName;
    std::vector<Layer *> remove; // Layers deleted after the merge
};

// Renders every distinct combination. `space` is the layer whose coordinate
// system the art is stored in (null = stage).
bool bake(Document &doc, const Job &job, const Layer *space, const Progress &progress,
    QVector<QString> &exposure, std::vector<Combo> &combos, const std::set<QString> &reserved,
    QString &failure)
{
    const quint64 serial = doc.editSerial();
    qint64 budget = 0;
    Scene &scene = doc.scene();
    const int frames = scene.frameCount;
    exposure = QVector<QString>(frames);

    // Animated looks make every frame its own combination.
    bool animated = (space && animatedChain(space)) || job.wholeScene;
    for (const Layer *s : job.sources)
        animated = animated || animatedChain(s);

    std::map<QString, int> byKey;
    std::vector<int> frameCombo(size_t(frames), -1);
    for (int f = 0; f < frames; ++f) {
        QStringList names;
        bool any = false;
        for (const Layer *s : job.sources) {
            const QString n = (s->isEffectivelyVisible() || s == job.target) ? s->drawingNameAt(f) : QString();
            const bool exists = !n.isEmpty() && s->findDrawing(n);
            names << (exists ? n : QString());
            any = any || exists;
        }
        if (!any)
            continue;
        QString key = names.join(QChar(0x1f));
        if (animated)
            key += QStringLiteral("@%1").arg(f);
        auto it = byKey.find(key);
        if (it == byKey.end()) {
            Combo c;
            c.firstFrame = f;
            c.names = names;
            combos.push_back(c);
            it = byKey.emplace(key, int(combos.size()) - 1).first;
        }
        frameCombo[size_t(f)] = it->second;
    }

    std::set<const Layer *> drawn(job.sources.begin(), job.sources.end());
    bool effects = job.wholeScene;
    for (const Layer *s : job.sources)
        for (const Layer *p = s; p && p->parent; p = p->parent)
            effects = effects || !p->effects.isEmpty() || p->tint.isValid() || p->hasActiveMask();

    RenderGuard guard;
    for (Layer *s : job.sources)
        guard.add(s, s == job.target);

    int done = 0;
    for (Combo &c : combos) {
        // The callback runs with every layer in its real state; the document must
        // not have been edited meanwhile (the job holds layer pointers).
        if (progress && !progress(done++, int(combos.size()))) {
            failure = tr("Merge cancelled.");
            return false;
        }
        if (doc.editSerial() != serial) {
            failure = tr("The document changed during the merge; nothing was merged.");
            return false;
        }
        const int f = c.firstFrame;
        const QTransform world = space ? space->worldTransform(f) : QTransform();
        bool invertible = false;
        const QTransform toLocal = world.inverted(&invertible);
        if (!invertible) {
            failure = tr("The merge could not be rendered.");
            return false;
        }

        QRectF stageRect;
        double scale = 1.0;
        for (size_t i = 0; i < job.sources.size(); ++i) {
            if (c.names[int(i)].isEmpty())
                continue;
            const Layer *s = job.sources[i];
            const Drawing *d = s->findDrawing(c.names[int(i)]);
            const QRectF b = d->bounds();
            if (!b.isNull())
                stageRect |= s->worldTransform(f).mapRect(b);
            for (const ArtContent &a : d->art)
                if (!a.bitmap.isNull())
                    scale = std::min(scale, std::max(0.05, a.bitmap.scale));
        }
        if (job.wholeScene || effects)
            stageRect |= scene.cameraRect();
        if (stageRect.isNull() || !stageRect.isValid())
            continue;
        stageRect.adjust(-4, -4, 4, 4);
        QRectF local = toLocal.mapRect(stageRect);
        scale = std::max(scale, std::max(local.width(), local.height()) / kMaxMergePixels);
        // Align the bitmap grid to whole multiples of its scale so that an untransformed
        // layer shows it pixel for pixel (no resampling blur).
        local = QRectF(QPointF(std::floor(local.left() / scale) * scale, std::floor(local.top() / scale) * scale),
            QPointF(std::ceil(local.right() / scale) * scale, std::ceil(local.bottom() / scale) * scale));
        const QSize size(std::max(1, int(std::ceil(local.width() / scale))),
            std::max(1, int(std::ceil(local.height() / scale))));
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            // stage -> local -> pixels of the merged bitmap
            p.setTransform(toLocal * QTransform::fromTranslate(-local.left(), -local.top())
                * QTransform::fromScale(1.0 / scale, 1.0 / scale));
            Renderer::Options opt;
            opt.drawBackground = false;
            opt.output = true;
            opt.includeCorrections = false;
            if (!job.wholeScene)
                opt.filter = [&drawn](const Layer &l) { return drawn.count(&l) > 0; };
            guard.apply();
            Renderer::drawLayer(p, scene, *scene.root, f, opt);
            guard.restore();
        }
        const QRect content = contentRect(img);
        if (!content.isEmpty()) {
            BitmapCanvas bc;
            bc.setImage(img.copy(content));
            bc.origin = QPointF(local.left() + content.x() * scale, local.top() + content.y() * scale);
            bc.scale = scale;
            budget += qint64(bc.image().sizeInBytes());
            if (budget > kMaxMergeBytes) {
                failure = tr("The merged art is too large to hold in memory. Merge fewer layers or "
                             "frames at a time.");
                return false;
            }
            c.drawing.art[int(ArtLayer::Line)].bitmap = bc;
        }
    }

    // A combination keeps the name of the target drawing it contains (first
    // come); the others get fresh numbers.
    std::set<QString> used = reserved;
    int next = 1;
    for (const QString &r : reserved) {
        bool ok = false;
        const int n = r.toInt(&ok);
        if (ok)
            next = std::max(next, n + 1);
    }
    std::set<QString> claimed;
    if (job.target) {
        const auto pos = std::find(job.sources.begin(), job.sources.end(), job.target);
        const int ti = int(pos - job.sources.begin());
        for (Combo &c : combos) {
            const QString &n = c.names[ti];
            if (n.isEmpty() || claimed.count(n))
                continue;
            claimed.insert(n);
            c.name = n;
            if (const Drawing *old = job.target->findDrawing(n)) {
                c.drawing.pivot = old->pivot;
                c.drawing.mark = old->mark;
                c.drawing.retake = old->retake;
                c.drawing.retakeRound = old->retakeRound;
            }
        }
    }
    for (Combo &c : combos) {
        if (c.name.isEmpty()) {
            QString n;
            do
                n = QString::number(next++);
            while (used.count(n));
            c.name = n;
            used.insert(n);
        }
        c.drawing.name = c.name;
    }
    for (int f = 0; f < frames; ++f)
        if (frameCombo[size_t(f)] >= 0)
            exposure[f] = combos[size_t(frameCombo[size_t(f)])].name;
    return true;
}

QString lockedMessage()
{
    return tr("A layer to merge is locked. Unlock it first.");
}

QString run(Document &doc, const Job &job, const Progress &progress)
{
    if (job.sources.empty())
        return tr("There is nothing to merge.");
    for (const Layer *l : job.sources)
        if (l->isEffectivelyLocked())
            return lockedMessage();
    for (const Layer *r : job.remove)
        if (r->isEffectivelyLocked())
            return lockedMessage();
    if (job.target && hasContainerLook(job.target))
        return tr("The layer sits in a group with effects, a mask or a blend mode; merging would "
                  "apply them twice.");
    // Children of a group each get the group's opacity (they are not composited as a
    // unit first), so baked art would get it a second time where it is displayed.
    if (job.target && !opacityAncestors(job.target).empty())
        return tr("The layer sits in a group with an opacity below 100; merging would apply it "
                  "twice. Set the group's opacity to 100 first.");
    if (!job.wholeScene)
        for (const Layer *l : job.sources)
            if (!l->isEffectivelyVisible())
                return tr("A layer to merge is hidden. Show it first (the merged art would stay "
                          "hidden or be lost).");
    if (job.target) {
        // Drawings that are not exposed are not rendered, so vector art there would
        // be lost when the layer switches to bitmap art.
        if (job.target->artMode[int(ArtLayer::Line)] == ArtMode::Vector) {
            std::set<QString> exposed(job.target->exposure.begin(), job.target->exposure.end());
            for (const auto &kv : job.target->drawings)
                if (!exposed.count(kv.first) && !kv.second.layer(ArtLayer::Line).isEmpty())
                    return tr("The target layer has vector drawings that are not exposed on any "
                              "frame. Expose or delete them first.");
        }
    }

    std::set<QString> reserved;
    if (job.target)
        for (const auto &kv : job.target->drawings)
            reserved.insert(kv.first);

    QVector<QString> exposure;
    std::vector<Combo> combos;
    QString failure;
    if (!bake(doc, job, job.target, progress, exposure, combos, reserved, failure))
        return failure.isEmpty() ? tr("The merge could not be rendered.") : failure;
    if (combos.empty())
        return tr("The layers have no drawings to merge.");

    doc.beginMacro(job.text);
    if (job.target) {
        const Uid uid = job.target->uid;
        doc.modifyLayer(uid, job.text, [](Layer &l) {
            l.monochrome = false;
            l.artMode[int(ArtLayer::Line)] = ArtMode::Bitmap;
            l.transform.channel(Channel::Opacity) = AnimatedValue(100);
            l.effects.clear();
            l.tint = QColor();
            l.mask.reset();
        });
        for (Combo &c : combos)
            doc.setDrawing(uid, c.drawing, job.text);
        doc.setExposure(uid, exposure, job.text);
        for (Layer *r : job.remove)
            if (r != job.target)
                doc.removeLayer(r->uid);
        if (Layer *upper = job.transferFrom) {
            const std::set<QString> names(upper->exposure.begin(), upper->exposure.end());
            for (const auto &name : names) {
                const Drawing *d = upper->findDrawing(name);
                if (!d || d->isEmpty())
                    continue;
                Drawing empty = *d;
                empty.art = {};
                empty.subArt.clear();
                doc.setDrawing(upper->uid, empty, job.text);
            }
            doc.setCurrentLayer(upper->uid);
        } else {
            doc.setCurrentLayer(uid);
        }
    } else {
        auto layer = std::make_unique<Layer>(
            LayerType::Drawing, doc.scene().uniqueLayerName(job.newName));
        layer->uid = newUid();
        layer->artMode.fill(ArtMode::Bitmap);
        for (Combo &c : combos)
            layer->drawings[c.name] = c.drawing;
        layer->exposure = exposure;
        doc.insertLayer(std::move(layer), job.newParent, job.newIndex, job.text);
        for (Layer *r : job.remove)
            doc.removeLayer(r->uid);
    }
    doc.endMacro();
    return {};
}

bool candidate(const Layer &l)
{
    return l.isDrawingLayer() && !l.selectionStore && !l.draft && !l.correction;
}

bool excluded(const Layer &l)
{
    return l.selectionStore || l.draft || l.correction;
}

bool holdsExcluded(const Layer &l)
{
    if (excluded(l))
        return true;
    for (const auto &c : l.children)
        if (holdsExcluded(*c))
            return true;
    return false;
}

// Flatten deletes everything it baked; selection stores, drafts and corrections
// are not part of the output, so they stay (with the groups that hold them).
void collectRemovable(const Layer &parent, std::vector<Layer *> &out)
{
    for (const auto &c : parent.children) {
        if (excluded(*c))
            continue;
        if (c->isContainer() && holdsExcluded(*c))
            collectRemovable(*c, out);
        else
            out.push_back(c.get());
    }
}

Layer *lowest(Document &doc, const std::vector<Layer *> &layers)
{
    Layer *best = nullptr;
    int bestRank = -1;
    const QVector<Layer *> order = doc.scene().layersInOrder();
    for (Layer *l : layers) {
        const int r = int(order.indexOf(l));
        if (r > bestRank) {
            bestRank = r;
            best = l;
        }
    }
    return best;
}

std::vector<Layer *> resolve(Document &doc, const QVector<Uid> &uids)
{
    std::vector<Layer *> out;
    for (Uid u : uids)
        if (Layer *l = doc.layer(u);
            l && candidate(*l)
            && std::find(out.begin(), out.end(), l) == out.end())
            out.push_back(l);
    return out;
}

} // namespace

QVector<Uid> visibleMergeSources(const Document &doc)
{
    QVector<Uid> out;
    for (const Layer *l : doc.scene().layersInOrder())
        if (candidate(*l) && l->isEffectivelyVisible())
            out.push_back(l->uid);
    return out;
}

static QString combineDown(Document &doc, Uid uid, const Progress &progress, bool transfer)
{
    Layer *upper = doc.layer(uid);
    if (!upper || !upper->isDrawingLayer() || !upper->parent)
        return tr("Select a drawing layer to merge down.");
    const int idx = upper->indexInParent();
    if (idx + 1 >= int(upper->parent->children.size()))
        return tr("There is no layer below to merge into.");
    Layer *lower = upper->parent->children[size_t(idx + 1)].get();
    if (!candidate(*lower) || !candidate(*upper))
        return tr("Draft, correction and selection layers are not merged. The layer below must "
                  "be an ordinary drawing layer.");
    Job job;
    job.sources = { upper, lower };
    job.target = lower;
    if (transfer) {
        // Don't clear content the output renderer deliberately leaves out, or
        // change the backdrop of another clipped layer in the stack.
        if (upper->isClipBase() || lower->clipToBelow || lower->lockAlpha)
            return tr("Unclip the adjacent layers and unlock the lower layer's alpha first.");
        for (const Layer *layer : job.sources) {
            for (const SubLayerDef &sub : layer->subLayers)
                if (sub.locked || !sub.visible || sub.role == SubLayerDef::Role::Notes
                    || sub.role == SubLayerDef::Role::Rough
                    || sub.role == SubLayerDef::Role::ColorizeMask)
                    return tr("Transfer requires visible, unlocked sub-layers included in output.");
        }
        if (std::none_of(upper->exposure.cbegin(), upper->exposure.cend(), [upper](const QString &n) {
                const Drawing *d = upper->findDrawing(n);
                return d && !d->isEmpty();
            }))
            return tr("The upper layer has no exposed artwork to transfer.");
        job.transferFrom = upper;
        job.text = tr("Transfer to Lower Layer");
    } else {
        job.remove = { upper };
        job.text = tr("Merge Down");
    }
    return run(doc, job, progress);
}

QString mergeDown(Document &doc, Uid uid, const Progress &progress)
{
    return combineDown(doc, uid, progress, false);
}

QString transferDown(Document &doc, Uid uid, const Progress &progress)
{
    return combineDown(doc, uid, progress, true);
}

QString mergeSelected(Document &doc, const QVector<Uid> &uids, const Progress &progress)
{
    const std::vector<Layer *> layers = resolve(doc, uids);
    if (layers.size() < 2)
        return tr("Select at least two drawing layers to merge.");
    Job job;
    job.sources = layers;
    job.target = lowest(doc, layers);
    job.remove = layers;
    job.text = tr("Merge Selected Layers");
    return run(doc, job, progress);
}

QString mergeVisible(Document &doc, const Progress &progress)
{
    const std::vector<Layer *> layers = resolve(doc, visibleMergeSources(doc));
    if (layers.size() < 2)
        return tr("There are fewer than two visible drawing layers.");
    Job job;
    job.sources = layers;
    job.target = lowest(doc, layers);
    job.remove = layers;
    job.text = tr("Merge Visible Layers");
    return run(doc, job, progress);
}

QString mergeVisibleToNewLayer(Document &doc, const Progress &progress)
{
    const std::vector<Layer *> layers = resolve(doc, visibleMergeSources(doc));
    if (layers.empty())
        return tr("There are no visible drawing layers.");
    Job job;
    job.sources = layers;
    job.newParent = doc.scene().root->uid;
    job.newIndex = 0;
    job.newName = tr("Merged");
    job.text = tr("Merge Visible to New Layer");
    return run(doc, job, progress);
}

QString flatten(Document &doc, const Progress &progress)
{
    std::vector<Layer *> drawing;
    for (Layer *l : doc.scene().layersInOrder())
        if (candidate(*l))
            drawing.push_back(l);
    if (drawing.empty())
        return tr("There are no drawing layers to flatten.");
    Job job;
    job.sources = drawing;
    job.wholeScene = true;
    job.newParent = doc.scene().root->uid;
    job.newIndex = 0;
    job.newName = tr("Flattened");
    collectRemovable(*doc.scene().root, job.remove);
    job.text = tr("Flatten Image");
    return run(doc, job, progress);
}

} // namespace wp::merge
