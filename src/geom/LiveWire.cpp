#include "geom/LiveWire.h"

#include <QRect>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace wp::livewire {

namespace {
    constexpr int kFlat = 40; // Weaker differences than this are noise
    constexpr int kMaxSide = 480; // The window searched is never larger

    // Colour on white, as one of three channels.
    void onWhite(QRgb p, int &r, int &g, int &b)
    {
        const int under = 255 - qAlpha(p);
        r = qRed(p) + under;
        g = qGreen(p) + under;
        b = qBlue(p) + under;
    }
}

int edgeStrength(const QImage &image, const QPoint &at)
{
    const int x = std::clamp(at.x(), 0, image.width() - 1);
    const int y = std::clamp(at.y(), 0, image.height() - 1);
    const auto pixel = [&image](int px, int py) {
        px = std::clamp(px, 0, image.width() - 1);
        py = std::clamp(py, 0, image.height() - 1);
        return reinterpret_cast<const QRgb *>(image.constScanLine(py))[px];
    };
    int l[3], r[3], u[3], d[3];
    onWhite(pixel(x - 1, y), l[0], l[1], l[2]);
    onWhite(pixel(x + 1, y), r[0], r[1], r[2]);
    onWhite(pixel(x, y - 1), u[0], u[1], u[2]);
    onWhite(pixel(x, y + 1), d[0], d[1], d[2]);
    int best = 0;
    for (int c = 0; c < 3; ++c)
        best = std::max(best, std::abs(r[c] - l[c]) + std::abs(d[c] - u[c]));
    return best * 2;
}

QPoint nearestEdge(const QImage &image, const QPoint &near, int radius)
{
    QPoint best = near;
    int strength = kFlat * 2;
    int distance = std::numeric_limits<int>::max();
    for (int y = -radius; y <= radius; ++y) {
        for (int x = -radius; x <= radius; ++x) {
            const int d = x * x + y * y;
            const QPoint p = near + QPoint(x, y);
            if (d > radius * radius || !image.rect().contains(p))
                continue;
            // Clearly stronger wins; about as strong, the nearer.
            const int s = edgeStrength(image, p);
            if (s > strength * 5 / 4 || (s >= strength * 4 / 5 && d < distance && s > kFlat * 2)) {
                best = p;
                strength = std::max(strength, s);
                distance = d;
            }
        }
    }
    return best;
}

QVector<QPoint> path(const QImage &image, const QPoint &from, const QPoint &to, int margin)
{
    if (image.isNull() || !image.rect().contains(from) || !image.rect().contains(to))
        return {};
    QRect window = QRect(from, from).united(QRect(to, to)).adjusted(-margin, -margin, margin, margin);
    window &= image.rect();
    if (window.width() > kMaxSide || window.height() > kMaxSide)
        return { from, to }; // Too far apart to search: a straight piece
    const int w = window.width(), h = window.height();
    const int n = w * h;

    std::vector<int> strength(size_t(n), 0);
    int strongest = 200;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int s = edgeStrength(image, window.topLeft() + QPoint(x, y));
            strength[size_t(y * w + x)] = s;
            strongest = std::max(strongest, s);
        }
    // Cheap along strong edges, dear across flat ground.
    std::vector<int> cost(size_t(n), 0);
    for (int i = 0; i < n; ++i) {
        const int flat = 100 - (strength[size_t(i)] < kFlat ? 0 : strength[size_t(i)] * 100 / strongest);
        cost[size_t(i)] = 4 + flat * flat / 50;
    }

    const int start = (from.y() - window.y()) * w + (from.x() - window.x());
    const int goal = (to.y() - window.y()) * w + (to.x() - window.x());
    std::vector<int> dist(size_t(n), std::numeric_limits<int>::max());
    std::vector<int> back(size_t(n), -1);
    using Item = std::pair<int, int>; // Distance, pixel
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    dist[size_t(start)] = 0;
    open.push({ 0, start });
    while (!open.empty()) {
        const auto [d, at] = open.top();
        open.pop();
        if (at == goal)
            break;
        if (d > dist[size_t(at)])
            continue;
        const int ax = at % w, ay = at / w;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = ax + dx, y = ay + dy;
                if ((!dx && !dy) || x < 0 || y < 0 || x >= w || y >= h)
                    continue;
                const int next = y * w + x;
                const int through = d + cost[size_t(next)] * (dx && dy ? 7 : 5);
                if (through < dist[size_t(next)]) {
                    dist[size_t(next)] = through;
                    back[size_t(next)] = at;
                    open.push({ through, next });
                }
            }
        }
    }
    QVector<QPoint> out;
    for (int at = goal; at >= 0; at = back[size_t(at)]) {
        out << window.topLeft() + QPoint(at % w, at / w);
        if (at == start)
            break;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

} // namespace wp::livewire
