#include "tools/select/SnapCollect.h"

#include "app/Theme.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QImage>
#include <QPainter>

#include <algorithm>

namespace wp {

namespace {
    constexpr int kMaxBoxes = 600;
    constexpr int kMaxPoints = 3000;
    constexpr int kFewPoints = 16; // Lines and shapes: every point counts
    constexpr int kMaxPictures = 8; // Layers of pixels whose painted box is looked up

    void addStrokePoints(QVector<QPointF> &out, const VectorStroke &s, const QTransform &t)
    {
        if (s.points.isEmpty() || out.size() >= kMaxPoints)
            return;
        if (s.points.size() <= kFewPoints) {
            for (const StrokePoint &p : s.points)
                out << t.map(QPointF(p.pos));
        } else {
            out << t.map(QPointF(s.points.first().pos)) << t.map(QPointF(s.points.last().pos));
        }
    }
}

QRect paintedBounds(const QImage &image)
{
    const QImage argb = image.format() == QImage::Format_ARGB32_Premultiplied
        ? image
        : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int left = argb.width(), right = -1, top = argb.height(), bottom = -1;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        int x = 0;
        while (x < argb.width() && !qAlpha(line[x]))
            ++x;
        if (x == argb.width())
            continue;
        int last = argb.width() - 1;
        while (!qAlpha(line[last]))
            --last;
        left = std::min(left, x);
        right = std::max(right, last);
        top = std::min(top, y);
        bottom = y;
    }
    return right < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

snapping::Targets collectSnapTargets(const Document &doc, const sel::ItemSet &skip)
{
    snapping::Targets out;
    const Scene &scene = doc.scene();
    out.addBox(scene.cameraRect());
    const int frame = doc.currentFrame();
    const Layer *current = doc.currentLayer();
    int pictures = 0;
    const auto add = [&out](const QRectF &r) {
        if (!r.isEmpty() && out.boxes.size() < kMaxBoxes) {
            out.addBox(r);
            out.boxes << r;
        }
    };
    for (const Layer *layer : scene.drawingLayers()) {
        if (!layer->visible)
            continue;
        const Drawing *d = layer->drawingAt(frame);
        if (!d)
            continue;
        const QTransform toStage = layer->worldTransform(frame);
        const bool own = layer == current;
        QRectF whole; // Another layer counts as one thing
        for (int a = 0; a < kArtLayerCount; ++a) {
            const ArtContent &art = d->art[a];
            const auto item = [&](const QRectF &r) {
                if (own)
                    add(toStage.mapRect(r));
                else
                    whole |= r;
            };
            for (const VectorStroke &s : art.strokes) {
                if (s.type == StrokeType::Invisible || (own && skip.contains(ArtLayer(a), s.uid)))
                    continue;
                item(s.bounds());
                addStrokePoints(out.points, s, toStage);
            }
            for (const FillRegion &f : art.fills)
                if (!(own && skip.contains(ArtLayer(a), f.uid)))
                    item(f.path.boundingRect());
            if (!own && !art.bitmap.isNull() && pictures < kMaxPictures) {
                ++pictures;
                const QRect r = paintedBounds(art.bitmap.image());
                if (!r.isEmpty())
                    whole |= QRectF(art.bitmap.toLocal(r.topLeft()),
                        art.bitmap.toLocal(r.bottomRight() + QPoint(1, 1)));
            }
        }
        if (!whole.isEmpty())
            add(toStage.mapRect(whole));
    }
    return out;
}

QVector<QPointF> snapPointsOf(const Document &doc, const sel::ItemSet &set)
{
    QVector<QPointF> out;
    const Layer *layer = doc.currentLayer();
    const Drawing *d = layer ? layer->drawingAt(doc.currentFrame()) : nullptr;
    if (!d)
        return out;
    const QTransform toStage = layer->worldTransform(doc.currentFrame());
    for (int a = 0; a < kArtLayerCount; ++a) {
        if (set.of(ArtLayer(a)).isEmpty())
            continue;
        for (const VectorStroke &s : sel::slotArt(&doc, *d, ArtLayer(a)).strokes)
            if (out.size() < 64 && set.contains(ArtLayer(a), s.uid))
                addStrokePoints(out, s, toStage);
    }
    return out;
}

void paintSnap(QPainter &p, const snapping::Snap &snap, const QTransform &stageToView,
    const QRectF &view)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Theme::colors().accent, 1.0));
    // A line of the stage, drawn right across the view (the view may be turned).
    const auto across = [&](const QPointF &a, const QPointF &b) {
        const QPointF from = stageToView.map(a);
        QPointF dir = stageToView.map(b) - from;
        const double length = std::hypot(dir.x(), dir.y());
        if (length <= 0)
            return;
        dir *= (view.width() + view.height() + QLineF(from, view.center()).length()) / length;
        p.drawLine(from - dir, from + dir);
    };
    if (snap.x)
        across(QPointF(*snap.x, 0), QPointF(*snap.x, 1));
    if (snap.y)
        across(QPointF(0, *snap.y), QPointF(1, *snap.y));
    if (snap.point) {
        const QPointF at = stageToView.map(*snap.point);
        p.drawEllipse(at, 5, 5);
    }
    for (const QLineF &gap : snap.gaps) {
        const QLineF line = stageToView.map(gap);
        p.drawLine(line);
        QLineF normal = line.normalVector();
        normal.setLength(5);
        const QPointF n = normal.p2() - normal.p1();
        p.drawLine(line.p1() - n, line.p1() + n);
        p.drawLine(line.p2() - n, line.p2() + n);
    }
    p.restore();
}

} // namespace wp
