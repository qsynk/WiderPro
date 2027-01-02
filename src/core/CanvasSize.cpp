#include "core/TextSource.h"
#include "core/CanvasSize.h"

#include "core/Commands.h"

#include <QtMath>

#include <algorithm>
#include <cmath>
#include <vector>

namespace wp::canvasSize {
namespace {

    bool valid(QSize size)
    {
        return size.width() >= 16 && size.height() >= 16 && size.width() <= 16384
            && size.height() <= 16384;
    }

    QString sizeError()
    {
        return QObject::tr("Width and height must each be between 16 and 16,384 pixels.");
    }

    void transform(LayerTransform &t, double scale, QPointF offset)
    {
        t.channel(Channel::PosX).mapValues(scale, offset.x());
        t.channel(Channel::PosY).mapValues(scale, offset.y());
        t.channel(Channel::PivotX).mapValues(scale, 0);
        t.channel(Channel::PivotY).mapValues(scale, 0);
    }

    struct Change {
        Uid uid;
        LayerTransform transform;
        std::optional<LayerMask> mask;
        QVector<LayerEffect> effects;
        std::vector<Drawing> drawings;
    };

    bool scaleArt(ArtContent &art, double factor, QPointF offset, qint64 &remaining)
    {
        auto &b = art.bitmap;
        if (!b.isNull()) {
            if (factor != 1) {
                const int w = std::max(1, qRound(b.image.width() * factor));
                const int h = std::max(1, qRound(b.image.height() * factor));
                if (w > 32767 || h > 32767 || qint64(w) * h > 64 * 1024 * 1024
                    || (remaining -= qint64(w) * h * 4) < 0)
                    return false;
                b.image = b.image.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                if (b.image.isNull())
                    return false;
            }
            b.origin = b.origin * factor + offset;
        }
        QTransform xf;
        xf.translate(offset.x(), offset.y());
        xf.scale(factor, factor);
        for (auto &fill : art.fills)
            typeset::transform(fill, xf);
        for (auto &stroke : art.strokes) {
            stroke.modifiers.boil *= factor;
            stroke.modifiers.dash *= factor;
            stroke.modifiers.gap *= factor;
            stroke.width *= factor;
            stroke.minWidth *= factor;
            for (auto &pt : stroke.points)
                pt.pos = xf.map(pt.pos);
        }
        return true;
    }

