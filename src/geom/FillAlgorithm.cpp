#include "geom/FillAlgorithm.h"

#include "geom/StrokeGeometry.h"

#include <QCoreApplication>
#include <QHash>
#include <QPainter>

#include <cmath>
#include <vector>

namespace wp::geom {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::geom", s);
    }

    // Scanline flood fill over an 8-bit image: fills 0-valued pixels with 2,
    // returns false if the fill touches the image border (region not closed).
    bool scanlineFill(QImage &img, int sx, int sy)
    {
        const int w = img.width(), h = img.height();
        if (sx < 0 || sy < 0 || sx >= w || sy >= h || img.constScanLine(sy)[sx] != 0)
            return false;
        bool touchesBorder = false;
        std::vector<QPoint> stack;
        stack.emplace_back(sx, sy);
        while (!stack.empty()) {
            QPoint p = stack.back();
            stack.pop_back();
            int y = p.y();
            uchar *line = img.scanLine(y);
            int x1 = p.x();
            if (line[x1] != 0)
                continue;
            while (x1 > 0 && line[x1 - 1] == 0)
                --x1;
            int x2 = p.x();
            while (x2 + 1 < w && line[x2 + 1] == 0)
                ++x2;
            if (x1 == 0 || x2 == w - 1 || y == 0 || y == h - 1)
                touchesBorder = true;
            for (int x = x1; x <= x2; ++x)
                line[x] = 2;
            for (int ny : { y - 1, y + 1 }) {
                if (ny < 0 || ny >= h)
                    continue;
                const uchar *nl = img.constScanLine(ny);
                bool inRun = false;
                for (int x = x1; x <= x2; ++x) {
                    if (nl[x] == 0) {
                        if (!inRun) {
                            stack.emplace_back(x, ny);
                            inRun = true;
                        }
                    } else {
                        inRun = false;
                    }
                }
            }
        }
        return !touchesBorder;
    }

    double perpDistance(const QPointF &p, const QPointF &a, const QPointF &b)
    {
        return distanceToSegment(p, a, b);
    }

    void rdpPoly(const QPolygonF &pts, int first, int last, double tol, std::vector<bool> &keep)
    {
        if (last <= first + 1)
            return;
        double maxD = -1;
        int idx = first;
        for (int i = first + 1; i < last; ++i) {
            const double d = perpDistance(pts[i], pts[first], pts[last]);
            if (d > maxD) {
                maxD = d;
                idx = i;
            }
        }
        if (maxD > tol) {
            keep[size_t(idx)] = true;
            rdpPoly(pts, first, idx, tol, keep);
            rdpPoly(pts, idx, last, tol, keep);
        }
    }

    QPolygonF simplifyClosed(const QPolygonF &poly, double tol)
    {
        if (poly.size() < 8 || tol <= 0)
            return poly;
        // Split the ring at the point farthest from the first one.
        int far = 0;
        double best = -1;
        for (int i = 1; i < poly.size(); ++i) {
            const double d = QLineF(poly[0], poly[i]).length();
            if (d > best) {
                best = d;
                far = i;
            }
        }
        QPolygonF ring = poly;
        ring << poly[0];
        std::vector<bool> keep(size_t(ring.size()), false);
        keep[0] = keep[size_t(far)] = keep[size_t(ring.size() - 1)] = true;
        rdpPoly(ring, 0, far, tol, keep);
        rdpPoly(ring, far, ring.size() - 1, tol, keep);
        QPolygonF out;
        for (int i = 0; i + 1 < ring.size(); ++i)
            if (keep[size_t(i)])
                out << ring[i];
        return out;
    }

} // namespace

