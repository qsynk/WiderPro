#include "geom/MeshWarp.h"
#include "widerpro_rs.h"

#include <QtConcurrent/QtConcurrentMap>

#include <QLineF>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wp::geom {

namespace {

constexpr qint64 kMaxPixels = 100'000'000;
constexpr int kMaxSide = 16384;

double cross(const QPointF &a, const QPointF &b)
{
    return a.x() * b.y() - a.y() * b.x();
}

// Inverse of the bilinear patch a(0,0) b(1,0) c(1,1) d(0,1): finds (u, v) in
// [-eps, 1 + eps] with patch(u, v) = p.
bool inverseBilinear(const QPointF &p, const QPointF &a, const QPointF &b, const QPointF &c,
    const QPointF &d, double &uOut, double &vOut)
{
    const QPointF e = b - a, f = d - a, g = a - b + c - d, h = p - a;
    const double k2 = cross(g, f);
    const double k1 = cross(e, f) + cross(h, g);
    const double k0 = cross(h, e);
    constexpr double eps = 1e-4;
    auto solveU = [&](double v, double &u) {
        const double dx = e.x() + g.x() * v, dy = e.y() + g.y() * v;
        if (std::abs(dx) >= std::abs(dy)) {
            if (std::abs(dx) < 1e-12)
                return false;
            u = (h.x() - f.x() * v) / dx;
        } else {
            u = (h.y() - f.y() * v) / dy;
        }
        return true;
    };
    auto inside = [&](double u, double v) {
        return u >= -eps && u <= 1 + eps && v >= -eps && v <= 1 + eps;
    };
    double vs[2];
    int n = 0;
    if (std::abs(k2) < 1e-9) {
        if (std::abs(k1) < 1e-12)
            return false;
        vs[n++] = -k0 / k1;
    } else {
        const double w = k1 * k1 - 4 * k0 * k2;
        if (w < 0)
            return false;
        const double sw = std::sqrt(w);
        vs[n++] = (-k1 - sw) / (2 * k2);
        vs[n++] = (-k1 + sw) / (2 * k2);
    }
    for (int i = 0; i < n; ++i) {
        double u = 0;
        if (solveU(vs[i], u) && inside(u, vs[i])) {
            uOut = std::clamp(u, 0.0, 1.0);
            vOut = std::clamp(vs[i], 0.0, 1.0);
            return true;
        }
    }
    return false;
}

struct Px {
    float a = 0, r = 0, g = 0, b = 0;
};

inline Px load(const QImage &img, int x, int y)
{
    Px p;
    if (x < 0 || y < 0 || x >= img.width() || y >= img.height())
        return p;
    const QRgb c = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
    p.a = float(qAlpha(c));
    p.r = float(qRed(c));
    p.g = float(qGreen(c));
    p.b = float(qBlue(c));
    return p;
}

inline Px sampleBilinear(const QImage &img, double fx, double fy)
{
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    const float tx = float(fx - x0), ty = float(fy - y0);
    const Px p00 = load(img, x0, y0), p10 = load(img, x0 + 1, y0), p01 = load(img, x0, y0 + 1),
             p11 = load(img, x0 + 1, y0 + 1);
    auto mix = [&](float Px::*m) {
        return (p00.*m * (1 - tx) + p10.*m * tx) * (1 - ty) + (p01.*m * (1 - tx) + p11.*m * tx) * ty;
    };
    return { mix(&Px::a), mix(&Px::r), mix(&Px::g), mix(&Px::b) };
}

inline void catmull(double t, float w[4])
{
    const float t2 = float(t * t), t3 = t2 * float(t), tf = float(t);
    w[0] = -0.5f * t3 + t2 - 0.5f * tf;
    w[1] = 1.5f * t3 - 2.5f * t2 + 1.0f;
    w[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * tf;
    w[3] = 0.5f * t3 - 0.5f * t2;
}

inline Px sampleBicubic(const QImage &img, double fx, double fy)
{
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    float wx[4], wy[4];
    catmull(fx - x0, wx);
    catmull(fy - y0, wy);
    Px out;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const Px p = load(img, x0 - 1 + i, y0 - 1 + j);
            const float w = wx[i] * wy[j];
            out.a += p.a * w;
            out.r += p.r * w;
            out.g += p.g * w;
            out.b += p.b * w;
        }
    out.a = std::clamp(out.a, 0.0f, 255.0f);
    out.r = std::clamp(out.r, 0.0f, out.a); // Premultiplied: colour never exceeds alpha
    out.g = std::clamp(out.g, 0.0f, out.a);
    out.b = std::clamp(out.b, 0.0f, out.a);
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
    return maxX < 0 ? QRect() : QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
}

bool warpTriangles(BitmapCanvas &b, const MeshGrid &g, const QRectF &clip)
{
    if (b.isNull())
        return true;
    if (!(b.scale > 0.))
        return false;
    QRectF target = g.warpedBounds();
    if (!clip.isEmpty())
        target = target.intersected(clip.adjusted(-2, -2, 2, 2));
    if (target.isEmpty()) {
        b.setImage({ });
        return true;
    }
    QRectF pixels(b.toPixel(target.topLeft()), b.toPixel(target.bottomRight()));
    if (!(std::abs(pixels.x()) < 1.e8 && std::abs(pixels.y()) < 1.e8 && pixels.width() < 32768
            && pixels.height() < 32768))
        return false;
    const QRect rect = pixels.toAlignedRect();
    if (qint64(rect.width()) * rect.height() > 64000000)
        return false;
    const bool deep = b.image().depth() == 64;
    const auto format
        = deep ? QImage::Format_RGBA64_Premultiplied : QImage::Format_ARGB32_Premultiplied;
    auto input = b.image().convertToFormat(format);
    if (input.bytesPerLine() != input.width() * (deep ? 8 : 4))
        input = input.copy();
    QImage output(rect.size(), format);
    if (input.isNull() || output.isNull())
        return false;
    auto point = [](QPointF p) { return WpRigPoint { p.x(), p.y() }; };
    QVector<WpRigPoint> nodes;
    nodes.reserve(g.points.size());
    for (auto v : g.points)
        nodes << point(b.toPixel(v));
    WpRigGrid grid { point(b.toPixel(g.rect.topLeft())), g.rect.width() / g.cols / b.scale,
        g.rect.height() / g.rows / b.scale, g.cols + 1, g.rows + 1 };
    if (!wp_rig_warp(input.constBits(), { input.width(), input.height(), 0, 0 }, output.bits(),
            { rect.width(), rect.height(), rect.x(), rect.y() }, deep ? 64 : 32, grid,
            nodes.constData()))
        return false;
    b.origin = b.toLocal(rect.topLeft());
    b.setImage(std::move(output));
    return !b.isNull();
}

} // namespace

