#include "core/Selection.h"

#include "core/Drawing.h"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace wp {

namespace {

QImage blankAlpha(int w, int h)
{
    QImage img(w, h, QImage::Format_Alpha8);
    img.fill(0);
    return img;
}

// Tight rectangle of the non-zero pixels (empty when there are none).
QRect nonZeroRect(const QImage &a)
{
    int x0 = a.width(), y0 = a.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < a.height(); ++y) {
        const uchar *row = a.constScanLine(y);
        int first = -1, last = -1;
        for (int x = 0; x < a.width(); ++x) {
            if (row[x]) {
                if (first < 0)
                    first = x;
                last = x;
            }
        }
        if (first < 0)
            continue;
        x0 = std::min(x0, first);
        x1 = std::max(x1, last);
        y0 = std::min(y0, y);
        y1 = y;
    }
    if (x1 < 0)
        return {};
    return QRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

SelectionMask crop(const QImage &a, const QPointF &origin, double scale, bool outside = false)
{
    SelectionMask m;
    if (a.isNull())
        return m;
    if (outside) { // The zeros matter: the area beyond is selected
        m.alpha = a;
        m.origin = origin;
        m.scale = scale;
        m.outsideSelected = true;
        return m;
    }
    const QRect r = nonZeroRect(a);
    if (r.isEmpty())
        return m;
    m.alpha = (r == a.rect()) ? a : a.copy(r);
    m.origin = origin + QPointF(r.left(), r.top()) * scale;
    m.scale = scale;
    return m;
}

QImage padded(const QImage &a, int pad)
{
    QImage out = blankAlpha(a.width() + 2 * pad, a.height() + 2 * pad);
    for (int y = 0; y < a.height(); ++y)
        std::memcpy(out.scanLine(y + pad) + pad, a.constScanLine(y), size_t(a.width()));
    return out;
}

QImage cropped(const QImage &a, const QRect &r)
{
    QImage out = blankAlpha(r.width(), r.height());
    for (int y = 0; y < r.height(); ++y)
        std::memcpy(out.scanLine(y), a.constScanLine(y + r.top()) + r.left(), size_t(r.width()));
    return out;
}

// Sliding window maximum/minimum over [i - hw, i + hw], clipped to the row.
void rowExtreme(const uchar *in, uchar *out, int n, int hw, bool maxMode, std::vector<int> &dq)
{
    if (hw <= 0) {
        std::memcpy(out, in, size_t(n));
        return;
    }
    dq.resize(size_t(n) + 1);
    int head = 0, tail = 0, next = 0;
    for (int i = 0; i < n; ++i) {
        const int hi = std::min(n - 1, i + hw);
        while (next <= hi) {
            while (tail > head
                && (maxMode ? in[dq[size_t(tail - 1)]] <= in[next] : in[dq[size_t(tail - 1)]] >= in[next]))
                --tail;
            dq[size_t(tail++)] = next++;
        }
        while (dq[size_t(head)] < i - hw)
            ++head;
        out[i] = in[dq[size_t(head)]];
    }
}

// Squared distance to the nearest feature pixel (exact, Felzenszwalb).
void distance1d(const float *f, float *d, int n, std::vector<int> &v, std::vector<float> &z)
{
    v.resize(size_t(n));
    z.resize(size_t(n) + 1);
    int k = 0;
    v[0] = 0;
    z[0] = -1e30f;
    z[1] = 1e30f;
    for (int q = 1; q < n; ++q) {
        float s;
        while (true) {
            const int p = v[size_t(k)];
            s = ((f[q] + float(q) * q) - (f[p] + float(p) * p)) / (2.0f * float(q - p));
            if (s <= z[size_t(k)] && k > 0)
                --k;
            else
                break;
        }
        if (s <= z[size_t(k)]) { // k == 0 and the new parabola covers everything
            v[0] = q;
            z[0] = -1e30f;
            z[1] = 1e30f;
        } else {
            ++k;
            v[size_t(k)] = q;
            z[size_t(k)] = s;
            z[size_t(k) + 1] = 1e30f;
        }
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[size_t(k) + 1] < float(q))
            ++k;
        const float dq = float(q - v[size_t(k)]);
        d[q] = dq * dq + f[v[size_t(k)]];
    }
}

