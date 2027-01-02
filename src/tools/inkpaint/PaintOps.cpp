#include "tools/inkpaint/PaintOps.h"

#include "geom/FillAlgorithm.h"
#include "geom/StrokeGeometry.h"
#include "tools/inkpaint/FillOps.h"

#include <QCoreApplication>
#include <QPainterPathStroker>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp::paintops {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::PaintOps", s);
}

int topFillAt(const ArtContent &art, const QPointF &p)
{
    for (int i = int(art.fills.size()) - 1; i >= 0; --i)
        if (art.fills[i].path.contains(p))
            return i;
    return -1;
}

bool hasAnyBoundary(const QVector<QPainterPath> &s, const QVector<QPolygonF> &t)
{
    return !s.isEmpty() || !t.isEmpty();
}

void gatherBoundaries(const Drawing &d, Uid subLayer, const Params &params,
    QVector<QPainterPath> &shapes, QVector<QPolygonF> &thin)
{
    if (params.ownBoundaries)
        collectBoundaries(d, shapes, thin, subLayer);
    if (params.extraShapes)
        shapes += *params.extraShapes;
    if (params.extraThin)
        thin += *params.extraThin;
}

} // namespace

QPainterPath scaleRegionPath(const QPainterPath &path, double amount)
{
    if (std::abs(amount) < 1e-6 || path.isEmpty())
        return path;
    QPainterPathStroker stroker;
    stroker.setWidth(std::abs(amount) * 2.0);
    stroker.setJoinStyle(Qt::RoundJoin);
    QPainterPath base = path;
    base.setFillRule(Qt::OddEvenFill);
    const QPainterPath ring = stroker.createStroke(base);
    QPainterPath out = amount > 0 ? base.united(ring) : base.subtracted(ring);
    out.setFillRule(Qt::OddEvenFill);
    return out;
}

ArtLayer fillTargetLayer(ArtLayer current)
{
    return current == ArtLayer::Line ? ArtLayer::Colour : current;
}

void collectBoundaries(
    const Drawing &d, QVector<QPainterPath> &shapes, QVector<QPolygonF> &thin, Uid subLayer)
{
    QVector<const ArtContent *> sources;
    sources << &d.layer(ArtLayer::Line) << &d.layer(ArtLayer::Colour);
    if (subLayer) {
        const auto it = d.subArt.find(subLayer);
        if (it != d.subArt.end())
            sources << &it->second;
    }
    for (const ArtContent *src : std::as_const(sources)) {
        for (const VectorStroke &s : src->strokes) {
            if (s.points.isEmpty())
                continue;
            if (s.type == StrokeType::Invisible) {
                QPolygonF poly;
                for (const StrokePoint &p : s.points)
                    poly << p.pos;
                if (s.closed && !poly.isEmpty())
                    poly << poly.first();
                thin.push_back(poly);
            } else {
                shapes.push_back(geom::strokeOutline(s));
            }
        }
    }
}

bool recolourStrokeAt(ArtContent &art, const PaletteList &palettes, const QPointF &local,
    double tolerance, ColorId color, bool *protectedHit)
{
    for (int i = int(art.strokes.size()) - 1; i >= 0; --i) {
        VectorStroke &s = art.strokes[i];
        if (s.type == StrokeType::Invisible || !geom::hitStroke(s, local, tolerance))
            continue;
        if (palettes.isProtected(s.color)) {
            if (protectedHit)
                *protectedHit = true;
            return true;
        }
        s.color = color;
        return true;
    }
    return false;
}

