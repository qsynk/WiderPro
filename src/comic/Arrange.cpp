#include "comic/Arrange.h"

#include "app/CommandRegistry.h"
#include "comic/EffectLines.h"
#include "comic/Panels.h"
#include "comic/Tone.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "core/TextSource.h"

#include <QCoreApplication>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <memory>

namespace wp::comic {

namespace {

    QString words(const char *text) { return QCoreApplication::translate("wp::Comic", text); }

    // The smallest rectangle of pixels that show anything.
    QRect inked(const QImage &image)
    {
        if (image.isNull())
            return {};
        const QImage a = image.format() == QImage::Format_ARGB32_Premultiplied
            ? image
            : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        int left = a.width(), right = -1, top = a.height(), bottom = -1;
        for (int y = 0; y < a.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(a.constScanLine(y));
            for (int x = 0; x < a.width(); ++x)
                if (qAlpha(row[x])) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                    top = std::min(top, y);
                    bottom = y;
                }
        }
        return right < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
    }

    QRectF artBounds(const ArtContent &art)
    {
        QRectF out;
        const QRect pixels = inked(art.bitmap.image());
        if (!pixels.isEmpty())
            out = QRectF(art.bitmap.toLocal(pixels.topLeft()), QSizeF(pixels.size()) * art.bitmap.scale);
        for (const FillRegion &f : art.fills)
            out |= f.path.boundingRect();
        for (const VectorStroke &s : art.strokes)
            if (s.type != StrokeType::Invisible)
                out |= s.bounds();
        return out;
    }

    void moveBy(Document &doc, Uid uid, const QPointF &stage)
    {
        const Layer *l = doc.layer(uid);
        const int frame = doc.currentFrame();
        // A move on the stage, as the folder the layer is in sees it.
        const QTransform back = l->parent ? l->parent->worldTransform(frame).inverted() : QTransform();
        const QPointF by = back.map(stage) - back.map(QPointF());
        const double x = l->transform.channel(Channel::PosX).valueAt(frame);
        const double y = l->transform.channel(Channel::PosY).valueAt(frame);
        if (std::abs(by.x()) > 1e-6)
            doc.setChannelValue(uid, Channel::PosX, frame, x + by.x());
        if (std::abs(by.y()) > 1e-6)
            doc.setChannelValue(uid, Channel::PosY, frame, y + by.y());
    }

    struct Item {
        Uid uid;
        QRectF box;
    };

    // The layers that show something and may move; none inside another.
    QVector<Item> items(const Document &doc, const QVector<Uid> &layers)
    {
        QVector<Item> out;
        for (Uid uid : layers) {
            const Layer *l = doc.layer(uid);
            if (!l || l == doc.rootLayer() || l->isEffectivelyLocked())
                continue;
            const bool inside = std::any_of(layers.begin(), layers.end(), [&](Uid other) {
                const Layer *o = doc.layer(other);
                return o && o != l && o->isAncestorOf(l);
            });
            const QRectF box = inside ? QRectF() : contentBounds(doc, *l);
            if (!box.isEmpty())
                out << Item { uid, box };
        }
        return out;
    }

    void turnArt(ArtContent &art, const QTransform &m, Turn turn)
    {
        BitmapCanvas &b = art.bitmap;
        if (!b.isNull()) {
            const QRectF bounds = m.mapRect(b.bounds());
            switch (turn) {
            case Turn::Right:
                b.setImage(b.image().transformed(QTransform().rotate(90)));
                break;
            case Turn::Left:
                b.setImage(b.image().transformed(QTransform().rotate(-90)));
                break;
            case Turn::Half:
                b.setImage(b.image().mirrored(true, true));
                break;
            case Turn::MirrorAcross:
                b.setImage(b.image().mirrored(true, false));
                break;
            case Turn::MirrorDown:
                b.setImage(b.image().mirrored(false, true));
                break;
            }
            b.origin = bounds.topLeft();
        }
        for (FillRegion &f : art.fills) {
            typeset::transform(f, m);
            const QPointF half(0.5, 0.5);
            f.gradient.from = m.map(f.gradient.from - half) + half;
            f.gradient.to = m.map(f.gradient.to - half) + half;
        }
        for (VectorStroke &s : art.strokes)
            for (StrokePoint &p : s.points)
                p.pos = m.map(p.pos);
    }