QVector<QPolygonF> traceMask(const QImage &src, double simplifyTolerance)
{
    // Work on a copy padded by one empty pixel so every contour closes.
    const int w = src.width() + 2, h = src.height() + 2;
    std::vector<uchar> v(size_t(w) * size_t(h), 0);
    for (int y = 0; y < src.height(); ++y) {
        const uchar *line = src.constScanLine(y);
        const bool gray
            = src.format() == QImage::Format_Grayscale8 || src.format() == QImage::Format_Alpha8;
        for (int x = 0; x < src.width(); ++x) {
            const bool on
                = gray ? line[x] != 0 : qAlpha(reinterpret_cast<const QRgb *>(line)[x]) > 0;
            v[size_t(y + 1) * size_t(w) + size_t(x + 1)] = on ? 1 : 0;
        }
    }
    auto at = [&](int x, int y) -> int { return v[size_t(y) * size_t(w) + size_t(x)]; };

    // Edge midpoints are keyed on doubled coordinates so they are integers.
    auto key = [](int X, int Y) -> qint64 { return (qint64(X) << 32) | quint32(Y); };
    struct Seg {
        qint64 a, b;
    };
    std::vector<Seg> segs;
    QHash<qint64, QPointF> pos;
    auto mid = [&](int X, int Y) {
        const qint64 k = key(X, Y);
        if (!pos.contains(k))
            pos.insert(k, QPointF(X / 2.0 - 1.0, Y / 2.0 - 1.0)); // back to src pixel coords
        return k;
    };

    for (int y = 0; y + 1 < h; ++y) {
        for (int x = 0; x + 1 < w; ++x) {
            const int tl = at(x, y), tr = at(x + 1, y), br = at(x + 1, y + 1), bl = at(x, y + 1);
            const int c = tl | (tr << 1) | (br << 2) | (bl << 3);
            if (c == 0 || c == 15)
                continue;
            // Midpoints in doubled coordinates of pixel centres (pixel x at 2x+1).
            const int X = 2 * x + 1, Y = 2 * y + 1;
            const qint64 top = mid(X + 1, Y), right = mid(X + 2, Y + 1);
            const qint64 bottom = mid(X + 1, Y + 2), left = mid(X, Y + 1);
            switch (c) {
            case 1:
            case 14:
                segs.push_back({ left, top });
                break;
            case 2:
            case 13:
                segs.push_back({ top, right });
                break;
            case 3:
            case 12:
                segs.push_back({ left, right });
                break;
            case 4:
            case 11:
                segs.push_back({ right, bottom });
                break;
            case 6:
            case 9:
                segs.push_back({ top, bottom });
                break;
            case 7:
            case 8:
                segs.push_back({ left, bottom });
                break;
            case 5: // tl + br: treat as separate (no diagonal connection)
                segs.push_back({ left, top });
                segs.push_back({ right, bottom });
                break;
            case 10: // tr + bl
                segs.push_back({ top, right });
                segs.push_back({ left, bottom });
                break;
            default:
                break;
            }
        }
    }

    // Link segments into closed rings.
    QHash<qint64, QVector<int>> adj;
    for (int i = 0; i < int(segs.size()); ++i) {
        adj[segs[size_t(i)].a].push_back(i);
        adj[segs[size_t(i)].b].push_back(i);
    }
    std::vector<bool> used(segs.size(), false);
    QVector<QPolygonF> rings;
    for (int s = 0; s < int(segs.size()); ++s) {
        if (used[size_t(s)])
            continue;
        QPolygonF ring;
        used[size_t(s)] = true;
        const qint64 start = segs[size_t(s)].a;
        qint64 cur = segs[size_t(s)].b;
        ring << pos.value(start);
        int guard = 0;
        while (cur != start && guard++ < int(segs.size()) + 4) {
            ring << pos.value(cur);
            int nextSeg = -1;
            for (int cand : adj.value(cur)) {
                if (!used[size_t(cand)]) {
                    nextSeg = cand;
                    break;
                }
            }
            if (nextSeg < 0)
                break;
            used[size_t(nextSeg)] = true;
            cur = segs[size_t(nextSeg)].a == cur ? segs[size_t(nextSeg)].b
                                                 : segs[size_t(nextSeg)].a;
        }
        if (ring.size() >= 3)
            rings.push_back(simplifyClosed(ring, simplifyTolerance));
    }
    return rings;
}