Result paintPoint(Drawing &d, ArtLayer current, const PaletteList &palettes, const QPointF &local,
    const Params &params, Uid subLayer)
{
    Result r;
    ArtContent &target = subLayer ? d.subArt[subLayer] : d.layer(fillTargetLayer(current));
    const int hit = params.region.outside ? -1 : topFillAt(target, local);
    if (hit >= 0 && params.region.similar && params.mode != PaintMode::PaintUnpainted) {
        const QColor seed = palettes.colorOf(target.fills[hit].color);
        for (int i = int(target.fills.size()) - 1; i >= 0; --i) {
            auto &f = target.fills[i];
            const QColor c = palettes.colorOf(f.color);
            if (std::max({ std::abs(seed.red() - c.red()), std::abs(seed.green() - c.green()),
                    std::abs(seed.blue() - c.blue()), std::abs(seed.alpha() - c.alpha()) })
                > params.tolerance)
                continue;
            if (palettes.isProtected(f.color)) {
                ++r.protectedSkipped;
            } else if (params.mode == PaintMode::Unpaint) {
                target.fills.remove(i);
                ++r.removed;
            } else if (params.color != f.color) {
                f.color = params.color;
                ++r.recoloured;
            }
        }
        return r;
    }
    if (hit >= 0) {
        FillRegion &f = target.fills[hit];
        const bool prot = palettes.isProtected(f.color);
        switch (params.mode) {
        case PaintMode::PaintUnpainted:
            r.error = tr("This area is already painted.");
            break;
        case PaintMode::Paint:
        case PaintMode::Repaint:
            if (prot) {
                ++r.protectedSkipped;
                r.error = tr("The colour of this area is protected.");
            } else if (f.color != params.color) {
                f.color = params.color;
                ++r.recoloured;
            } else {
                r.error = tr("This area already has the current colour.");
            }
            break;
        case PaintMode::Unpaint:
            if (prot) {
                ++r.protectedSkipped;
                r.error = tr("The colour of this area is protected.");
            } else {
                target.fills.remove(hit);
                ++r.removed;
            }
            break;
        }
        return r;
    }
    if (params.mode == PaintMode::Repaint) {
        r.error = tr("There is nothing to repaint here.");
        return r;
    }
    if (params.mode == PaintMode::Unpaint) {
        r.error = tr("There is no painted area here.");
        return r;
    }
    QVector<QPainterPath> shapes;
    QVector<QPolygonF> thin;
    gatherBoundaries(d, subLayer, params, shapes, thin);
    if (!hasAnyBoundary(shapes, thin)) {
        r.error = tr("There is no line art to paint inside.");
        return r;
    }
    geom::FillResult fr;
    if ((params.region.outside || params.region.similar) && !params.frame.isEmpty()) {
        fr.path = exteriorPath(
            shapes, thin, params.frame, params.gapClose, params.region, params.toStage);
        fr.ok = !fr.path.isEmpty();
    } else {
        fr = geom::computeFillRegion(shapes, thin, local, params.gapClose, params.maxResolution);
        if (fr.ok && params.region.helpers && params.gapClose > 0) {
            // Pairs of open tips that the boundary expansion joined. The
            // preview owns these guides, never the underlying drawing.
            QVector<QPointF> tips;
            auto add = [&](const ArtContent &a) {
                for (const auto &s : a.strokes) {
                    if (s.closed || s.points.size() < 2)
                        continue;
                    tips << s.points.first().pos << s.points.last().pos;
                }
            };
            add(d.layer(ArtLayer::Line));
            add(d.layer(ArtLayer::Colour));
            if (subLayer)
                add(target);
            std::sort(tips.begin(), tips.end(), [](QPointF a, QPointF b) { return a.x() < b.x(); });
            for (int i = 0; i < tips.size(); ++i) {
                for (int j = i + 1; j < tips.size() && j <= i + 32; ++j) {
                    if (tips[j].x() - tips[i].x() > params.gapClose)
                        break;
                    QLineF gap(tips[i], tips[j]);
                    if (gap.length() > .01 && gap.length() <= params.gapClose
                        && fr.path.boundingRect()
                            .adjusted(-params.gapClose, -params.gapClose, params.gapClose,
                                params.gapClose)
                            .contains(gap.center()))
                        params.region.helpers->append(params.toStage.map(gap));
                }
            }
        }
    }
    if (!fr.ok) {
        r.error = fr.error.isEmpty() ? tr("This area is not closed.") : fr.error;
        return r;
    }
    FillRegion f;
    f.uid = newUid();
    f.path = scaleRegionPath(fr.path, params.areaScale);
    f.color = params.color;
    if (params.region.outside || params.region.similar)
        target.fills.prepend(f);
    else
        target.fills.push_back(f);
    ++r.created;
    return r;
}