    // The same movement seen in the turned picture.
    void turnMovement(LayerTransform &t, Turn turn)
    {
        const auto negate = [&t](Channel c) { t.channel(c).mapValues(-1, 0); };
        const bool quarter = turn == Turn::Right || turn == Turn::Left;
        if (quarter) {
            std::swap(t.channel(Channel::PosX), t.channel(Channel::PosY));
            std::swap(t.channel(Channel::PivotX), t.channel(Channel::PivotY));
            std::swap(t.channel(Channel::ScaleX), t.channel(Channel::ScaleY));
        }
        if (turn == Turn::Right || turn == Turn::Half || turn == Turn::MirrorAcross) {
            negate(Channel::PosX);
            negate(Channel::PivotX);
        }
        if (turn == Turn::Left || turn == Turn::Half || turn == Turn::MirrorDown) {
            negate(Channel::PosY);
            negate(Channel::PivotY);
        }
        if (turn == Turn::MirrorAcross || turn == Turn::MirrorDown) {
            negate(Channel::Rotation);
            negate(Channel::Skew);
        }
    }

    void turnNotes(QJsonObject &comic, const QTransform &m, Turn turn)
    {
        const bool mirror = turn == Turn::MirrorAcross || turn == Turn::MirrorDown;
        const bool quarter = turn == Turn::Right || turn == Turn::Left;
        if (comic.contains("panel"))
            if (auto f = Frame::fromJson(comic.value("panel").toObject())) {
                f->corners = tidy(m.map(f->corners));
                comic.insert("panel", f->toJson());
            }
        if (comic.contains("tone")) {
            Tone t = Tone::fromJson(comic.value("tone").toObject());
            t.angle = std::fmod((mirror ? 180 - t.angle : t.angle + (quarter ? 90 : 0)) + 360, 180.0);
            comic.insert("tone", t.toJson());
        }
        if (comic.contains("lines"))
            if (auto e = EffectLines::fromJson(comic.value("lines").toObject())) {
                e->place.a = m.map(e->place.a);
                if (!e->focus)
                    e->place.b = m.map(e->place.b);
                else if (quarter)
                    e->place.b = { e->place.b.y(), e->place.b.x() };
                if (mirror)
                    e->place.bend = -e->place.bend;
                comic.insert("lines", e->toJson());
            }
    }

} // namespace

QRectF contentBounds(const Document &doc, const Layer &layer)
{
    if (!layer.visible)
        return {};
    QRectF out;
    if (layer.isContainer()) {
        for (const auto &c : layer.children)
            out |= contentBounds(doc, *c);
        return out;
    }
    const Drawing *d = layer.isDrawingLayer() ? layer.drawingAt(layer.sourceFrame(doc.currentFrame())) : nullptr;
    if (!d)
        return {};
    for (const ArtContent &art : d->art)
        out |= artBounds(art);
    for (const auto &[uid, art] : d->subArt)
        out |= artBounds(art);
    return out.isEmpty() ? out : layer.worldTransform(doc.currentFrame()).mapRect(out);
}

bool align(Document &doc, const QVector<Uid> &layers, Align how)
{
    const auto all = items(doc, layers);
    if (all.isEmpty())
        return false;
    QRectF around = all.size() == 1 ? doc.scene().cameraRect() : QRectF();
    for (const Item &i : all)
        if (all.size() > 1)
            around |= i.box;
    const int before = doc.undoStack()->index();
    doc.beginMacro(words("Align"));
    for (const Item &i : all) {
        QPointF by;
        switch (how) {
        case Align::Left:
            by.setX(around.left() - i.box.left());
            break;
        case Align::Centre:
            by.setX(around.center().x() - i.box.center().x());
            break;
        case Align::Right:
            by.setX(around.right() - i.box.right());
            break;
        case Align::Top:
            by.setY(around.top() - i.box.top());
            break;
        case Align::Middle:
            by.setY(around.center().y() - i.box.center().y());
            break;
        case Align::Bottom:
            by.setY(around.bottom() - i.box.bottom());
            break;
        }
        moveBy(doc, i.uid, by);
    }
    doc.endMacro();
    return doc.undoStack()->index() > before;
}

