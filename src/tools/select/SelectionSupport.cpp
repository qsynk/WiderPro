#include "core/TextSource.h"
#include "lettering/Lettering.h"
#include "tools/select/SelectionSupport.h"

#include "geom/StrokeGeometry.h"
#include "app/Theme.h"
#include "io/ProjectIO.h"

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QMimeData>
#include <QHBoxLayout>
#include <QPainterPathStroker>
#include <QToolButton>

#include <algorithm>

namespace wp::sel {

QString artMimeType()
{
    return QStringLiteral("application/x-widerpro-art");
}

const ArtContent &currentArt(const Document *doc, const Drawing &d)
{
    static const ArtContent empty;
    if (const Uid sub = doc->currentSubLayer()) {
        const auto it = d.subArt.find(sub);
        return it != d.subArt.end() ? it->second : empty;
    }
    return d.art[size_t(int(doc->currentArtLayer()))];
}

const ArtContent &slotArt(const Document *doc, const Drawing &d, ArtLayer a)
{
    static const ArtContent empty;
    if (doc->currentSubLayer())
        return a == doc->currentArtLayer() ? currentArt(doc, d) : empty;
    return d.art[size_t(int(a))];
}

ArtMode currentArtMode(const Document *doc)
{
    const Layer *l = doc->currentLayer();
    if (!l)
        return ArtMode::Vector;
    if (const SubLayerDef *def = l->subLayer(doc->currentSubLayer()))
        return def->mode;
    return l->artMode[size_t(int(doc->currentArtLayer()))];
}

QRectF itemsBounds(const Document *doc, const Drawing &drawing, const ItemSet &set)
{
    QRectF r;
    bool any = false;
    for (int i = 0; i < kArtLayerCount; ++i) {
        const QRectF b = itemsBounds(slotArt(doc, drawing, ArtLayer(i)), set.ids[size_t(i)]);
        if (b.isNull())
            continue;
        r = any ? r.united(b) : b;
        any = true;
    }
    return r;
}

bool ItemSet::isEmpty() const
{
    return std::all_of(ids.begin(), ids.end(), [](const QSet<Uid> &s) { return s.isEmpty(); });
}

int ItemSet::count() const
{
    int n = 0;
    for (const QSet<Uid> &s : ids)
        n += int(s.size());
    return n;
}

void ItemSet::clear()
{
    for (QSet<Uid> &s : ids)
        s.clear();
}

void ItemSet::toggle(ArtLayer layer, Uid uid)
{
    if (contains(layer, uid))
        remove(layer, uid);
    else
        add(layer, uid);
}

void ItemSet::prune(const Drawing &drawing)
{
    for (int i = 0; i < kArtLayerCount; ++i) {
        const ArtContent &a = drawing.art[size_t(i)];
        QSet<Uid> alive;
        for (const VectorStroke &s : a.strokes)
            alive.insert(s.uid);
        for (const FillRegion &f : a.fills)
            alive.insert(f.uid);
        ids[size_t(i)].intersect(alive);
    }
}

void ItemSet::prune(const Document *doc, const Drawing &drawing)
{
    for (int i = 0; i < kArtLayerCount; ++i) {
        const ArtContent &a = slotArt(doc, drawing, ArtLayer(i));
        QSet<Uid> alive;
        for (const VectorStroke &s : a.strokes)
            alive.insert(s.uid);
        for (const FillRegion &f : a.fills)
            alive.insert(f.uid);
        ids[size_t(i)].intersect(alive);
    }
}

QPainterPath strokeShape(const VectorStroke &s)
{
    if (s.type == StrokeType::Invisible || s.points.size() < 2) {
        QPainterPath line = geom::centerlinePath(s.points, s.closed, s.smooth);
        if (s.points.size() == 1) {
            QPainterPath dot;
            dot.addEllipse(s.points[0].pos, 1.0, 1.0);
            return dot;
        }
        QPainterPathStroker stroker;
        stroker.setWidth(1.0);
        return stroker.createStroke(line);
    }
    return geom::strokeOutline(s);
}

QRectF itemsBounds(const ArtContent &art, const QSet<Uid> &ids)
{
    QRectF r;
    bool any = false;
    auto unite = [&](const QRectF &b) {
        r = any ? r.united(b) : b;
        any = true;
    };
    for (const VectorStroke &s : art.strokes)
        if (ids.contains(s.uid) && s.isValid())
            unite(s.bounds());
    for (const FillRegion &f : art.fills)
        if (ids.contains(f.uid))
            unite(f.path.boundingRect());
    return r;
}

QRectF itemsBounds(const Drawing &drawing, const ItemSet &set)
{
    QRectF r;
    bool any = false;
    for (int i = 0; i < kArtLayerCount; ++i) {
        const QRectF b = itemsBounds(drawing.art[size_t(i)], set.ids[size_t(i)]);
        if (b.isNull())
            continue;
        r = any ? r.united(b) : b;
        any = true;
    }
    return r;
}

Uid pickAt(const ArtContent &art, const QPointF &p, double tol, bool includeInvisible, bool *isFill)
{
    if (isFill)
        *isFill = false;
    for (int i = art.strokes.size() - 1; i >= 0; --i) {
        const VectorStroke &s = art.strokes[i];
        if (s.type == StrokeType::Invisible && !includeInvisible)
            continue;
        if (geom::hitStroke(s, p, tol))
            return s.uid;
    }
    for (int i = art.fills.size() - 1; i >= 0; --i) {
        if (art.fills[i].path.contains(p)) {
            if (isFill)
                *isFill = true;
            return art.fills[i].uid;
        }
    }
    return 0;
}

QSet<Uid> itemsInPath(const ArtContent &art, const QPainterPath &area, bool includeInvisible)
{
    QSet<Uid> out;
    const QRectF box = area.boundingRect();
    for (const VectorStroke &s : art.strokes) {
        if (!s.isValid() || (s.type == StrokeType::Invisible && !includeInvisible))
            continue;
        if (!s.bounds().intersects(box))
            continue;
        if (area.intersects(strokeShape(s)))
            out.insert(s.uid);
    }
    for (const FillRegion &f : art.fills) {
        if (!f.path.boundingRect().intersects(box))
            continue;
        // A marquee wholly inside a big fill should not grab the fill.
        if (f.path.contains(box))
            continue;
        if (area.intersects(f.path))
            out.insert(f.uid);
    }
    return out;
}

void transformItems(ArtContent &art, const QSet<Uid> &ids, const QTransform &t)
{
    for (VectorStroke &s : art.strokes)
        if (ids.contains(s.uid))
            s = geom::transformedStroke(s, t);
    for (FillRegion &f : art.fills)
        if (ids.contains(f.uid))
            typeset::transform(f, t);
}

void removeItems(ArtContent &art, const QSet<Uid> &ids)
{
    art.strokes.erase(std::remove_if(art.strokes.begin(), art.strokes.end(),
                          [&](const VectorStroke &s) { return ids.contains(s.uid); }),
        art.strokes.end());
    art.fills.erase(std::remove_if(art.fills.begin(), art.fills.end(),
                        [&](const FillRegion &f) { return ids.contains(f.uid); }),
        art.fills.end());
}

ArtContent extractItems(const ArtContent &art, const QSet<Uid> &ids, const QTransform &t)
{
    ArtContent out;
    for (const FillRegion &f : art.fills) {
        if (!ids.contains(f.uid))
            continue;
        FillRegion c = f;
        typeset::transform(c, t);
        out.fills.push_back(c);
    }
    for (const VectorStroke &s : art.strokes)
        if (ids.contains(s.uid))
            out.strokes.push_back(geom::transformedStroke(s, t));
    return out;
}

QSet<Uid> appendItems(ArtContent &art, const ArtContent &items, const QTransform &t)
{
    QSet<Uid> added;
    for (const FillRegion &f : items.fills) {
        FillRegion c = f;
        c.uid = newUid();
        typeset::transform(c, t);
        art.fills.push_back(c);
        added.insert(c.uid);
    }
    for (const VectorStroke &s : items.strokes) {
        VectorStroke c = geom::transformedStroke(s, t);
        c.uid = newUid();
        art.strokes.push_back(c);
        added.insert(c.uid);
    }
    lettering::adopt(art, added);
    return added;
}

void writeClipboardArt(const ArtContent &stageArt)
{
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb)
        return;
    Drawing tmp;
    tmp.name = QStringLiteral("clipboard");
    tmp.layer(ArtLayer::Line) = stageArt;
    auto *mime = new QMimeData;
    mime->setData(artMimeType(),
        QJsonDocument(io::drawingToJson(tmp)).toJson(QJsonDocument::Compact));
    cb->setMimeData(mime);
}