bool isBinary(const QImage &a)
{
    for (int y = 0; y < a.height(); ++y) {
        const uchar *row = a.constScanLine(y);
        for (int x = 0; x < a.width(); ++x)
            if (row[x] != 0 && row[x] != 255)
                return false;
    }
    return true;
}

// Disc morphology of a 0/255 image through the exact distance transform:
// O(pixels) however large the radius.
QImage morphBinary(const QImage &src, int r, bool dilate)
{
    const int w = src.width(), h = src.height();
    constexpr float kInf = 1e12f;
    std::vector<float> g(size_t(w) * h);
    for (int y = 0; y < h; ++y) {
        const uchar *s = src.constScanLine(y);
        for (int x = 0; x < w; ++x) {
            const bool feature = dilate ? s[x] != 0 : s[x] == 0;
            g[size_t(y) * w + x] = feature ? 0.0f : kInf;
        }
    }
    std::vector<int> v;
    std::vector<float> z;
    std::vector<float> col(size_t(h), 0.0f), colOut(size_t(h), 0.0f), rowOut(size_t(w), 0.0f);
    for (int x = 0; x < w; ++x) { // Columns
        for (int y = 0; y < h; ++y)
            col[size_t(y)] = g[size_t(y) * w + x];
        distance1d(col.data(), colOut.data(), h, v, z);
        for (int y = 0; y < h; ++y)
            g[size_t(y) * w + x] = colOut[size_t(y)];
    }
    QImage out = blankAlpha(w, h);
    const float lim = float(r) * float(r);
    for (int y = 0; y < h; ++y) { // Rows
        distance1d(&g[size_t(y) * w], rowOut.data(), w, v, z);
        uchar *o = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const bool near = rowOut[size_t(x)] <= lim + 0.5f;
            o[x] = dilate ? (near ? 255 : 0) : (near ? 0 : 255);
        }
    }
    return out;
}

// Square dilation / erosion: two sliding-window passes.
QImage morphSquare(const QImage &src, int r, bool dilate)
{
    const int w = src.width(), h = src.height();
    QImage hor = blankAlpha(w, h);
    std::vector<int> dq;
    for (int y = 0; y < h; ++y)
        rowExtreme(src.constScanLine(y), hor.scanLine(y), w, r, dilate, dq);
    QImage out = blankAlpha(w, h);
    std::vector<uchar> col(size_t(h), 0), colOut(size_t(h), 0);
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y)
            col[size_t(y)] = hor.constScanLine(y)[x];
        rowExtreme(col.data(), colOut.data(), h, r, dilate, dq);
        for (int y = 0; y < h; ++y)
            out.scanLine(y)[x] = colOut[size_t(y)];
    }
    return out;
}

// Disc dilation (max) or erosion (min) of radius r; pixels beyond the image
// are not considered, so callers pad with zeros.
QImage morph(const QImage &src, int r, bool dilate, bool square = false)
{
    if (square)
        return morphSquare(src, r, dilate);
    if (isBinary(src))
        return morphBinary(src, r, dilate);
    const int w = src.width(), h = src.height();
    QImage out = blankAlpha(w, h);
    if (!dilate)
        out.fill(255);
    std::vector<int> dq;
    QImage hor = blankAlpha(w, h);
    int doneHw = -1;
    // Group the rows dy by their half width so each horizontal pass runs once.
    std::vector<std::pair<int, int>> dys; // (hw, dy)
    for (int dy = -r; dy <= r; ++dy)
        dys.emplace_back(int(std::floor(std::sqrt(double(r) * r - double(dy) * dy) + 1e-9)), dy);
    std::sort(dys.begin(), dys.end());
    for (const auto &[hw, dy] : dys) {
        if (hw != doneHw) {
            for (int y = 0; y < h; ++y)
                rowExtreme(src.constScanLine(y), hor.scanLine(y), w, hw, dilate, dq);
            doneHw = hw;
        }
        for (int y = 0; y < h; ++y) {
            const int sy = y + dy;
            if (sy < 0 || sy >= h)
                continue;
            const uchar *s = hor.constScanLine(sy);
            uchar *o = out.scanLine(y);
            if (dilate) {
                for (int x = 0; x < w; ++x)
                    o[x] = std::max(o[x], s[x]);
            } else {
                for (int x = 0; x < w; ++x)
                    o[x] = std::min(o[x], s[x]);
            }
        }
    }
    return out;
}

