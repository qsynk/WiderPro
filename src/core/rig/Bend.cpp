#include "core/rig/Bend.h"

#include "core/Layer.h"
#include "core/rig/Rig.h"
#include "geom/MeshWarp.h"

#include <QLineF>
#include <QPainter>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wp::rig {
namespace {
    void maskArt(QPainter &p, const ArtContent &a)
    {
        if (!a.bitmap.image.isNull())
            p.drawImage(a.bitmap.bounds(), a.bitmap.image);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        for (const auto &f : a.fills)
            p.drawPath(f.path);
        for (const auto &s : a.strokes) {
            QPolygonF path;
            for (const auto &v : s.points)
                path << v.pos;
            p.setPen(QPen(Qt::white, std::max(1., double(s.width)), Qt::SolidLine, Qt::RoundCap,
                Qt::RoundJoin));
            if (s.closed)
                p.drawPolygon(path);
            else
                p.drawPolyline(path);
        }
    }
    void paint(
        const Rig &r, const geom::MeshGrid &g, const QTransform &local, QVector<WpWeights> &weights)
    {
        const auto dx = g.rect.width() / g.cols, dy = g.rect.height() / g.rows;
        for (const auto &dab : r.paint) {
            const auto c = local.map(dab.at);
            const auto radius = dab.radius * std::sqrt(std::abs(local.determinant()));
            const auto a = (c - g.rect.topLeft());
            auto limit = [](double x, int n) { return int(std::clamp(x, 0., double(n))); };
            for (int y = limit((a.y() - radius) / dy, g.rows);
                y <= limit((a.y() + radius) / dy, g.rows); ++y) {
                for (int x = limit((a.x() - radius) / dx, g.cols);
                    x <= limit((a.x() + radius) / dx, g.cols); ++x) {
                    if (QLineF(g.original(x, y), c).length() <= radius)
                        weights[y * (g.cols + 1) + x] = { uint32_t(dab.joint + 1), 0, 0, 1 };
                }
            }
        }
    }
    bool bitmap(BitmapCanvas &b, const geom::MeshGrid &g, const QRectF &clip)
    {
        if (b.image.isNull())
            return true;
        if (!(b.scale > 0.))
            return false;
        QRectF target = g.warpedBounds();
        if (!clip.isEmpty())
            target = target.intersected(clip.adjusted(-2, -2, 2, 2));
        if (target.isEmpty()) {
            b.image = { };
            return true;
        }
        QRectF pixels(b.toPixel(target.topLeft()), b.toPixel(target.bottomRight()));
        if (!(std::abs(pixels.x()) < 1.e8 && std::abs(pixels.y()) < 1.e8 && pixels.width() < 32768
                && pixels.height() < 32768))
            return false;
        const QRect rect = pixels.toAlignedRect();
        if (qint64(rect.width()) * rect.height() > 64000000)
            return false;
        const bool deep = b.image.depth() == 64;
        const auto format = deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888;
        const auto input = b.image.convertToFormat(format);
        QImage output(rect.size(), format);
        if (input.isNull() || output.isNull())
            return false;
        QVector<WpRigPoint> nodes;
        nodes.reserve(g.points.size());
        for (auto v : g.points)
            nodes << point(b.toPixel(v));
        WpRigGrid grid { point(b.toPixel(g.rect.topLeft())), g.rect.width() / g.cols / b.scale,
            g.rect.height() / g.rows / b.scale, g.cols + 1, g.rows + 1 };
        if (!wp_rig_warp(input.constBits(), { input.width(), input.height(), 0, 0 }, output.bits(),
                { rect.width(), rect.height(), rect.x(), rect.y() }, deep ? 16 : 8, grid,
                nodes.constData()))
            return false;
        b.origin = b.toLocal(rect.topLeft());
        b.image = std::move(output).convertToFormat(
            deep ? QImage::Format_RGBA64_Premultiplied : QImage::Format_ARGB32_Premultiplied);
        return !b.image.isNull();
    }
    void subdivide(VectorStroke &s, double step)
    {
        if (s.points.size() < 2)
            return;
        QVector<StrokePoint> out;
        const auto &points = std::as_const(s.points);
        out << points.first();
        for (int i = 1; i < points.size() + int(s.closed); ++i) {
            const auto a = points[i - 1], b = points[i % points.size()];
            int parts = int(std::clamp(std::ceil(QLineF(a.pos, b.pos).length() / step), 1., 256.));
            for (int j = 1; j < parts; ++j) {
                double t = double(j) / parts;
                StrokePoint m = a;
                m.pos = a.pos + (b.pos - a.pos) * t;
                m.pressure = float(std::lerp(a.pressure, b.pressure, t));
                out << m;
            }
            if (i < points.size())
                out << b;
        }
        s.points = std::move(out);
    }
}
std::optional<Drawing> bend(
    const Layer &layer, const Drawing &drawing, int frame, const QRectF &clip)
{
    const auto *owner = &layer;
    if (!owner->rig && owner->rigidJoint < 0 && owner->parent)
        owner = owner->parent;
    if (!owner->rig || !owner->rig->enabled)
        return { };
    const auto &r = *owner->rig;
    const auto state = r.at(std::max(0, frame));
    if (state.poses.isEmpty())
        return { };
    bool moved = false;
    for (int i = 0; i < state.poses.size(); ++i) {
        const auto &p = state.poses[i];
        if (std::abs(p.turn) > 1e-10 || p.scale != 1.
            || QLineF(point(p.a), r.joints[i].a).length() > 1e-8) {
            moved = true;
            break;
        }
    }
    if (!moved)
        return { };
    QTransform parent;
    if (owner != &layer)
        parent = layer.transform.matrixAt(frame);
    bool ok = false;
    const auto local = parent.inverted(&ok);
    if (!ok)
        return { };
    geom::MeshGrid g;
    g.rect = drawing.bounds().adjusted(-4, -4, 4, 4);
    const double step = std::max(4., std::max(g.rect.width(), g.rect.height()) / 240.);
    if (!g.rect.isValid() || !(step < 1.e5))
        return { };
    g.cols = std::max(1, int(std::ceil(g.rect.width() / step)));
    g.rows = std::max(1, int(std::ceil(g.rect.height() / step)));
    const int w = g.cols + 1, h = g.rows + 1;
    WpRigGrid grid { point(g.rect.topLeft()), g.rect.width() / g.cols, g.rect.height() / g.rows, w,
        h };
    QImage mask(w, h, QImage::Format_Alpha8);
    mask.fill(0);
    {
        QPainter p(&mask);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(.5, .5);
        p.scale(1 / grid.dx, 1 / grid.dy);
        p.translate(-g.rect.topLeft());
        for (const auto &a : drawing.art)
            maskArt(p, a);
        for (const auto &[uid, a] : drawing.subArt)
            maskArt(p, a);
    }
    QVector<uint8_t> bytes(w * h);
    for (int y = 0; y < h; ++y)
        std::copy_n(mask.constScanLine(y), w, bytes.data() + y * w);
    auto bones = state.bones;
    auto poses = state.poses;
    if (!parent.isIdentity()) {
        for (auto &b : bones) {
            b.a = point(local.map(point(b.a)));
            b.b = point(local.map(point(b.b)));
            b.radius *= std::sqrt(std::abs(local.determinant()));
        }
        for (auto &v : poses) {
            v.a = point(local.map(point(v.a)));
            v.b = point(local.map(point(v.b)));
            if (local.determinant() < 0)
                v.turn = -v.turn;
        }
    }
    QVector<WpWeights> weights(w * h);
    QVector<WpRigPoint> nodes(w * h);
    const int n = int(bones.size());
    if (!wp_rig_bind(bones.constData(), n, grid, bytes.constData(), weights.data()))
        return { };
    paint(r, g, local, weights);
    if (!wp_rig_grid(
            bones.constData(), poses.constData(), n, grid, weights.constData(), nodes.data()))
        return { };
    g.points.reserve(nodes.size());
    for (auto p : std::as_const(nodes))
        g.points << point(p);
    if (g.isIdentity())
        return { };
    Drawing result = drawing;
    auto apply = [&](ArtContent &a) {
        if (a.isEmpty())
            return true;
        for (auto &s : a.strokes)
            subdivide(s, step);
        geom::warpVector(a, g);
        return bitmap(a.bitmap, g, clip);
    };
    for (auto &a : result.art)
        if (!apply(a))
            return { };
    for (auto &[uid, a] : result.subArt)
        if (!apply(a))
            return { };
    return result;
}
}