bool distribute(Document &doc, const QVector<Uid> &layers, bool sideways)
{
    auto all = items(doc, layers);
    if (all.size() < 3)
        return false;
    const auto start = [sideways](const QRectF &r) { return sideways ? r.left() : r.top(); };
    const auto size = [sideways](const QRectF &r) { return sideways ? r.width() : r.height(); };
    std::sort(all.begin(), all.end(), [sideways](const Item &a, const Item &b) {
        return sideways ? a.box.center().x() < b.box.center().x() : a.box.center().y() < b.box.center().y();
    });
    double filled = 0;
    for (const Item &i : all)
        filled += size(i.box);
    const double room = start(all.last().box) + size(all.last().box) - start(all.first().box);
    const double gap = (room - filled) / (all.size() - 1);
    double at = start(all.first().box);
    doc.beginMacro(words("Distribute"));
    for (const Item &i : all) {
        const double by = at - start(i.box);
        moveBy(doc, i.uid, sideways ? QPointF(by, 0) : QPointF(0, by));
        at += size(i.box) + gap;
    }
    doc.endMacro();
    return true;
}

void turnCanvas(Document &doc, Turn turn)
{
    QTransform m;
    switch (turn) {
    case Turn::Right:
        m = QTransform(0, 1, -1, 0, 0, 0);
        break;
    case Turn::Left:
        m = QTransform(0, -1, 1, 0, 0, 0);
        break;
    case Turn::Half:
        m = QTransform(-1, 0, 0, -1, 0, 0);
        break;
    case Turn::MirrorAcross:
        m = QTransform(-1, 0, 0, 1, 0, 0);
        break;
    case Turn::MirrorDown:
        m = QTransform(1, 0, 0, -1, 0, 0);
        break;
    }
    const QString text = turn == Turn::MirrorAcross || turn == Turn::MirrorDown ? words("Mirror Canvas")
                                                                               : words("Rotate Canvas");
    QVector<Uid> layers;
    for (const Layer *l : doc.scene().layersInOrder())
        layers << l->uid;
    doc.beginMacro(text);
    doc.clearSelection(text);
    for (Uid uid : std::as_const(layers)) {
        doc.modifyLayer(uid, text, [&](Layer &l) {
            turnMovement(l.transform, turn);
            if (l.mask)
                turnArt(l.mask->art, m, turn);
            for (LayerEffect &e : l.effects)
                if (e.mask)
                    turnArt(e.mask->art, m, turn);
            turnNotes(l.comic, m, turn);
        });
        const Layer *l = doc.layer(uid);
        if (!l->isDrawingLayer())
            continue;
        QVector<QString> names;
        for (const auto &[name, d] : l->drawings)
            names << name;
        for (const QString &name : std::as_const(names)) {
            Drawing d = *doc.layer(uid)->findDrawing(name);
            for (ArtContent &art : d.art)
                turnArt(art, m, turn);
            for (auto &[sub, art] : d.subArt)
                turnArt(art, m, turn);
            d.pivot = m.map(d.pivot);
            doc.setDrawing(uid, d, text);
        }
    }
    doc.modifyCamera(text, [turn](LayerTransform &t) { turnMovement(t, turn); });
    const Scene &scene = doc.scene();
    if (turn == Turn::Right || turn == Turn::Left)
        doc.setSceneSettings(scene.height, scene.width, scene.fps, scene.frameCount, scene.backgroundColor);
    doc.endMacro();
}