// One zero-padded box blur of half width b along rows (horizontal) or
// columns, in place.
void boxBlur(std::vector<float> &data, int w, int h, int b, bool horizontal)
{
    const float inv = 1.0f / float(2 * b + 1);
    if (horizontal) {
        std::vector<float> line(size_t(w), 0.0f);
        for (int y = 0; y < h; ++y) {
            float *row = &data[size_t(y) * w];
            float acc = 0;
            for (int x = 0; x <= std::min(b, w - 1); ++x)
                acc += row[x];
            for (int x = 0; x < w; ++x) {
                line[size_t(x)] = acc * inv;
                if (x + b + 1 < w)
                    acc += row[x + b + 1];
                if (x - b >= 0)
                    acc -= row[x - b];
            }
            std::memcpy(row, line.data(), size_t(w) * sizeof(float));
        }
    } else {
        std::vector<float> acc(size_t(w), 0.0f), out(size_t(w) * size_t(h), 0.0f);
        for (int y = 0; y <= std::min(b, h - 1); ++y)
            for (int x = 0; x < w; ++x)
                acc[size_t(x)] += data[size_t(y) * w + x];
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x)
                out[size_t(y) * w + x] = acc[size_t(x)] * inv;
            if (y + b + 1 < h)
                for (int x = 0; x < w; ++x)
                    acc[size_t(x)] += data[size_t(y + b + 1) * w + x];
            if (y - b >= 0)
                for (int x = 0; x < w; ++x)
                    acc[size_t(x)] -= data[size_t(y - b) * w + x];
        }
        data.swap(out);
    }
}

