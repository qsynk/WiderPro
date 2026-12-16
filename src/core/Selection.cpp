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

SelectionMask crop(const QImage &a, const QPointF &origin, double scale)
{
    SelectionMask m;
    if (a.isNull())
        return m;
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

// Disc dilation (max) or erosion (min) of radius r; pixels beyond the image
// are not considered, so callers pad with zeros.
QImage morph(const QImage &src, int r, bool dilate, bool square = false)
{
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
        dys.emplace_back(
            square ? r : int(std::floor(std::sqrt(double(r) * r - double(dy) * dy) + 1e-9)), dy);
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
        return 0;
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
    // Horizontal runs of selected pixels (alpha >= 128); runs that repeat on
    // the next row are merged into one tall rectangle, then the rectangles
    // are united into the exact pixel-edge outline.
    struct Run {
        int x0, x1, y0;
    };
    std::vector<Run> open;
    auto addRun = [&](const Run &r, int yEnd) {
        path.addRect(QRectF(origin + QPointF(r.x0, r.y0) * scale,
            QSizeF(r.x1 - r.x0, yEnd - r.y0) * scale));
    };
    for (int y = 0; y <= alpha.height(); ++y) {
        std::vector<std::pair<int, int>> runs;
        if (y < alpha.height()) {
            const uchar *row = alpha.constScanLine(y);
            int start = -1;
            for (int x = 0; x <= alpha.width(); ++x) {
                const bool on = x < alpha.width() && row[x] >= 128;
                if (on && start < 0)
                    start = x;
                else if (!on && start >= 0) {
                    runs.emplace_back(start, x);
                    start = -1;
                }
            }
        }
        std::vector<Run> next;
        for (const auto &[x0, x1] : runs) {
            const auto it = std::find_if(
                open.begin(), open.end(), [&](const Run &r) { return r.x0 == x0 && r.x1 == x1; });
            if (it != open.end()) {
                next.push_back(*it);
                it->x0 = it->x1 = -1; // Carried over
            } else {
                next.push_back({ x0, x1, y });
            }
        }
        for (const Run &r : open)
            if (r.x0 >= 0)
                addRun(r, y);
        open = std::move(next);
    }
    path.setFillRule(Qt::WindingFill);
    return path.simplified();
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
    return crop(alpha, origin, scale);
}

SelectionMask SelectionMask::combine(const SelectionMask &other, Op op) const
{
    if (op == Op::Replace)
        return other.trimmed();
    if (other.isEmpty())
        return op == Op::Intersect ? SelectionMask() : trimmed();
    if (isEmpty())
        return op == Op::Add ? other.trimmed() : SelectionMask();

    const QRectF mine(origin, QSizeF(alpha.size()) * scale);
    const QRectF theirs(other.origin, QSizeF(other.alpha.size()) * other.scale);
    const QRectF area = op == Op::Add ? mine.united(theirs) : mine;
    constexpr double eps = 1e-9;
    const int x0 = int(std::floor((area.left() - origin.x()) / scale + eps));
    const int y0 = int(std::floor((area.top() - origin.y()) / scale + eps));
    const int x1 = int(std::ceil((area.right() - origin.x()) / scale - eps));
    const int y1 = int(std::ceil((area.bottom() - origin.y()) / scale - eps));
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0)
        return {};
    QImage out = blankAlpha(w, h);
    for (int y = 0; y < h; ++y) {
        uchar *o = out.scanLine(y);
        const int my = y + y0;
        const uchar *mine_row = (my >= 0 && my < alpha.height()) ? alpha.constScanLine(my) : nullptr;
        for (int x = 0; x < w; ++x) {
            const int mx = x + x0;
            const int a = (mine_row && mx >= 0 && mx < alpha.width()) ? mine_row[mx] : 0;
            const QPointF centre = origin + QPointF(mx + 0.5, my + 0.5) * scale;
            const int b = other.valueAt(centre);
            int v = 0;
            switch (op) {
            case Op::Add:
                v = std::max(a, b);
                break;
            case Op::Subtract:
                v = (a * (255 - b) + 127) / 255;
                break;
            case Op::Intersect:
                v = std::min(a, b);
                break;
            case Op::Replace:
                break;
            }
            o[x] = uchar(v);
        }
    }
    return crop(out, origin + QPointF(x0, y0) * scale, scale);
}

SelectionMask SelectionMask::grown(int px, bool square) const
{
    if (isEmpty() || px <= 0)
        return trimmed();
    const QImage big = morph(padded(alpha, px), px, true, square);
    return crop(big, origin - QPointF(px, px) * scale, scale);
}

SelectionMask SelectionMask::shrunk(int px) const
{
    if (isEmpty() || px <= 0)
        return trimmed();
    const QImage small = morph(padded(alpha, px), px, false);
    return crop(cropped(small, QRect(px, px, alpha.width(), alpha.height())), origin, scale);
}

SelectionMask SelectionMask::feathered(double radius) const
{
    if (isEmpty() || radius <= 0)
        return trimmed();
    const int R = int(std::ceil(radius));
    const double sigma = std::max(0.25, radius / 2.0);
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

SelectionMask SelectionMask::inverted(const QRectF &area) const
{
    if (area.isEmpty())
        return {};
    constexpr double eps = 1e-9;
    const double s = scale;
    const QPointF o = isEmpty() ? QPointF(std::floor(area.left()), std::floor(area.top())) : origin;
    const int x0 = int(std::floor((area.left() - o.x()) / s + eps));
    const int y0 = int(std::floor((area.top() - o.y()) / s + eps));
    const int x1 = int(std::ceil((area.right() - o.x()) / s - eps));
    const int y1 = int(std::ceil((area.bottom() - o.y()) / s - eps));
    const int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0 || qint64(w) * h > 400'000'000)
        return {};
    QImage out = blankAlpha(w, h);
    for (int y = 0; y < h; ++y) {
        uchar *d = out.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const QPointF centre = o + QPointF(x + x0 + 0.5, y + y0 + 0.5) * s;
            d[x] = uchar(255 - valueAt(centre));
        }
    }
    return crop(out, o + QPointF(x0, y0) * s, s);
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