bool clipboardHasArt()
{
    QClipboard *cb = QGuiApplication::clipboard();
    return cb && cb->mimeData() && cb->mimeData()->hasFormat(artMimeType());
}

ArtContent readClipboardArt()
{
    ArtContent out;
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb || !cb->mimeData() || !cb->mimeData()->hasFormat(artMimeType()))
        return out;
    const QJsonDocument doc = QJsonDocument::fromJson(cb->mimeData()->data(artMimeType()));
    if (!doc.isObject())
        return out;
    const Drawing d = io::drawingFromJson(doc.object());
    for (int i = 0; i < kArtLayerCount; ++i) {
        const ArtContent &a = d.art[size_t(i)];
        out.fills += a.fills;
        out.strokes += a.strokes;
    }
    return out;
}

QTransform currentLocalToStage(const Document *doc)
{
    if (!doc)
        return {};
    const Layer *l = doc->currentLayer();
    return l ? l->worldTransform(doc->currentFrame()) : QTransform();
}

QTransform localToPixel(const BitmapCanvas &bc)
{
    QTransform t;
    t.scale(1.0 / bc.scale, 1.0 / bc.scale);
    t.translate(-bc.origin.x(), -bc.origin.y());
    return t;
}

QWidget *actionRow(QWidget *parent, const QStringList &tips, const QStringList &icons,
    const std::function<void(int)> &fn)
{
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    for (int i = 0; i < tips.size(); ++i) {
        auto *b = new QToolButton(row);
        if (i < icons.size() && !icons[i].isEmpty()
            && QFile::exists(QStringLiteral(":/icons/%1.svg").arg(icons[i])))
            b->setIcon(icon(icons[i]));
        else
            b->setText(tips[i]);
        b->setToolTip(tips[i]);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QObject::connect(b, &QToolButton::clicked, row, [fn, i]() { fn(i); });
        h->addWidget(b);
    }
    return row;
}

QPainterPath pathFromPolygon(const QPolygonF &poly)
{
    QPainterPath p;
    p.addPolygon(poly);
    p.closeSubpath();
    return p;
}

} // namespace wp::sel