// Gaussian blur of sigma `sigma` as three box blurs per axis (O(pixels)),
// used for large radii where the direct kernel is too slow.
QImage gaussApprox(const QImage &src, double sigma)
{
    const int w = src.width(), h = src.height();
    const double wIdeal = std::sqrt(12.0 * sigma * sigma / 3.0 + 1.0);
    int wl = int(std::floor(wIdeal));
    if (wl % 2 == 0)
        --wl;
    const int wu = wl + 2;
    const int m = int(std::lround((12.0 * sigma * sigma - 3.0 * wl * wl - 12.0 * wl - 9.0) / (-4.0 * wl - 4.0)));
    std::vector<float> data(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            data[size_t(y) * w + x] = src.constScanLine(y)[x];
    for (int i = 0; i < 3; ++i) {
        const int b = ((i < m ? wl : wu) - 1) / 2;
        boxBlur(data, w, h, b, true);
        boxBlur(data, w, h, b, false);
    }
    QImage out = blankAlpha(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            out.scanLine(y)[x] = uchar(std::clamp(int(std::lround(data[size_t(y) * w + x])), 0, 255));
    return out;
}

} // namespace

QRectF SelectionMask::bounds() const
{
    if (alpha.isNull())
        return {};
    const QRect r = nonZeroRect(alpha);
    if (r.isEmpty())
        return {};
    return QRectF(origin + QPointF(r.left(), r.top()) * scale, QSizeF(r.size()) * scale);
}

int SelectionMask::valueAt(const QPointF &stagePos) const
{
    if (alpha.isNull() || scale <= 0)
        return 0;
    const int x = int(std::floor((stagePos.x() - origin.x()) / scale));
    const int y = int(std::floor((stagePos.y() - origin.y()) / scale));
    if (x < 0 || y < 0 || x >= alpha.width() || y >= alpha.height())
        return outsideSelected ? 255 : 0;
    return alpha.constScanLine(y)[x];
}

double SelectionMask::coverageAt(const QPointF &stagePos) const
{
    return valueAt(stagePos) / 255.0;
}

QPainterPath SelectionMask::outline() const
{
    QPainterPath path;
    if (alpha.isNull())
        return path;
    const int w = alpha.width(), h = alpha.height();
    const bool outer = outsideSelected;
    // Pixels on the selected side of the edge. For a mask whose outside is
    // selected the edge is the same as that of the finite complement.
    auto on = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return false;
        return (alpha.constScanLine(y)[x] >= 128) != outer;
    };
    // Directed pixel edges with the selected pixel on the right (y down),
    // chained into closed loops: O(boundary), no polygon clipping.
    struct Edge {
        qint64 from, to;
    };
    const qint64 stride = qint64(w) + 1;
    auto vtx = [stride](int x, int y) { return qint64(y) * stride + x; };
    std::vector<Edge> edges;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (!on(x, y))
                continue;
            if (!on(x, y - 1))
                edges.push_back({ vtx(x, y), vtx(x + 1, y) });
            if (!on(x + 1, y))
                edges.push_back({ vtx(x + 1, y), vtx(x + 1, y + 1) });
            if (!on(x, y + 1))
                edges.push_back({ vtx(x + 1, y + 1), vtx(x, y + 1) });
            if (!on(x - 1, y))
                edges.push_back({ vtx(x, y + 1), vtx(x, y) });
        }
    if (edges.empty()) {
        // Nothing is unselected inside the image of an outside-selected mask
        // (Select All): show the image border so the selection is visible.
        if (outer)
            path.addRect(QRectF(origin, QSizeF(w, h) * scale));
        return path;
    }
    std::sort(edges.begin(), edges.end(), [](const Edge &a, const Edge &b) { return a.from < b.from; });
    std::vector<char> used(edges.size(), 0);
    auto firstFrom = [&](qint64 v) {
        return size_t(std::lower_bound(edges.begin(), edges.end(), v,
                          [](const Edge &e, qint64 val) { return e.from < val; })
            - edges.begin());
    };
    auto point = [&](qint64 v) {
        return origin + QPointF(double(v % stride), double(v / stride)) * scale;
    };
    for (size_t i = 0; i < edges.size(); ++i) {
        if (used[i])
            continue;
        std::vector<qint64> loop;
        size_t cur = i;
        while (!used[cur]) {
            used[cur] = 1;
            loop.push_back(edges[cur].from);
            const qint64 at = edges[cur].to;
            size_t next = firstFrom(at);
            while (next < edges.size() && edges[next].from == at && used[next])
                ++next;
            if (next >= edges.size() || edges[next].from != at)
                break;
            cur = next;
        }
        // Drop vertices in the middle of a straight run.
        const size_t n = loop.size();
        std::vector<QPointF> pts;
        for (size_t k = 0; k < n; ++k) {
            const qint64 a = loop[(k + n - 1) % n], b = loop[k], c = loop[(k + 1) % n];
            if (b - a == c - b) // Same step on the grid: collinear
                continue;
            pts.push_back(point(b));
        }
        if (pts.size() < 3)
            continue;
        path.moveTo(pts[0]);
        for (size_t k = 1; k < pts.size(); ++k)
            path.lineTo(pts[k]);
        path.closeSubpath();
    }
    path.setFillRule(Qt::OddEvenFill);
    return path;
}