MeshGrid MeshGrid::regular(const QRectF &rect, int cols, int rows)
{
    MeshGrid g;
    g.rect = rect;
    g.cols = std::clamp(cols, 1, 32);
    g.rows = std::clamp(rows, 1, 32);
    g.points.resize((g.cols + 1) * (g.rows + 1));
    for (int r = 0; r <= g.rows; ++r)
        for (int c = 0; c <= g.cols; ++c)
            g.at(c, r) = g.original(c, r);
    return g;
}

bool MeshGrid::isValid() const
{
    return cols >= 1 && rows >= 1 && rect.width() > 0 && rect.height() > 0
        && points.size() == (cols + 1) * (rows + 1);
}

QPointF MeshGrid::original(int c, int r) const
{
    return QPointF(rect.left() + rect.width() * c / cols, rect.top() + rect.height() * r / rows);
}

bool MeshGrid::isIdentity() const
{
    for (int r = 0; r <= rows; ++r)
        for (int c = 0; c <= cols; ++c)
            if (QLineF(at(c, r), original(c, r)).length() > 1e-9)
                return false;
    return true;
}

QPointF MeshGrid::map(const QPointF &p) const
{
    if (!isValid() || !rect.contains(p))
        return p;
    const double fx = (p.x() - rect.left()) / rect.width() * cols;
    const double fy = (p.y() - rect.top()) / rect.height() * rows;
    const int c = std::min(cols - 1, int(fx)), r = std::min(rows - 1, int(fy));
    const double u = fx - c, v = fy - r;
    const QPointF &a = at(c, r), &b = at(c + 1, r), &d = at(c, r + 1), &e = at(c + 1, r + 1);
    if (triangles)
        return u >= v ? a * (1 - u) + b * (u - v) + e * v
                      : a * (1 - v) + d * (v - u) + e * u;
    return (a * (1 - u) + b * u) * (1 - v) + (d * (1 - u) + e * u) * v;
}

QRectF MeshGrid::warpedBounds() const
{
    if (points.isEmpty())
        return {};
    double x0 = points[0].x(), x1 = x0, y0 = points[0].y(), y1 = y0;
    for (const QPointF &p : points) {
        x0 = std::min(x0, p.x());
        x1 = std::max(x1, p.x());
        y0 = std::min(y0, p.y());
        y1 = std::max(y1, p.y());
    }
    return QRectF(QPointF(x0, y0), QPointF(x1, y1));
}

