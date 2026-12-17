#include "geom/LineWidth.h"

#include "geom/StrokeGeometry.h"

#include <QLineF>

#include <algorithm>
#include <cmath>

namespace wp::geom {

namespace {
constexpr double kMinWidth = 0.1;
constexpr double kMaxWidth = 500.0;
}

double dabWeight(double d, double radius, double falloff)
{
    if (radius <= 0 || d >= radius)
        return 0.0;
    const double t = d / radius;
    falloff = std::clamp(falloff, 0.0, 1.0);
    if (falloff <= 1e-6)
        return 1.0;
    return std::clamp((1.0 - t) / falloff, 0.0, 1.0);
}

QVector<double> pointWidths(const VectorStroke &s)
{
    QVector<double> w;
    w.reserve(s.points.size());
    const bool uniform = s.minWidth >= s.width - 1e-3f;
    for (const StrokePoint &p : s.points)
        w.push_back(uniform ? double(s.width) : widthAt(s, p.pressure));
    return w;
}

namespace {

bool touches(const VectorStroke &s, const QPointF &c, double radius)
{
    if (!s.bounds().adjusted(-radius, -radius, radius, radius).contains(c))
        return false;
    if (s.points.size() == 1)
        return QLineF(s.points[0].pos, c).length() < radius;
    const int n = s.points.size();
    for (int i = 0; i + 1 < n + (s.closed ? 1 : 0); ++i) {
        if (distanceToSegment(c, s.points[i].pos, s.points[(i + 1) % n].pos) < radius)
            return true;
    }
    return false;
}

double longestSegment(const VectorStroke &s)
{
    double m = 0;
    for (int i = 0; i + 1 < s.points.size(); ++i)
        m = std::max(m, QLineF(s.points[i].pos, s.points[i + 1].pos).length());
    return m;
}

} // namespace

int applyWidthDab(ArtContent &art, const QPointF &center, const WidthBrush &brush)
{
    int changed = 0;
    const double power = std::clamp(brush.pressure, 0.0, 1.0);
    for (VectorStroke &s : art.strokes) {
        if (s.type == StrokeType::Invisible || s.points.isEmpty() || !touches(s, center, brush.radius))
            continue;
        // Local effect needs vertices near the dab.
        if (s.points.size() >= 2 && longestSegment(s) > brush.radius * 0.5) {
            const QPointF first = s.points.first().pos, last = s.points.last().pos;
            QVector<StrokePoint> pts = resamplePoints(s.points, std::max(0.25, brush.radius * 0.4));
            if (pts.size() >= 2) {
                pts.first().pos = first;
                pts.last().pos = last;
            }
            // Resampled points interpolate pressure; for uniform strokes it stays 1.
            s.points = pts;
        }
        QVector<double> w = pointWidths(s);
        bool any = false;
        for (int i = 0; i < s.points.size(); ++i) {
            const double weight = dabWeight(QLineF(s.points[i].pos, center).length(), brush.radius,
                                    brush.falloff)
                * power;
            if (weight <= 0)
                continue;
            double nw = w[i];
            switch (brush.mode) {
            case WidthMode::Thicken:
                nw = w[i] * (1.0 + brush.strength * weight);
                break;
            case WidthMode::Thin:
                nw = w[i] * (1.0 - std::min(0.95, brush.strength * weight));
                break;
            case WidthMode::Set:
                nw = w[i] + (brush.targetWidth - w[i]) * weight;
                break;
            }
            nw = std::clamp(nw, kMinWidth, kMaxWidth);
            if (std::abs(nw - w[i]) > 1e-6)
                any = true;
            w[i] = nw;
        }
        if (!any)
            continue;
        // Re-express the widths as pressures between 0 and the new maximum.
        const double lo = *std::min_element(w.begin(), w.end());
        const double hi = *std::max_element(w.begin(), w.end());
        if (hi - lo < 1e-4) {
            s.width = float(hi);
            s.minWidth = s.width;
            for (StrokePoint &p : s.points)
                p.pressure = 1.0f;
        } else {
            s.width = float(hi);
            s.minWidth = 0.0f;
            for (int i = 0; i < s.points.size(); ++i)
                s.points[i].pressure = float(w[i] / hi);
        }
        ++changed;
    }
    return changed;
}

} // namespace wp::geom