SelectionMask SelectionMask::fromPath(const QPainterPath &stagePath, bool antialias, double pixelSize)
{
    if (stagePath.isEmpty() || pixelSize <= 0)
        return {};
    const QRectF b = stagePath.boundingRect();
    const int x0 = int(std::floor(b.left() / pixelSize)) - 1;
    const int y0 = int(std::floor(b.top() / pixelSize)) - 1;
    const int x1 = int(std::ceil(b.right() / pixelSize)) + 1;
    const int y1 = int(std::ceil(b.bottom() / pixelSize)) + 1;
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0 || qint64(w) * h > 200'000'000)
        return {};
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, antialias);
        p.scale(1.0 / pixelSize, 1.0 / pixelSize);
        p.translate(-x0 * pixelSize, -y0 * pixelSize);
        p.fillPath(stagePath, Qt::black);
    }
    return fromImage(img, QPointF(x0, y0) * pixelSize, pixelSize);
}

SelectionMask SelectionMask::fromImage(const QImage &image, const QPointF &origin, double scale)
{
    if (image.isNull())
        return {};
    QImage a;
    if (image.format() == QImage::Format_Alpha8) {
        a = image;
    } else {
        const QImage src = image.convertToFormat(QImage::Format_ARGB32);
        a = blankAlpha(src.width(), src.height());
        for (int y = 0; y < src.height(); ++y) {
            const QRgb *s = reinterpret_cast<const QRgb *>(src.constScanLine(y));
            uchar *d = a.scanLine(y);
            for (int x = 0; x < src.width(); ++x)
                d[x] = uchar(qAlpha(s[x]));
        }
    }
    return crop(a, origin, scale);
}

SelectionMask SelectionMask::trimmed() const
{
    return crop(alpha, origin, scale, outsideSelected);
}

SelectionMask SelectionMask::combine(const SelectionMask &other, Op op) const
{
    if (op == Op::Replace)
        return other.trimmed();
    const bool anyOutside = outsideSelected || other.outsideSelected;
    if (other.isEmpty())
        return op == Op::Intersect ? SelectionMask() : trimmed();
    if (isEmpty())
        return op == Op::Add ? other.trimmed() : SelectionMask();

    const QRectF mine(origin, QSizeF(alpha.size()) * scale);
    const QRectF theirs(other.origin, QSizeF(other.alpha.size()) * other.scale);
    const QRectF area = (op == Op::Add || anyOutside) ? mine.united(theirs) : mine;
    constexpr double eps = 1e-9;
    const int x0 = int(std::floor((area.left() - origin.x()) / scale + eps));
    const int y0 = int(std::floor((area.top() - origin.y()) / scale + eps));
    const int x1 = int(std::ceil((area.right() - origin.x()) / scale - eps));
    const int y1 = int(std::ceil((area.bottom() - origin.y()) / scale - eps));
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0 || qint64(w) * h > 400'000'000)
        return {};
    auto blend = [op](int a, int b) {
        switch (op) {
        case Op::Add:
            return std::max(a, b);
        case Op::Subtract:
            return (a * (255 - b) + 127) / 255;
        case Op::Intersect:
            return std::min(a, b);
        case Op::Replace:
            break;
        }
        return 0;
    };
    QImage out = blankAlpha(w, h);
    if (out.isNull())
        return {}; // Out of memory: leave no selection rather than crash
    for (int y = 0; y < h; ++y) {
        uchar *o = out.scanLine(y);
        const int my = y + y0;
        for (int x = 0; x < w; ++x) {
            const int mx = x + x0;
            const QPointF centre = origin + QPointF(mx + 0.5, my + 0.5) * scale;
            o[x] = uchar(blend(valueAt(centre), other.valueAt(centre)));
        }
    }
    const bool outside = blend(outsideSelected ? 255 : 0, other.outsideSelected ? 255 : 0) >= 128;
    return crop(out, origin + QPointF(x0, y0) * scale, scale, outside);
}