    QString change(Document &doc, QSize size, double factor, QPointF delta, const QString &text,
        const Progress &progress = { })
    {
        Scene &scene = doc.scene();
        if (!valid(size))
            return sizeError();
        if (size == QSize(scene.width, scene.height) && delta.isNull() && factor == 1)
            return { };

        // Keep untouched original art until all allocations have succeeded.
        std::vector<Change> changes;
        qint64 budget = 512LL << 20;
        const auto tooLarge
            = QObject::tr("Resampling would use too much memory. The artwork was left unchanged.");
        const auto serial = doc.editSerial();
        const auto layers = scene.layersInOrder();
        int total = int(layers.size());
        for (const auto *l : layers)
            total += int(l->drawings.size());
        int completed = 0;
        auto cancelled = [&] {
            return progress && (!progress(completed++, total) || doc.editSerial() != serial);
        };
        for (auto *l : layers) {
            if (cancelled())
                return { };
            if (l->wrapTileWidth * factor > 16384 || l->wrapTileHeight * factor > 16384)
                return QObject::tr("The new wrap tile would exceed 16,384 pixels.");
            const bool stageMask = l->mask && !l->mask->linked;
            const bool stageFilter = std::any_of(l->effects.cbegin(), l->effects.cend(),
                [](const LayerEffect &e) { return e.mask && !e.mask->linked; });
            const bool top = l->parent == scene.root.get();
            if (factor == 1 && (delta.isNull() || (!top && !stageMask && !stageFilter && !l->selectionStore)))
                continue;
            Change c { l->uid, l->transform, l->mask, l->effects, { } };
            if (l->type == LayerType::Instance && factor != 1) {
                // Its symbol's art is not resampled: the instance is sized instead,
                // about the pivot, which stays a point of the symbol.
                const double px = c.transform.channel(Channel::PivotX).valueAt(0);
                const double py = c.transform.channel(Channel::PivotY).valueAt(0);
                const QPointF shift = top ? delta : QPointF();
                c.transform.channel(Channel::PosX).mapValues(factor, shift.x() + (factor - 1) * px);
                c.transform.channel(Channel::PosY).mapValues(factor, shift.y() + (factor - 1) * py);
                c.transform.channel(Channel::ScaleX).mapValues(factor, 0);
                c.transform.channel(Channel::ScaleY).mapValues(factor, 0);
            } else {
                transform(c.transform, factor, top && !l->selectionStore ? delta : QPointF());
            }
            if (c.mask && !scaleArt(c.mask->art, factor, stageMask ? delta : QPointF(), budget))
                return tooLarge;
            for (auto &e : c.effects) {
                if (e.mask && !scaleArt(e.mask->art, factor, e.mask->linked ? QPointF() : delta, budget))
                    return tooLarge;
            }
            if (factor != 1 || l->selectionStore) {
                const auto shift = l->selectionStore ? delta : QPointF();
                for (const auto &[name, original] : l->drawings) {
                    if (cancelled())
                        return { };
                    Drawing d = original;
                    d.pivot *= factor;
                    for (auto &art : d.art)
                        if (!scaleArt(art, factor, shift, budget))
                            return tooLarge;
                    for (auto &[id, art] : d.subArt)
                        if (!scaleArt(art, factor, shift, budget))
                            return tooLarge;
                    c.drawings.push_back(std::move(d));
                }
            }
            changes.push_back(std::move(c));
        }

        if (cancelled())
            return { };
        doc.beginMacro(text);
        doc.setSceneSettings(
            size.width(), size.height(), scene.fps, scene.frameCount, scene.backgroundColor);
        for (const Change &c : changes) {
            doc.modifyLayer(c.uid, text, [&](Layer &l) {
                l.transform = c.transform;
                if (!l.fileSource.isEmpty())
                    l.fileScale *= factor;
                l.mask = c.mask;
                l.effects = c.effects;
                if (l.wrapTileWidth > 0)
                    l.wrapTileWidth = std::max(1, qRound(l.wrapTileWidth * factor));
                if (l.wrapTileHeight > 0)
                    l.wrapTileHeight = std::max(1, qRound(l.wrapTileHeight * factor));
            });
            for (const auto &d : c.drawings)
                doc.setDrawing(c.uid, d, text);
        }
        if (factor != 1) {
            doc.modifyCamera(text, [&](LayerTransform &camera) { transform(camera, factor, { }); });
            const double before = scene.cameraShake.amplitude;
            doc.undoStack()->push(new SnapshotCommand<double>(
                text, before, before * factor, [&doc](double amplitude) {
                    doc.scene().cameraShake.amplitude = amplitude;
                    doc.notifyCameraChanged();
                }));
        }
        if (!scene.rig.isDefault()) {
            doc.modifyCameraState(text, [&](CameraState &state) {
                for (CameraSetup &other : state.rig.others)
                    if (factor != 1)
                        transform(other.move, factor, { });
                camera::mapStage(state.rig, factor, delta);
            });
        }
        if (!scene.guides.isEmpty()) {
            doc.modifyGuides(text, [&](QVector<Guide> &guides) {
                for (auto &g : guides) {
                    g.origin = g.origin * factor + delta;
                    if (!g.area.isEmpty())
                        g.area = QRectF(g.area.topLeft() * factor + delta, g.area.size() * factor);
                    g.spacing *= factor;
                    g.radii *= factor;
                    for (auto &point : g.points)
                        point *= factor;
                    g.horizonY = g.horizonY * factor + delta.y();
                    g.vp1 = g.vp1 * factor + delta;
                    g.vp2 = g.vp2 * factor + delta;
                    g.vp3 = g.vp3 * factor + delta;
                }
            });
        }
        if (doc.hasSelection()) {
            auto sel = doc.selection();
            sel.origin = sel.origin * factor + delta;
            sel.scale *= factor;
            doc.setSelection(sel, text);
        }
        doc.endMacro();
        return { };
    }

    // Convert a displacement in camera pixels into stage coordinates, independent
    // of the camera's translation. Other camera frames keep their relative motion.
    QPointF stageDelta(Document &doc, QPointF distance)
    {
        const auto camera = doc.scene().cameraMatrixAt(doc.currentFrame());
        return camera.map(distance) - camera.map(QPointF());
    }
} // namespace

QString resize(Document &doc, QSize size, QPointF anchor)
{
    if (!valid(size))
        return sizeError();
    const auto &scene = doc.scene();
    const QPointF move((size.width() - scene.width) * (std::clamp(anchor.x(), 0., 1.) - .5),
        (size.height() - scene.height) * (std::clamp(anchor.y(), 0., 1.) - .5));
    return change(doc, size, 1, stageDelta(doc, move), QObject::tr("Change Canvas Size"));
}

QString crop(Document &doc)
{
    if (!doc.hasSelection() || doc.selection().outsideSelected)
        return QObject::tr("Select a bounded area to crop.");
    bool ok = false;
    const auto inverse = doc.scene().cameraMatrixAt(doc.currentFrame()).inverted(&ok);
    if (!ok)
        return QObject::tr("The camera transform cannot be inverted.");
    const QRectF box = inverse.mapRect(doc.selection().bounds());
    if (box.isEmpty() || box.width() > 16384 || box.height() > 16384)
        return sizeError();
    const QSize size(std::max(16, qCeil(box.width())), std::max(16, qCeil(box.height())));
    return change(doc, size, 1, stageDelta(doc, -box.center()), QObject::tr("Crop to Selection"));
}

QString resample(Document &doc, int width, const Progress &progress)
{
    if (width < 16 || width > 16384 || doc.scene().width <= 0)
        return sizeError();
    const double factor = double(width) / doc.scene().width;
    const double height = doc.scene().height * factor;
    if (height > 16384.5)
        return sizeError();
    return change(doc, QSize(width, qRound(height)), factor, { },
        QObject::tr("Change Image Resolution"), progress);
}

} // namespace wp::canvasSize