bool warpBitmap(const BitmapCanvas &src, const MeshGrid &grid, Sampling sampling, BitmapCanvas &out,
    const std::function<double(const QPointF &)> &coverage, const QRectF &clip)
{
    out = src;
    if (src.isNull() || !grid.isValid())
        return true;
    if (grid.triangles)
        return !coverage && sampling == Sampling::Bilinear && warpTriangles(out, grid, clip);
    const double s = src.scale;
    const QImage srcImg = src.image().format() == QImage::Format_ARGB32_Premultiplied
        ? src.image()
        : src.image().convertToFormat(QImage::Format_ARGB32_Premultiplied);

    // Result canvas: the source bounds plus the warped mesh, on the same pixel grid.
    const QRectF srcBounds = src.bounds();
    const QRectF dest = grid.warpedBounds().adjusted(-2 * s, -2 * s, 2 * s, 2 * s);
    const QRectF all = srcBounds.united(dest);
    const int padL = std::max(0, int(std::ceil((src.origin.x() - all.left()) / s)));
    const int padT = std::max(0, int(std::ceil((src.origin.y() - all.top()) / s)));
    const qint64 w = qint64(std::ceil(all.right() / s - (src.origin.x() - padL * s) / s)) + 1;
    const qint64 h = qint64(std::ceil(all.bottom() / s - (src.origin.y() - padT * s) / s)) + 1;
    const qint64 W = std::max<qint64>(w, srcImg.width() + padL);
    const qint64 H = std::max<qint64>(h, srcImg.height() + padT);
    if (W > kMaxSide || H > kMaxSide || W * H > kMaxPixels) {
        out = {};
        return false;
    }
    const QPointF newOrigin(src.origin.x() - padL * s, src.origin.y() - padT * s);

    QImage res(int(W), int(H), QImage::Format_ARGB32_Premultiplied);
    res.fill(Qt::transparent);
    auto pixelCentre = [&](int x, int y) { return QPointF(newOrigin.x() + (x + 0.5) * s, newOrigin.y() + (y + 0.5) * s); };

    // What stays: the source outside the lifted area (and the uncovered part inside).
    QImage lifted(srcImg.size(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < srcImg.height(); ++y) {
        const QRgb *sp = reinterpret_cast<const QRgb *>(srcImg.constScanLine(y));
        QRgb *lp = reinterpret_cast<QRgb *>(lifted.scanLine(y));
        QRgb *rp = reinterpret_cast<QRgb *>(res.scanLine(y + padT)) + padL;
        for (int x = 0; x < srcImg.width(); ++x) {
            const QPointF c(src.origin.x() + (x + 0.5) * s, src.origin.y() + (y + 0.5) * s);
            double cov = 0;
            if (grid.rect.contains(c))
                cov = coverage ? std::clamp(coverage(c), 0.0, 1.0) : 1.0;
            const QRgb p = sp[x];
            if (cov <= 0) {
                lp[x] = 0;
                rp[x] = p;
            } else if (cov >= 1) {
                lp[x] = p;
                rp[x] = 0;
            } else {
                auto scale = [&](double k) {
                    return qRgba(int(qRed(p) * k + 0.5), int(qGreen(p) * k + 0.5),
                        int(qBlue(p) * k + 0.5), int(qAlpha(p) * k + 0.5));
                };
                lp[x] = scale(cov);
                rp[x] = scale(1 - cov);
            }
        }
    }

    // Cells, drawn per band of destination rows in parallel (a band owns its pixels).
    struct Cell {
        QPointF q[4]; // a b c d in local coordinates
        int c, r;
        QRect pixels; // Destination pixel bounds
    };
    QVector<Cell> cells;
    for (int r = 0; r < grid.rows; ++r)
        for (int c = 0; c < grid.cols; ++c) {
            Cell cell;
            cell.c = c;
            cell.r = r;
            cell.q[0] = grid.at(c, r);
            cell.q[1] = grid.at(c + 1, r);
            cell.q[2] = grid.at(c + 1, r + 1);
            cell.q[3] = grid.at(c, r + 1);
            double x0 = cell.q[0].x(), x1 = x0, y0 = cell.q[0].y(), y1 = y0;
            for (const QPointF &p : cell.q) {
                x0 = std::min(x0, p.x());
                x1 = std::max(x1, p.x());
                y0 = std::min(y0, p.y());
                y1 = std::max(y1, p.y());
            }
            const int px0 = std::max(0, int(std::floor((x0 - newOrigin.x()) / s)) - 1);
            const int px1 = std::min(int(W) - 1, int(std::ceil((x1 - newOrigin.x()) / s)) + 1);
            const int py0 = std::max(0, int(std::floor((y0 - newOrigin.y()) / s)) - 1);
            const int py1 = std::min(int(H) - 1, int(std::ceil((y1 - newOrigin.y()) / s)) + 1);
            if (px0 > px1 || py0 > py1)
                continue;
            cell.pixels = QRect(QPoint(px0, py0), QPoint(px1, py1));
            cells.push_back(cell);
        }

    const double cellW = grid.rect.width() / grid.cols, cellH = grid.rect.height() / grid.rows;
    const int bandH = 32;
    QVector<int> bands;
    for (int y = 0; y < int(H); y += bandH)
        bands.push_back(y);
    QVector<uchar> written(int(W) * int(H), 0);
    auto drawBand = [&](int &bandTop) {
        const int bandBottom = std::min(int(H), bandTop + bandH);
        for (const Cell &cell : std::as_const(cells)) {
            const int y0 = std::max(bandTop, cell.pixels.top());
            const int y1 = std::min(bandBottom - 1, cell.pixels.bottom());
            for (int y = y0; y <= y1; ++y) {
                QRgb *row = reinterpret_cast<QRgb *>(res.scanLine(y));
                uchar *wr = written.data() + qsizetype(y) * int(W);
                for (int x = cell.pixels.left(); x <= cell.pixels.right(); ++x) {
                    if (wr[x])
                        continue;
                    double u, v;
                    if (!inverseBilinear(pixelCentre(x, y), cell.q[0], cell.q[1], cell.q[2],
                            cell.q[3], u, v))
                        continue;
                    wr[x] = 1;
                    const double lx = grid.rect.left() + (cell.c + u) * cellW;
                    const double ly = grid.rect.top() + (cell.r + v) * cellH;
                    const double fx = (lx - src.origin.x()) / s - 0.5;
                    const double fy = (ly - src.origin.y()) / s - 0.5;
                    const Px p = sampling == Sampling::Bicubic ? sampleBicubic(lifted, fx, fy)
                                                               : sampleBilinear(lifted, fx, fy);
                    if (p.a <= 0)
                        continue;
                    const QRgb d = row[x];
                    const float inv = 1.0f - p.a / 255.0f;
                    row[x] = qRgba(int(std::min(255.0f, p.r + qRed(d) * inv + 0.5f)),
                        int(std::min(255.0f, p.g + qGreen(d) * inv + 0.5f)),
                        int(std::min(255.0f, p.b + qBlue(d) * inv + 0.5f)),
                        int(std::min(255.0f, p.a + qAlpha(d) * inv + 0.5f)));
                }
            }
        }
    };
    QtConcurrent::blockingMap(bands, drawBand);

    const QRect content = contentRect(res);
    if (content.isEmpty()) {
        out = {};
        out.scale = src.scale;
        out.origin = src.origin;
        return true;
    }
    out.setImage(res.copy(content));
    out.origin = QPointF(newOrigin.x() + content.x() * s, newOrigin.y() + content.y() * s);
    out.scale = s;
    return true;
}

namespace {

QPainterPath warpPath(const QPainterPath &path, const MeshGrid &grid, double maxSeg)
{
    QPainterPath out;
    out.setFillRule(path.fillRule());
    const QList<QPolygonF> polys = path.toSubpathPolygons();
    for (const QPolygonF &poly : polys) {
        if (poly.size() < 2)
            continue;
        bool first = true;
        QPointF prev;
        for (const QPointF &p : poly) {
            if (first) {
                out.moveTo(grid.map(p));
                first = false;
            } else {
                const double len = QLineF(prev, p).length();
                const int n = std::clamp(int(std::ceil(len / maxSeg)), 1, 256);
                for (int i = 1; i <= n; ++i)
                    out.lineTo(grid.map(prev + (p - prev) * (double(i) / n)));
            }
            prev = p;
        }
        if (poly.isClosed() || poly.first() == poly.last())
            out.closeSubpath();
    }
    return out;
}

} // namespace

void warpVector(ArtContent &art, const MeshGrid &grid)
{
    if (!grid.isValid())
        return;
    const double maxSeg = std::max(1.0, std::min(grid.rect.width() / grid.cols, grid.rect.height() / grid.rows) / 2);
    for (VectorStroke &s : art.strokes)
        for (StrokePoint &p : s.points)
            p.pos = grid.map(p.pos);
    for (FillRegion &f : art.fills) {
        f.path = warpPath(f.path, grid, maxSeg);
        f.textSource = {};
    }
}

} // namespace wp::geom