namespace {

// The finite complement of a mask with the outside selected: its inverse
// image, with nothing selected beyond it.
SelectionMask outsideComplement(const SelectionMask &m)
{
    SelectionMask c;
    c.alpha = QImage(m.alpha.size(), QImage::Format_Alpha8);
    for (int y = 0; y < m.alpha.height(); ++y) {
        const uchar *s = m.alpha.constScanLine(y);
        uchar *d = c.alpha.scanLine(y);
        for (int x = 0; x < m.alpha.width(); ++x)
            d[x] = uchar(255 - s[x]);
    }
    c.origin = m.origin;
    c.scale = m.scale;
    return c.trimmed();
}

// Back to "everything outside is selected": the complement of `c` over c's
// own rectangle (the whole plane when `c` is empty).
SelectionMask outsideFromComplement(const SelectionMask &c, const SelectionMask &like)
{
    if (c.isEmpty()) {
        SelectionMask all;
        // Keep the extent of `like` so outline() still frames the whole area.
        all.alpha = QImage(std::max(1, like.alpha.width()), std::max(1, like.alpha.height()),
            QImage::Format_Alpha8);
        all.alpha.fill(255);
        all.origin = like.origin;
        all.scale = like.scale;
        all.outsideSelected = true;
        return all;
    }
    SelectionMask m;
    m.alpha = QImage(c.alpha.size(), QImage::Format_Alpha8);
    for (int y = 0; y < c.alpha.height(); ++y) {
        const uchar *s = c.alpha.constScanLine(y);
        uchar *d = m.alpha.scanLine(y);
        for (int x = 0; x < c.alpha.width(); ++x)
            d[x] = uchar(255 - s[x]);
    }
    m.origin = c.origin;
    m.scale = c.scale;
    m.outsideSelected = true;
    return m;
}

} // namespace

SelectionMask SelectionMask::grown(int px, bool square) const
{
    if (isEmpty() || px <= 0)
        return trimmed();
    if (outsideSelected) { // Growing the selection shrinks its complement
        const SelectionMask comp = outsideComplement(*this);
        if (!comp.isEmpty())
            return outsideFromComplement(comp.shrunk(px), *this);
        // Select All (nothing unselected inside the image): grows within the image
    }
    const QImage big = morph(padded(alpha, px), px, true, square);
    return crop(big, origin - QPointF(px, px) * scale, scale);
}

SelectionMask SelectionMask::shrunk(int px) const
{
    if (isEmpty() || px <= 0)
        return trimmed();
    if (outsideSelected) {
        const SelectionMask comp = outsideComplement(*this);
        if (!comp.isEmpty())
            return outsideFromComplement(comp.grown(px), *this);
        // Select All: shrinks in from the edge of the image (the camera)
    }
    const QImage small = morph(padded(alpha, px), px, false);
    return crop(cropped(small, QRect(px, px, alpha.width(), alpha.height())), origin, scale);
}

SelectionMask SelectionMask::feathered(double radius) const
{
    if (isEmpty() || radius <= 0)
        return trimmed();
    if (outsideSelected) {
        const SelectionMask comp = outsideComplement(*this);
        if (!comp.isEmpty())
            return outsideFromComplement(comp.feathered(radius), *this);
    }
    const int R = int(std::ceil(radius));
    const double sigma = std::max(0.25, radius / 2.0);
    if (R > 24) // The direct kernel costs 2R+1 taps per pixel and axis
        return crop(gaussApprox(padded(alpha, R), sigma), origin - QPointF(R, R) * scale, scale);
    std::vector<float> k(size_t(2 * R + 1));
    double sum = 0;
    for (int i = -R; i <= R; ++i) {
        const double v = std::exp(-double(i) * i / (2 * sigma * sigma));
        k[size_t(i + R)] = float(v);
        sum += v;
    }
    for (float &v : k)
        v = float(v / sum);
    const QImage src = padded(alpha, R);
    const int w = src.width(), h = src.height();
    std::vector<float> tmp(size_t(w) * h, 0.0f);
    for (int y = 0; y < h; ++y) {
        const uchar *s = src.constScanLine(y);
        float *t = &tmp[size_t(y) * w];
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int i = -R; i <= R; ++i) {
                const int sx = x + i;
                if (sx >= 0 && sx < w)
                    acc += s[sx] * k[size_t(i + R)];
            }
            t[x] = acc;
        }
    }
    QImage out = blankAlpha(w, h);
    for (int y = 0; y < h; ++y) {
        uchar *o = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            float acc = 0;
            for (int i = -R; i <= R; ++i) {
                const int sy = y + i;
                if (sy >= 0 && sy < h)
                    acc += tmp[size_t(sy) * w + x] * k[size_t(i + R)];
            }
            o[x] = uchar(std::clamp(int(std::lround(acc)), 0, 255));
        }
    }
    return crop(out, origin - QPointF(R, R) * scale, scale);
}