Result paintLasso(Drawing &d, ArtLayer current, const PaletteList &palettes,
    const QPolygonF &lasso, const Params &params, Uid subLayer)
{
    Result r;
    if (lasso.size() < 3) {
        r.error = tr("The lasso is too small.");
        return r;
    }
    ArtContent &target = subLayer ? d.subArt[subLayer] : d.layer(fillTargetLayer(current));
    QPainterPath lassoPath;
    lassoPath.addPolygon(lasso);
    lassoPath.closeSubpath();

    // Existing fills touched by the lasso.
    if (params.mode != PaintMode::PaintUnpainted) {
        for (int i = int(target.fills.size()) - 1; i >= 0; --i) {
            FillRegion &f = target.fills[i];
            if (!f.path.intersects(lassoPath))
                continue;
            if (palettes.isProtected(f.color)) {
                ++r.protectedSkipped;
                continue;
            }
            if (params.mode == PaintMode::Unpaint) {
                target.fills.remove(i);
                ++r.removed;
            } else if (f.color != params.color) {
                f.color = params.color;
                ++r.recoloured;
            }
        }
    }
    if (params.mode == PaintMode::Paint || params.mode == PaintMode::PaintUnpainted) {
        QVector<QPainterPath> shapes;
        QVector<QPolygonF> thin;
        gatherBoundaries(d, subLayer, params, shapes, thin);
        if (hasAnyBoundary(shapes, thin)) {
            const QRectF box = lassoPath.boundingRect();
            const int cells = 24;
            const double step = std::max(std::max(box.width(), box.height()) / cells, 1.0);
            QVector<QPainterPath> done;
            for (double y = box.top() + step / 2; y < box.bottom(); y += step) {
                for (double x = box.left() + step / 2; x < box.right(); x += step) {
                    const QPointF seed(x, y);
                    if (!lassoPath.contains(seed) || topFillAt(target, seed) >= 0)
                        continue;
                    bool skip = false;
                    for (const QPainterPath &p : std::as_const(done))
                        if (p.contains(seed)) {
                            skip = true;
                            break;
                        }
                    if (skip)
                        continue;
                    if (params.cancel && params.cancel->load()) {
                        r.error = tr("The fill was cancelled.");
                        return r;
                    }
                    const geom::FillResult fr = geom::computeFillRegion(
                        shapes, thin, seed, params.gapClose, std::min(params.maxResolution, 1024));
                    if (!fr.ok)
                        continue;
                    FillRegion f;
                    f.uid = newUid();
                    f.path = scaleRegionPath(fr.path, params.areaScale);
                    f.color = params.color;
                    target.fills.push_back(f);
                    done.push_back(fr.path);
                    ++r.created;
                }
            }
        } else {
            r.error = tr("There is no line art to paint inside.");
        }
    }
    if (r.changes() == 0 && r.error.isEmpty())
        r.error = r.protectedSkipped ? tr("Only protected colours were found.")
                                     : tr("No closed area found inside the selection.");
    return r;
}

