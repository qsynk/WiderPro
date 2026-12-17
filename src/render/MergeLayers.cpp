#include "render/MergeLayers.h"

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

// Temporarily clears the properties of a layer that would keep it out of (or
// distort) a merge render, and puts them back on destruction.
class RenderGuard {
public:
    void neutralise(Layer *l, bool asTarget)
    {
        m_saved.push_back({ l, l->visible, l->blend, l->clipToBelow, l->draft, l->correction });
        l->draft = false;
        l->correction.reset();
        if (asTarget) {
            l->visible = true;
            l->blend = BlendMode::Normal;
            l->clipToBelow = false;
        }
    }
    ~RenderGuard()
    {
        for (const Saved &s : m_saved) {
            s.layer->visible = s.visible;
            s.layer->blend = s.blend;
            s.layer->clipToBelow = s.clip;
            s.layer->draft = s.draft;
            s.layer->correction = s.correction;
        }
    }

private:
    struct Saved {
        Layer *layer;
        bool visible;
        BlendMode blend;
        bool clip;
        bool draft;
        std::optional<CorrectionInfo> correction;
    };
    std::vector<Saved> m_saved;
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
        if (p->hasActiveMask() || p->blend != BlendMode::Normal)
            return true;
        for (const LayerEffect &e : p->effects)
            if (e.enabled)
                return true;
    }
    return false;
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
    bool &cancelled)
{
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
            effects = effects || !p->effects.isEmpty() || p->hasActiveMask();

    RenderGuard guard;
    for (Layer *s : job.sources)
        guard.neutralise(s, s == job.target);

    int done = 0;
    for (Combo &c : combos) {
        if (progress && !progress(done++, int(combos.size()))) {
            cancelled = true;
            return false;
        }
        const int f = c.firstFrame;
        const QTransform world = space ? space->worldTransform(f) : QTransform();
        bool invertible = false;
        const QTransform toLocal = world.inverted(&invertible);
        if (!invertible)
            return false;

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
            if (!job.wholeScene)
                opt.filter = [&drawn](const Layer &l) { return drawn.count(&l) > 0; };
            Renderer::drawLayer(p, scene, *scene.root, f, opt);
        }
        const QRect content = contentRect(img);
        if (!content.isEmpty()) {
            BitmapCanvas bc;
            bc.image = img.copy(content);
            bc.origin = QPointF(local.left() + content.x() * scale, local.top() + content.y() * scale);
            bc.scale = scale;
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

    std::set<QString> reserved;
    if (job.target)
        for (const auto &kv : job.target->drawings)
            reserved.insert(kv.first);

    QVector<QString> exposure;
    std::vector<Combo> combos;
    bool cancelled = false;
    if (!bake(doc, job, job.target, progress, exposure, combos, reserved, cancelled))
        return cancelled ? tr("Merge cancelled.") : tr("The merge could not be rendered.");
    if (combos.empty())
        return tr("The layers have no drawings to merge.");

    doc.beginMacro(job.text);
    if (job.target) {
        const Uid uid = job.target->uid;
        doc.modifyLayer(uid, job.text, [](Layer &l) {
            l.artMode[int(ArtLayer::Line)] = ArtMode::Bitmap;
            l.transform.channel(Channel::Opacity) = AnimatedValue(100);
            l.effects.clear();
            l.mask.reset();
        });
        for (Combo &c : combos)
            doc.setDrawing(uid, c.drawing, job.text);
        doc.setExposure(uid, exposure, job.text);
        for (Layer *r : job.remove)
            if (r != job.target)
                doc.removeLayer(r->uid);
        doc.setCurrentLayer(uid);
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
            l && l->isDrawingLayer() && !l->selectionStore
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

QString mergeDown(Document &doc, Uid uid, const Progress &progress)
{
    Layer *upper = doc.layer(uid);
    if (!upper || !upper->isDrawingLayer() || !upper->parent)
        return tr("Select a drawing layer to merge down.");
    const int idx = upper->indexInParent();
    if (idx + 1 >= int(upper->parent->children.size()))
        return tr("There is no layer below to merge into.");
    Layer *lower = upper->parent->children[size_t(idx + 1)].get();
    if (!lower->isDrawingLayer() || lower->selectionStore)
        return tr("The layer below is not a drawing layer.");
    Job job;
    job.sources = { upper, lower };
    job.target = lower;
    job.remove = { upper };
    job.text = tr("Merge Down");
    return run(doc, job, progress);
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
        if (l->isDrawingLayer() && !l->selectionStore)
            drawing.push_back(l);
    if (drawing.empty())
        return tr("There are no drawing layers to flatten.");
    Job job;
    job.sources = drawing;
    job.wholeScene = true;
    job.newParent = doc.scene().root->uid;
    job.newIndex = 0;
    job.newName = tr("Flattened");
    for (const auto &c : doc.scene().root->children) // Children go with their group
        if (!c->selectionStore)
            job.remove.push_back(c.get());
    job.text = tr("Flatten Image");
    return run(doc, job, progress);
}

} // namespace wp::merge