namespace {

SelectionMask invertedImpl(const SelectionMask &m, const QRectF &area, bool plane)
{
    if (area.isEmpty())
        return {};
    constexpr double eps = 1e-9;
    const double s = m.scale;
    const QPointF o = m.isEmpty() ? QPointF(std::floor(area.left()), std::floor(area.top())) : m.origin;
    const int x0 = int(std::floor((area.left() - o.x()) / s + eps));
    const int y0 = int(std::floor((area.top() - o.y()) / s + eps));
    const int x1 = int(std::ceil((area.right() - o.x()) / s - eps));
    const int y1 = int(std::ceil((area.bottom() - o.y()) / s - eps));
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0 || qint64(w) * h > 400'000'000)
        return {};
    QImage out = blankAlpha(w, h);
    if (out.isNull())
        return {};
    for (int y = 0; y < h; ++y) {
        uchar *d = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const QPointF centre = o + QPointF(x + x0 + 0.5, y + y0 + 0.5) * s;
            d[x] = uchar(255 - m.valueAt(centre));
        }
    }
    return crop(out, o + QPointF(x0, y0) * s, s, plane && !m.outsideSelected);
}

} // namespace

SelectionMask SelectionMask::inverted(const QRectF &area) const
{
    return invertedImpl(*this, area, false);
}

SelectionMask SelectionMask::invertedAll(const QRectF &area) const
{
    return invertedImpl(*this, area, true);
}

void clipBitmapToSelection(BitmapCanvas &now, const BitmapCanvas *was, const SelectionMask &selection,
    const QTransform &localToStage)
{
    if (now.image.isNull() || selection.isEmpty())
        return;
    if (now.image.format() != QImage::Format_ARGB32_Premultiplied)
        now.image = now.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const bool haveWas = was && !was->image.isNull()
        && was->image.format() == QImage::Format_ARGB32_Premultiplied;
    for (int y = 0; y < now.image.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(now.image.scanLine(y));
        for (int x = 0; x < now.image.width(); ++x) {
            const QPointF local = now.toLocal(QPointF(x + 0.5, y + 0.5));
            QRgb before = 0;
            if (haveWas) {
                const QPointF wp = was->toPixel(local);
                const int wx = int(std::floor(wp.x())), wy = int(std::floor(wp.y()));
                if (wx >= 0 && wy >= 0 && wx < was->image.width() && wy < was->image.height())
                    before = reinterpret_cast<const QRgb *>(was->image.constScanLine(wy))[wx];
            }
            const QRgb cur = row[x];
            if (cur == before)
                continue;
            const int v = selection.valueAt(localToStage.map(local));
            if (v >= 255)
                continue;
            auto lerp = [v](int a, int b) {
                const int d = (b - a) * v;
                return a + (d >= 0 ? (d + 127) / 255 : -((-d + 127) / 255));
            };
            row[x] = qRgba(lerp(qRed(before), qRed(cur)), lerp(qGreen(before), qGreen(cur)),
                lerp(qBlue(before), qBlue(cur)), lerp(qAlpha(before), qAlpha(cur)));
        }
    }
}

} // namespace wp