Result bitmapFill(
    ArtContent &art, const QPointF &local, const Params &params, const PaletteList &palettes)
{
    Result r;
    BitmapCanvas &bm = art.bitmap;
    if (bm.isNull()) {
        r.error = tr("This bitmap layer is empty.");
        return r;
    }
    const QPointF px = bm.toPixel(local);
    const QPoint seed(int(std::floor(px.x())), int(std::floor(px.y())));
    if (!bm.rect().contains(seed)) {
        r.error = tr("Click inside the bitmap.");
        return r;
    }
    if (bm.image().format() != QImage::Format_ARGB32_Premultiplied)
        bm.setImage(bm.image().convertToFormat(QImage::Format_ARGB32_Premultiplied));
    const bool transparentSeed = qAlpha(bm.image().pixel(seed)) < 8;
    if (params.mode == PaintMode::Unpaint && transparentSeed) {
        r.error = tr("There is nothing to unpaint here.");
        return r;
    }
    if (params.mode == PaintMode::PaintUnpainted && !transparentSeed) {
        r.error = tr("This area is already painted.");
        return r;
    }
    if (params.mode == PaintMode::Repaint && transparentSeed) {
        r.error = tr("There is nothing to repaint here.");
        return r;
    }
    const auto &options = params.region;
    QTransform pixels;
    pixels.translate(bm.origin.x(), bm.origin.y());
    pixels.scale(bm.scale, bm.scale);
    const int gap = qRound(std::clamp(params.gapClose / std::max(1e-6, bm.scale), 0., 256.));
    const QImage mask
        = colourRegion(bm.image(), seed, params.tolerance, gap, options, pixels * params.toStage);
    if (mask.isNull() || (!options.outside && !mask.constScanLine(seed.y())[seed.x()])) {
        r.error = tr("Nothing to fill here.");
        return r;
    }
    const int w = mask.width(), h = mask.height();
    if (transparentSeed && !options.outside && !options.similar) {
        // A transparent region that reaches the border is not enclosed.
        bool leaks = false;
        for (int x = 0; x < w && !leaks; ++x)
            leaks = mask.constScanLine(0)[x] || mask.constScanLine(h - 1)[x];
        for (int y = 0; y < h && !leaks; ++y)
            leaks = mask.constScanLine(y)[0] || mask.constScanLine(y)[w - 1];
        if (leaks) {
            r.error = tr("This area is not closed. Close the gap or raise the tolerance.");
            return r;
        }
    }
    auto selected = [&](int x, int y) {
        return mask.constScanLine(y)[x] != 0;
    };

    if (params.mode == PaintMode::Unpaint) {
        for (int y = 0; y < h; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(bm.edit().scanLine(y));
            for (int x = 0; x < w; ++x)
                if (selected(x, y))
                    line[x] = 0;
        }
        ++r.removed;
        return r;
    }
    const QColor c = palettes.colorOf(params.color);
    const QRgb premul = qPremultiply(c.rgba());
    if (transparentSeed) {
        // The region, the narrow gaps it skipped, and one pixel beyond (plus
        // the area scaling) so it tucks under the lines.
        QImage region = mask;
        if (params.narrowPx > 0)
            region = fillops::narrowFillMask(bm.image(), region, params.narrowPx);
        QImage grown = region;
        for (int y = 0; y < h; ++y) {
            const uchar *m = region.constScanLine(y);
            uchar *g = grown.scanLine(y);
            const QRgb *line = reinterpret_cast<const QRgb *>(bm.image().constScanLine(y));
            for (int x = 0; x < w; ++x) {
                if (options.darkest || m[x] || qAlpha(line[x]) >= 255)
                    continue;
                const bool near = (x > 0 && m[x - 1]) || (x + 1 < w && m[x + 1])
                    || (y > 0 && region.constScanLine(y - 1)[x])
                    || (y + 1 < h && region.constScanLine(y + 1)[x]);
                if (near)
                    g[x] = 255;
            }
        }
        if (params.bitmapAreaScale != 0)
            grown = fillops::scaleMask(grown, params.bitmapAreaScale);
        for (int y = 0; y < h; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(bm.edit().scanLine(y));
            const uchar *g = grown.constScanLine(y);
            for (int x = 0; x < w; ++x) {
                if (!g[x])
                    continue;
                // Colour goes under whatever is already there.
                const int a = qAlpha(line[x]);
                const QRgb under = premul;
                const int ia = 255 - a;
                line[x] = qRgba(qRed(line[x]) + qRed(under) * ia / 255,
                    qGreen(line[x]) + qGreen(under) * ia / 255,
                    qBlue(line[x]) + qBlue(under) * ia / 255, a + qAlpha(under) * ia / 255);
            }
        }
        ++r.created;
    } else {
        // Recolour but keep each pixel's own alpha so soft edges survive.
        for (int y = 0; y < h; ++y) {
            QRgb *line = reinterpret_cast<QRgb *>(bm.edit().scanLine(y));
            for (int x = 0; x < w; ++x) {
                if (!selected(x, y))
                    continue;
                const double a = qAlpha(line[x]) / 255.0 * c.alphaF();
                line[x] = qPremultiply(
                    qRgba(c.red(), c.green(), c.blue(), int(std::lround(a * 255.0))));
            }
        }
        ++r.recoloured;
    }
    return r;
}

void paintPathIntoBitmap(ArtContent &art, const QPainterPath &path, const QColor &color, bool erase)
{
    BitmapCanvas &bm = art.bitmap;
    bm.ensureCovers(path.boundingRect().adjusted(-2, -2, 2, 2));
    if (bm.isNull())
        return;
    QPainter p(&bm.edit());
    p.setRenderHint(QPainter::Antialiasing, true);
    if (erase)
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    p.scale(1.0 / bm.scale, 1.0 / bm.scale);
    p.translate(-bm.origin);
    p.fillPath(path, color);
}

void strokePathIntoBitmap(
    ArtContent &art, const QPainterPath &path, const QPen &pen, const QColor &color, bool behind, bool erase)
{
    BitmapCanvas &bm = art.bitmap;
    const double w = std::max(1.0, pen.widthF());
    bm.ensureCovers(path.boundingRect().adjusted(-w - 2, -w - 2, w + 2, w + 2));
    if (bm.isNull())
        return;
    QPainter p(&bm.edit());
    p.setRenderHint(QPainter::Antialiasing, true);
    if (erase)
        p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    else if (behind)
        p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    p.scale(1.0 / bm.scale, 1.0 / bm.scale);
    p.translate(-bm.origin);
    QPen pn = pen;
    pn.setColor(color);
    p.setPen(pn);
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
}

} // namespace wp::paintops