int deleteOutsideSelection(Document &doc)
{
    const SelectionMask chosen = doc.selection();
    if (chosen.isEmpty())
        return 0;
    const QString text = words("Delete Outside Selection");
    const int frame = doc.currentFrame();
    QPainterPath inside = chosen.outline();
    inside.setFillRule(Qt::OddEvenFill);
    QVector<Uid> layers;
    for (const Layer *l : doc.scene().layersInOrder())
        if (l->isDrawingLayer() && !l->selectionStore && l->isEffectivelyVisible() && !l->isEffectivelyLocked()
            && l->drawingAt(l->sourceFrame(frame)) && l->comic.value("panelBorder").isUndefined())
            layers << l->uid;
    int changed = 0;
    doc.beginMacro(text);
    for (Uid uid : std::as_const(layers)) {
        const Layer *l = doc.layer(uid);
        Drawing d = *l->drawingAt(l->sourceFrame(frame));
        const QTransform world = l->worldTransform(frame);
        const QPainterPath local = world.inverted().map(inside);
        bool touched = false;
        const auto wipe = [&](ArtContent &art) {
            BitmapCanvas &b = art.bitmap;
            if (!b.isNull()) {
                QImage image = b.image().convertToFormat(QImage::Format_ARGB32_Premultiplied);
                bool any = false;
                for (int y = 0; y < image.height(); ++y) {
                    QRgb *row = reinterpret_cast<QRgb *>(image.scanLine(y));
                    for (int x = 0; x < image.width(); ++x) {
                        if (!qAlpha(row[x]))
                            continue;
                        const int keep = chosen.valueAt(world.map(b.toLocal(QPointF(x + 0.5, y + 0.5))));
                        if (keep >= 255)
                            continue;
                        const QRgb p = row[x];
                        row[x] = qRgba(qRed(p) * keep / 255, qGreen(p) * keep / 255, qBlue(p) * keep / 255,
                            qAlpha(p) * keep / 255);
                        any = true;
                    }
                }
                if (any) {
                    b.setImage(image);
                    touched = true;
                }
            }
            for (qsizetype i = art.fills.size() - 1; i >= 0; --i) {
                FillRegion &f = art.fills[i];
                if (local.contains(f.path.boundingRect()))
                    continue;
                f.path = f.path.intersected(local);
                f.textSource = {};
                if (f.path.isEmpty())
                    art.fills.removeAt(i);
                touched = true;
            }
            const auto gone = art.strokes.removeIf([&](const VectorStroke &s) {
                return std::none_of(s.points.begin(), s.points.end(),
                    [&](const StrokePoint &p) { return chosen.valueAt(world.map(p.pos)) > 0; });
            });
            touched = touched || gone > 0;
        };
        for (ArtContent &art : d.art)
            wipe(art);
        for (auto &[sub, art] : d.subArt)
            wipe(art);
        if (touched) {
            doc.setDrawing(uid, d, text);
            ++changed;
        }
    }
    doc.endMacro();
    return changed;
}

Uid drawingsToLayers(Document &doc, Uid uid)
{
    const Layer *source = doc.layer(uid);
    if (!source || !source->isDrawingLayer() || source->isEffectivelyLocked() || source->drawings.size() < 2)
        return 0;
    const Uid parent = source->parent->uid;
    const int index = source->indexInParent();
    auto folder = std::make_unique<Layer>(LayerType::Group, source->name);
    folder->uid = newUid();
    folder->blend = BlendMode::PassThrough;
    folder->resizeExposure(doc.scene().frameCount);
    QStringList names = source->drawingNames();
    for (const QString &name : std::as_const(names)) {
        auto one = source->clone(true);
        one->name = source->name + QLatin1Char(' ') + name;
        std::erase_if(one->drawings, [&name](const auto &d) { return d.first != name; });
        for (QString &cell : one->exposure)
            if (cell != name)
                cell.clear();
        one->followLength = source->followLength && source->exposure.value(source->exposure.size() - 1) == name;
        folder->addChild(std::move(one));
    }
    doc.beginMacro(words("Drawings to Layers"));
    doc.removeLayer(uid);
    Layer *added = doc.insertLayer(std::move(folder), parent, index, words("Drawings to Layers"));
    const Uid made = added ? added->uid : 0;
    doc.endMacro();
    return made;
}

Uid layersToDrawings(Document &doc, Uid uid)
{
    const Layer *folder = doc.layer(uid);
    if (!folder || folder->type != LayerType::Group || folder->isEffectivelyLocked() || folder == doc.rootLayer()
        || folder->children.empty()
        || !std::all_of(folder->children.begin(), folder->children.end(),
            [](const auto &c) { return c->isDrawingLayer(); }))
        return 0;
    auto one = folder->children.front()->clone(true);
    one->name = folder->name;
    one->drawings.clear();
    one->exposure.assign(doc.scene().frameCount, QString());
    one->followLength = false;
    int number = 1;
    // The top layer wins where several show something at once.
    for (const auto &c : folder->children) {
        QHash<QString, QString> renamed;
        for (const QString &name : c->drawingNames()) {
            QString fresh = name;
            while (one->drawings.count(fresh))
                fresh = QString::number(number++);
            renamed.insert(name, fresh);
            Drawing d = *c->findDrawing(name);
            d.name = fresh;
            one->drawings.emplace(fresh, d);
        }
        for (int f = 0; f < int(one->exposure.size()) && f < int(c->exposure.size()); ++f)
            if (one->exposure[f].isEmpty() && !c->exposure[f].isEmpty())
                one->exposure[f] = renamed.value(c->exposure[f]);
        one->followLength = one->followLength || c->followLength;
    }
    const Uid parent = folder->parent->uid;
    const int index = folder->indexInParent();
    doc.beginMacro(words("Layers to Drawings"));
    doc.removeLayer(uid);
    Layer *added = doc.insertLayer(std::move(one), parent, index, words("Layers to Drawings"));
    const Uid made = added ? added->uid : 0;
    doc.endMacro();
    return made;
}