FillResult computeFillRegion(const QVector<QPainterPath> &boundaries,
    const QVector<QPolygonF> &thinBoundaries, const QPointF &seed, double gapClose,
    int maxResolution)
{
    FillResult result;
    QRectF bounds;
    for (const QPainterPath &p : boundaries)
        bounds = bounds.united(p.boundingRect());
    for (const QPolygonF &p : thinBoundaries)
        bounds = bounds.united(p.boundingRect());
    if (bounds.isEmpty() || !bounds.contains(seed)) {
        result.error = tr("Click inside a closed area.");
        return result;
    }
    // Leave a margin so outside regions touch the border and are rejected.
    const double margin = std::max(4.0, gapClose * 2 + 2);
    bounds.adjust(-margin, -margin, margin, margin);

    const double maxDim = std::max(bounds.width(), bounds.height());
    const double scale = std::clamp(double(maxResolution) / maxDim, 1e-6, 4.0);
    const int w = std::max(8, int(std::ceil(bounds.width() * scale)));
    const int h = std::max(8, int(std::ceil(bounds.height() * scale)));

    QImage img(w, h, QImage::Format_Grayscale8);
    if (img.isNull()) {
        result.error = tr("The area is too large to fill.");
        return result;
    }
    img.fill(0);
    QTransform toImg;
    toImg.scale(scale, scale);
    toImg.translate(-bounds.left(), -bounds.top());
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setTransform(toImg);
        const QColor ink(255, 255, 255);
        const double gapPx = std::max(0.0, gapClose);
        QPen gapPen(ink, std::max(1.0 / scale, gapPx), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        for (const QPainterPath &path : boundaries) {
            p.fillPath(path, ink);
            if (gapPx > 0)
                p.strokePath(path, gapPen);
        }
        QPen thinPen(ink, std::max(1.5 / scale, gapPx), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(thinPen);
        for (const QPolygonF &poly : thinBoundaries)
            p.drawPolyline(poly);
    }

    const QPointF s = toImg.map(seed);
    const int sx = std::clamp(int(s.x()), 0, w - 1), sy = std::clamp(int(s.y()), 0, h - 1);
    if (img.constScanLine(sy)[sx] != 0) {
        result.error = tr("Click inside an area, not on a line.");
        return result;
    }
    if (!scanlineFill(img, sx, sy)) {
        result.error = tr("This area is not closed. Close the gap or raise Close Gap.");
        return result;
    }

    // Mask of filled pixels, grown so the fill tucks under the surrounding lines.
    QImage mask(w, h, QImage::Format_Grayscale8);
    mask.fill(0);
    for (int y = 0; y < h; ++y) {
        const uchar *src = img.constScanLine(y);
        uchar *dst = mask.scanLine(y);
        for (int x = 0; x < w; ++x)
            dst[x] = src[x] == 2 ? 255 : 0;
    }
    const int grow = std::max(1, int(std::ceil((gapClose * 0.5 + 1.0) * scale)));
    QImage grown(w, h, QImage::Format_Grayscale8);
    grown.fill(0);
    {
        // Dilate by drawing the traced outline with a thick pen.
        const QVector<QPolygonF> rings = traceMask(mask, 0.5);
        QPainterPath inner;
        inner.setFillRule(Qt::OddEvenFill);
        for (const QPolygonF &r : rings) {
            inner.addPolygon(r);
            inner.closeSubpath();
        }
        QPainter p(&grown);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.fillPath(inner, Qt::white);
        // Only grow into line pixels (value 255 in img), never across empty space.
        p.setPen(QPen(Qt::white, grow * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(inner);
    }
    for (int y = 0; y < h; ++y) {
        uchar *g = grown.scanLine(y);
        const uchar *src = img.constScanLine(y);
        for (int x = 0; x < w; ++x)
            if (g[x] && src[x] == 0)
                g[x] = 0; // Don't spill into unfilled, empty regions
    }

    const QVector<QPolygonF> rings = traceMask(grown, 0.6);
    if (rings.isEmpty()) {
        result.error = tr("Nothing to fill here.");
        return result;
    }
    const QTransform toLocal = toImg.inverted();
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    for (const QPolygonF &r : rings) {
        path.addPolygon(toLocal.map(r));
        path.closeSubpath();
    }
    result.path = path;
    result.ok = true;
    return result;
}

FillResult computeFillRegion(
    const QVector<const ArtContent *> &arts, const QPointF &seed, double gapClose)
{
    QVector<QPainterPath> shapes;
    QVector<QPolygonF> thin;
    for (const ArtContent *a : arts) {
        if (!a)
            continue;
        for (const VectorStroke &s : a->strokes) {
            if (s.type == StrokeType::Invisible) {
                QPolygonF poly;
                for (const StrokePoint &p : s.points)
                    poly << p.pos;
                if (s.closed && !poly.isEmpty())
                    poly << poly.first();
                thin.push_back(poly);
            } else {
                shapes.push_back(strokeOutline(s));
            }
        }
    }
    return computeFillRegion(shapes, thin, seed, gapClose);
}

QImage floodFillMask(const QImage &image, const QPoint &seed, int tolerance)
{
    QImage mask(image.size(), QImage::Format_Grayscale8);
    mask.fill(0);
    if (!image.rect().contains(seed))
        return mask;
    const QImage src = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QRgb target = src.pixel(seed);
    auto similar = [&](QRgb c) {
        const int d = std::abs(qRed(c) - qRed(target)) + std::abs(qGreen(c) - qGreen(target))
            + std::abs(qBlue(c) - qBlue(target)) + std::abs(qAlpha(c) - qAlpha(target));
        return d <= tolerance * 4;
    };
    const int w = src.width(), h = src.height();
    std::vector<QPoint> stack { seed };
    while (!stack.empty()) {
        const QPoint p = stack.back();
        stack.pop_back();
        const int y = p.y();
        const QRgb *line = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        uchar *m = mask.scanLine(y);
        if (m[p.x()] || !similar(line[p.x()]))
            continue;
        int x1 = p.x(), x2 = p.x();
        while (x1 > 0 && !m[x1 - 1] && similar(line[x1 - 1]))
            --x1;
        while (x2 + 1 < w && !m[x2 + 1] && similar(line[x2 + 1]))
            ++x2;
        for (int x = x1; x <= x2; ++x)
            m[x] = 255;
        for (int ny : { y - 1, y + 1 }) {
            if (ny < 0 || ny >= h)
                continue;
            const QRgb *nl = reinterpret_cast<const QRgb *>(src.constScanLine(ny));
            const uchar *nm = mask.constScanLine(ny);
            bool inRun = false;
            for (int x = x1; x <= x2; ++x) {
                const bool ok = !nm[x] && similar(nl[x]);
                if (ok && !inRun) {
                    stack.emplace_back(x, ny);
                    inRun = true;
                } else if (!ok) {
                    inRun = false;
                }
            }
        }
    }
    return mask;
}

} // namespace wp::geom