namespace {

    QVector<Uid> chosenLayers(const Document &doc)
    {
        QVector<Uid> out = doc.layerSelection();
        if (out.size() < 2 || !out.contains(doc.currentLayerUid()))
            out = { doc.currentLayerUid() };
        return out;
    }
    bool hasLayer(const AppContext &c) { return c.doc && c.doc->currentLayer(); }
    bool hasSelection(const AppContext &c) { return c.doc && c.doc->hasSelection(); }

} // namespace

#define WP_ALIGN(id, text, order, how)                                                                                \
    WP_REGISTER_COMMAND({ id, QT_TRANSLATE_NOOP("wp::Commands", text), "Layer/Align", order, {},                      \
        [](const AppContext &c) { align(*c.doc, chosenLayers(*c.doc), how); }, hasLayer })
WP_ALIGN("layer.alignLeft", "Align Left", 660, Align::Left)
WP_ALIGN("layer.alignCentre", "Align Centres Across", 661, Align::Centre)
WP_ALIGN("layer.alignRight", "Align Right", 662, Align::Right)
WP_ALIGN("layer.alignTop", "Align Top", 663, Align::Top)
WP_ALIGN("layer.alignMiddle", "Align Middles", 664, Align::Middle)
WP_ALIGN("layer.alignBottom", "Align Bottom", 665, Align::Bottom)
#undef WP_ALIGN

WP_REGISTER_COMMAND({ "layer.distributeAcross", QT_TRANSLATE_NOOP("wp::Commands", "Distribute Across"), "Layer/Align",
    700, {}, [](const AppContext &c) { distribute(*c.doc, chosenLayers(*c.doc), true); },
    [](const AppContext &c) { return c.doc && c.doc->layerSelection().size() > 2; } })
WP_REGISTER_COMMAND({ "layer.distributeDown", QT_TRANSLATE_NOOP("wp::Commands", "Distribute Down"), "Layer/Align", 701,
    {}, [](const AppContext &c) { distribute(*c.doc, chosenLayers(*c.doc), false); },
    [](const AppContext &c) { return c.doc && c.doc->layerSelection().size() > 2; } })

#define WP_TURN(id, text, order, turn)                                                                                \
    WP_REGISTER_COMMAND({ id, QT_TRANSLATE_NOOP("wp::Commands", text), "Scene/Rotate Canvas", order, {},              \
        [](const AppContext &c) { turnCanvas(*c.doc, turn); } })
WP_TURN("scene.rotateRight", "Quarter Turn Right", 460, Turn::Right)
WP_TURN("scene.rotateLeft", "Quarter Turn Left", 461, Turn::Left)
WP_TURN("scene.rotateHalf", "Half Turn", 462, Turn::Half)
WP_TURN("scene.mirrorAcross", "Mirror Left to Right", 463, Turn::MirrorAcross)
WP_TURN("scene.mirrorDown", "Mirror Top to Bottom", 464, Turn::MirrorDown)
#undef WP_TURN

WP_REGISTER_COMMAND({ "selection.deleteOutside", QT_TRANSLATE_NOOP("wp::Commands", "Delete Outside Selection"),
    "Selection", 420, {}, [](const AppContext &c) { deleteOutsideSelection(*c.doc); }, hasSelection })

WP_REGISTER_COMMAND({ "layer.drawingsToLayers", QT_TRANSLATE_NOOP("wp::Commands", "Each Drawing to Its Own Layer"),
    "Layer", 230, {}, [](const AppContext &c) { drawingsToLayers(*c.doc, c.doc->currentLayerUid()); },
    [](const AppContext &c) {
        const Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
        return l && l->isDrawingLayer() && l->drawings.size() > 1;
    } })
WP_REGISTER_COMMAND({ "layer.layersToDrawings", QT_TRANSLATE_NOOP("wp::Commands", "Folder's Layers to One Layer"),
    "Layer", 231, {},
    [](const AppContext &c) {
        const Layer *l = c.doc->currentLayer();
        layersToDrawings(*c.doc, l->type == LayerType::Group ? l->uid : l->parent->uid);
    },
    [](const AppContext &c) {
        const Layer *l = c.doc ? c.doc->currentLayer() : nullptr;
        return l && (l->type == LayerType::Group || (l->parent && l->parent != c.doc->rootLayer()));
    } })

} // namespace wp::comic
