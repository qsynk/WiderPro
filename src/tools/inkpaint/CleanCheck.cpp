#include "tools/inkpaint/CleanCheck.h"

#include "core/Scene.h"
#include "geom/FillAlgorithm.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QLineF>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

namespace wp::cleancheck {

namespace {

    constexpr int kMaxSide = 1600; // Of the picture a drawing is examined in

    // ---- Vector lines ----------------------------------------------------------

    struct Line {
        const VectorStroke *stroke = nullptr;
        QVector<QPointF> points;
        QVector<double> half; // Half the width at each point
        QRectF box;
    };

    double halfWidth(const VectorStroke &s, const StrokePoint &p)
    {
        if (s.type == StrokeType::Invisible)
            return 0;
        return 0.5 * (s.minWidth + (s.width - s.minWidth) * std::clamp(p.pressure, 0.0f, 1.0f));
    }

    QVector<Line> linesOf(const ArtContent &art)
    {
        QVector<Line> out;
        for (const VectorStroke &s : art.strokes) {
            Line l;
            l.stroke = &s;
            for (const StrokePoint &p : s.points) {
                l.points << p.pos;
                l.half << halfWidth(s, p);
            }
            if (s.closed && l.points.size() > 2) {
                l.points << l.points.first();
                l.half << l.half.first();
            }
            if (l.points.isEmpty())
                continue;
            l.box = s.bounds();
            out << l;
        }
        return out;
    }

    QPointF nearestOnSegment(const QPointF &p, const QPointF &a, const QPointF &b, double *t)
    {
        const QPointF d = b - a;
        const double n = QPointF::dotProduct(d, d);
        *t = n > 0 ? std::clamp(QPointF::dotProduct(p - a, d) / n, 0.0, 1.0) : 0.0;
        return a + d * *t;
    }

    // The closest other line to one end of `lines[own]`: how much paper is
    // between them (0 or less: joined), and the point there.
    struct Near {
        double clear = 1e300;
        QPointF point;
    };

    Near nearestTo(const QVector<Line> &lines, int own, bool atStart, double reach)
    {
        const Line &a = lines[own];
        const int last = int(a.points.size()) - 1;
        const QPointF end = atStart ? a.points.first() : a.points.last();
        const double halfEnd = atStart ? a.half.first() : a.half.last();
        // The line's own last stretch, which it must not find again.
        int skip = 0;
        double along = 0;
        for (int i = 0; i < last && along < 3 * (reach + a.stroke->width); ++i, ++skip) {
            const int at = atStart ? i : last - i;
            along += QLineF(a.points[at], a.points[atStart ? at + 1 : at - 1]).length();
        }
        Near best;
        const double far = reach + a.stroke->width;
        for (int li = 0; li < lines.size(); ++li) {
            const Line &b = lines[li];
            if (li != own && !b.box.adjusted(-far, -far, far, far).contains(end))
                continue;
            const int segments = std::max(1, int(b.points.size()) - 1);
            for (int i = 0; i < segments; ++i) {
                if (li == own && (atStart ? i < skip : i >= last - skip))
                    continue;
                const int j = std::min(i + 1, int(b.points.size()) - 1);
                double t = 0;
                const QPointF q = nearestOnSegment(end, b.points[i], b.points[j], &t);
                const double clear = QLineF(end, q).length() - halfEnd - (b.half[i] + (b.half[j] - b.half[i]) * t);
                if (clear < best.clear)
                    best = { clear, q };
            }
        }
        return best;
    }

    // An end that goes on past a line it crossed is an overshoot, not a gap.
    bool crossesNearEnd(const QVector<Line> &lines, int own, bool atStart, double reach)
    {
        const Line &a = lines[own];
        const int last = int(a.points.size()) - 1;
        double along = 0;
        const double limit = reach + a.stroke->width;
        for (int i = 0; i < last && along < limit; ++i) {
            const int at = atStart ? i : last - i;
            QLineF tail(a.points[at], a.points[atStart ? at + 1 : at - 1]);
            // Only so far from the end.
            if (tail.length() > limit - along)
                tail.setLength(limit - along);
            along += tail.length();
            for (int li = 0; li < lines.size(); ++li) {
                if (li == own)
                    continue;
                const Line &b = lines[li];
                for (int k = 0; k + 1 < b.points.size(); ++k)
                    if (tail.intersects(QLineF(b.points[k], b.points[k + 1]), nullptr) == QLineF::BoundedIntersection)
                        return true;
            }
        }
        return false;
    }

    void vectorFindings(const ArtContent &art, const Settings &s, QVector<Finding> *out)
    {
        const QVector<Line> lines = linesOf(art);
        for (int i = 0; i < lines.size(); ++i) {
            const Line &l = lines[i];
            const QRectF box = l.box;
            const bool tiny = l.stroke->type != StrokeType::Invisible
                && std::max(box.width(), box.height()) <= s.speck + l.stroke->width
                && std::max(box.width(), box.height()) <= 2 * s.speck;
            if (tiny) {
                // A dot that belongs to a face sits among other lines.
                const double around = std::max(8.0, 3 * s.speck);
                const bool alone = std::none_of(lines.cbegin(), lines.cend(), [&](const Line &o) {
                    return &o != &l && o.box.intersects(box.adjusted(-around, -around, around, around));
                });
                bool onPaint = false;
                for (const FillRegion &f : art.fills)
                    onPaint = onPaint || f.path.contains(box.center());
                if (s.specks && alone && !onPaint) {
                    Finding f;
                    f.kind = Kind::Speck;
                    f.box = box;
                    f.safe = true;
                    *out << f;
                }
                continue;
            }
            if (!s.gaps || l.stroke->closed || l.points.size() < 2)
                continue;
            for (const bool atStart : { true, false }) {
                const Near near = nearestTo(lines, i, atStart, s.gap);
                if (near.clear <= 0.5 || near.clear > s.gap || crossesNearEnd(lines, i, atStart, s.gap))
                    continue;
                const QPointF end = atStart ? l.points.first() : l.points.last();
                // Two ends facing each other are one gap.
                const bool known = std::any_of(out->cbegin(), out->cend(), [&](const Finding &f) {
                    return f.kind == Kind::Gap
                        && std::min(QLineF(f.from, near.point).length() + QLineF(f.to, end).length(),
                               QLineF(f.from, end).length() + QLineF(f.to, near.point).length())
                        < s.gap;
                });
                if (known)
                    continue;
                Finding f;
                f.kind = Kind::Gap;
                f.from = end;
                f.to = near.point;
                f.box = QRectF(end, near.point).normalized().adjusted(-2, -2, 2, 2);
                f.safe = true;
                *out << f;
            }
        }
    }

    // ---- Pixels ------------------------------------------------------------------

    // A small raster of 0 and 1.
    struct Mask {
        int w = 0, h = 0;
        std::vector<uchar> set;
        Mask() = default;
        Mask(int w, int h)
            : w(w)
            , h(h)
            , set(size_t(w) * size_t(h), 0)
        {
        }
        uchar at(int x, int y) const { return x < 0 || y < 0 || x >= w || y >= h ? 0 : set[size_t(y) * w + x]; }
    };

    // Connected pieces of the cells that `in` accepts (8 ways); `fn` gets each.
    void pieces(int w, int h, const std::function<bool(int)> &in, const std::function<void(const std::vector<int> &, const QRect &)> &fn,
        int dirs = 8)
    {
        std::vector<uchar> seen(size_t(w) * h, 0);
        std::vector<int> stack, piece;
        static const int dx[] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[] = { 0, 0, 1, -1, 1, -1, 1, -1 };
        for (int start = 0; start < w * h; ++start) {
            if (seen[start] || !in(start))
                continue;
            piece.clear();
            stack.assign(1, start);
            seen[start] = 1;
            QRect box(start % w, start / w, 1, 1);
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                piece.push_back(i);
                const int x = i % w, y = i / w;
                box |= QRect(x, y, 1, 1);
                for (int d = 0; d < dirs; ++d) {
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        continue;
                    const int n = ny * w + nx;
                    if (!seen[n] && in(n)) {
                        seen[n] = 1;
                        stack.push_back(n);
                    }
                }
            }
            fn(piece, box);
        }
    }

    // Zhang and Suen thinning: lines become one pixel wide.
    void thin(Mask &m)
    {
        std::vector<int> live, gone;
        for (int i = 0; i < int(m.set.size()); ++i)
            if (m.set[i])
                live.push_back(i);
        for (bool changed = true; changed;) {
            changed = false;
            for (int step = 0; step < 2; ++step) {
                gone.clear();
                for (int i : live) {
                    if (!m.set[i])
                        continue;
                    const int x = i % m.w, y = i / m.w;
                    const uchar p[8] = { m.at(x, y - 1), m.at(x + 1, y - 1), m.at(x + 1, y), m.at(x + 1, y + 1),
                        m.at(x, y + 1), m.at(x - 1, y + 1), m.at(x - 1, y), m.at(x - 1, y - 1) };
                    int n = 0, turns = 0;
                    for (int k = 0; k < 8; ++k) {
                        n += p[k];
                        turns += !p[k] && p[(k + 1) % 8];
                    }
                    if (n < 2 || n > 6 || turns != 1)
                        continue;
                    const bool first = step == 0 ? !(p[0] && p[2] && p[4]) && !(p[2] && p[4] && p[6])
                                                 : !(p[0] && p[2] && p[6]) && !(p[0] && p[4] && p[6]);
                    if (first)
                        gone.push_back(i);
                }
                for (int i : gone)
                    m.set[i] = 0;
                changed = changed || !gone.empty();
            }
            live.erase(std::remove_if(live.begin(), live.end(), [&](int i) { return !m.set[i]; }), live.end());
        }
    }

    // Line ends of the painted line art that come close to another part of it.
    void bitmapGaps(const Mask &ink, double reach, const std::function<QPointF(int, int)> &toDrawing,
        double pixelReach, QVector<Finding> *out)
    {
        Mask bone = ink;
        thin(bone);
        const int w = bone.w, h = bone.h;
        const int far = std::max(2, int(std::ceil(pixelReach)));
        std::vector<QPoint> found;
        for (int i = 0; i < w * h; ++i) {
            if (!bone.set[i])
                continue;
            const int x = i % w, y = i / w;
            int n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    n += (dx || dy) && bone.at(x + dx, y + dy);
            if (n != 1)
                continue;
            // What the end reaches by going back along the line does not count.
            QSet<int> own { i };
            QVector<int> wave { i };
            for (int step = 0; step < 2 * far + 48 && !wave.isEmpty(); ++step) {
                QVector<int> next;
                for (int c : std::as_const(wave))
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = c % w + dx, ny = c / w + dy;
                            if (bone.at(nx, ny) && !own.contains(ny * w + nx)) {
                                own.insert(ny * w + nx);
                                next << ny * w + nx;
                            }
                        }
                wave = next;
            }
            // Thinning draws the ends back by about half a width, so look
            // further than the gap and count the paper on the way.
            const int look = far + 24;
            double best = 1e300;
            QPoint at;
            for (int ny = std::max(0, y - look); ny <= std::min(h - 1, y + look); ++ny)
                for (int nx = std::max(0, x - look); nx <= std::min(w - 1, x + look); ++nx) {
                    if (!bone.set[size_t(ny) * w + nx] || own.contains(ny * w + nx))
                        continue;
                    const double d = std::hypot(nx - x, ny - y);
                    if (d < best) {
                        best = d;
                        at = { nx, ny };
                    }
                }
            if (best > look)
                continue;
            // Joined, when there is ink all the way.
            int paper = 0;
            for (int k = 1; k < int(best); ++k)
                paper += !ink.at(qRound(x + (at.x() - x) * k / best), qRound(y + (at.y() - y) * k / best));
            if (!paper || paper > far)
                continue;
            const QPoint mid((x + at.x()) / 2, (y + at.y()) / 2);
            if (std::any_of(found.begin(), found.end(), [&](const QPoint &p) { return (p - mid).manhattanLength() <= far; }))
                continue;
            found.push_back(mid);
            Finding f;
            f.kind = Kind::Gap;
            f.bitmap = true;
            f.from = toDrawing(x, y);
            f.to = toDrawing(at.x(), at.y());
            f.box = QRectF(f.from, f.to).normalized().adjusted(-reach / 4, -reach / 4, reach / 4, reach / 4);
            *out << f;
        }
    }

    // A drawing's art layers as a picture, and where it lies.
    struct Shot {
        QImage image;
        double scale = 1; // Pixels per unit
        QPointF origin; // Of pixel (0, 0)
        QPointF toDrawing(double x, double y) const { return origin + QPointF(x, y) / scale; }
    };

    Shot shoot(const Drawing &drawing, const QVector<ArtLayer> &arts, const std::function<void(QPainter &, const ArtContent &)> &paint)
    {
        QRectF box;
        for (ArtLayer a : arts)
            box |= drawing.layer(a).bounds();
        Shot shot;
        if (box.isEmpty())
            return shot;
        box.adjust(-4, -4, 4, 4);
        shot.scale = std::min(1.0, kMaxSide / std::max(box.width(), box.height()));
        shot.origin = box.topLeft();
        const QSize size(int(std::ceil(box.width() * shot.scale)), int(std::ceil(box.height() * shot.scale)));
        shot.image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        if (shot.image.isNull())
            return shot;
        shot.image.fill(0);
        QPainter p(&shot.image);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(shot.scale, shot.scale);
        p.translate(-shot.origin);
        for (ArtLayer a : arts)
            paint(p, drawing.layer(a));
        return shot;
    }

    Mask maskOf(const QImage &image, int least)
    {
        Mask m(image.width(), image.height());
        for (int y = 0; y < m.h; ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < m.w; ++x)
                m.set[size_t(y) * m.w + x] = qAlpha(line[x]) >= least;
        }
        return m;
    }

    // Unpainted areas that lines and paint close in, as pixels of the picture.
    void eachHole(const QImage &image, const std::function<void(const std::vector<int> &, const QRect &)> &fn)
    {
        const Mask paper = maskOf(image, 8);
        const int w = paper.w, h = paper.h;
        pieces(
            w, h, [&](int i) { return !paper.set[i]; },
            [&](const std::vector<int> &piece, const QRect &box) {
                if (box.left() > 0 && box.top() > 0 && box.right() < w - 1 && box.bottom() < h - 1 && piece.size() >= 4)
                    fn(piece, box);
            },
            4);
    }

    bool hasPaint(const Drawing &d)
    {
        for (ArtLayer a : { ArtLayer::Underlay, ArtLayer::Colour })
            if (!d.layer(a).fills.isEmpty() || !d.layer(a).bitmap.isNull())
                return true;
        return !d.layer(ArtLayer::Line).fills.isEmpty();
    }

    const QVector<ArtLayer> kAll { ArtLayer::Underlay, ArtLayer::Colour, ArtLayer::Line, ArtLayer::Overlay };

    Shot composite(const Drawing &drawing, const PaletteList &palettes)
    {
        return shoot(drawing, kAll, [&](QPainter &p, const ArtContent &art) { Renderer::drawArt(p, art, palettes); });
    }

    // ---- Repairs -----------------------------------------------------------------

    bool closeGap(Drawing &d, const Finding &f)
    {
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Invisible;
        s.width = 0;
        s.smooth = false;
        s.points = { { f.from }, { f.to } };
        d.layer(ArtLayer::Line).strokes << s;
        return true;
    }

    bool removeSpeck(Drawing &d, const Finding &f)
    {
        bool done = false;
        for (ArtLayer a : kAll) {
            ArtContent &art = d.layer(a);
            if (!f.bitmap) {
                const auto before = art.strokes.size();
                art.strokes.removeIf([&](const VectorStroke &s) { return s.bounds() == f.box; });
                done = done || art.strokes.size() != before;
                continue;
            }
            BitmapCanvas &c = art.bitmap;
            if (c.isNull())
                continue;
            const QRect r = QRectF(c.toPixel(f.box.topLeft()), c.toPixel(f.box.bottomRight())).toAlignedRect()
                & c.rect();
            if (r.isEmpty())
                continue;
            QImage &image = c.edit();
            for (int y = r.top(); y <= r.bottom(); ++y) {
                QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = r.left(); x <= r.right(); ++x)
                    if (line[x]) {
                        line[x] = 0;
                        done = true;
                    }
            }
        }
        return done;
    }

    // The paint colour id of the fill next to `at`; 0 when there is none.
    const FillRegion *fillBeside(const Drawing &d, const QRectF &box, double step)
    {
        const QPointF c = box.center();
        for (double out = step; out <= 12 * step; out += step)
            for (const QPointF &p : { QPointF(box.left() - out, c.y()), QPointF(box.right() + out, c.y()),
                     QPointF(c.x(), box.top() - out), QPointF(c.x(), box.bottom() + out) })
                for (ArtLayer a : { ArtLayer::Colour, ArtLayer::Underlay, ArtLayer::Line })
                    for (const FillRegion &f : d.layer(a).fills)
                        if (f.path.contains(p))
                            return &f;
        return nullptr;
    }

    bool paintHole(Drawing &d, const PaletteList &palettes, const Finding &finding)
    {
        const Shot shot = composite(d, palettes);
        if (shot.image.isNull())
            return false;
        bool done = false;
        eachHole(shot.image, [&](const std::vector<int> &piece, const QRect &box) {
            const QRectF where(shot.toDrawing(box.left(), box.top()), shot.toDrawing(box.right() + 1, box.bottom() + 1));
            if (done || !where.contains(finding.box.center()) || where.width() > finding.box.width() + 2 / shot.scale)
                return;
            // One pixel more, under the edges around.
            Mask hole(shot.image.width(), shot.image.height());
            for (int i : piece)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int x = i % hole.w + dx, y = i / hole.w + dy;
                        if (x >= 0 && y >= 0 && x < hole.w && y < hole.h)
                            hole.set[size_t(y) * hole.w + x] = 1;
                    }
            BitmapCanvas &c = d.layer(ArtLayer::Colour).bitmap;
            if (!c.isNull()) {
                // The commonest solid colour of the paint around it.
                std::map<QRgb, int> seen;
                const QRectF around = where.adjusted(-6, -6, 6, 6);
                const QRect r = QRectF(c.toPixel(around.topLeft()), c.toPixel(around.bottomRight())).toAlignedRect()
                    & c.rect();
                const QImage &paint = c.image();
                for (int y = r.top(); y <= r.bottom(); ++y)
                    for (int x = r.left(); x <= r.right(); ++x)
                        if (const QRgb v = paint.pixel(x, y); qAlpha(v) == 255)
                            ++seen[v];
                if (seen.empty())
                    return;
                const QRgb colour = std::max_element(seen.begin(), seen.end(),
                    [](const auto &a, const auto &b) { return a.second < b.second; })->first;
                QImage patch(c.size(), QImage::Format_ARGB32_Premultiplied);
                patch.fill(0);
                for (int y = r.top(); y <= r.bottom(); ++y)
                    for (int x = r.left(); x <= r.right(); ++x) {
                        const QPointF at = (c.toLocal({ x + 0.5, y + 0.5 }) - shot.origin) * shot.scale;
                        if (hole.at(int(std::floor(at.x())), int(std::floor(at.y()))))
                            patch.setPixel(x, y, colour);
                    }
                QPainter p(&c.edit());
                p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
                p.drawImage(0, 0, patch);
                done = true;
                return;
            }
            const FillRegion *beside = fillBeside(d, where, 1 / shot.scale);
            if (!beside)
                return;
            QImage binary(hole.w, hole.h, QImage::Format_Grayscale8);
            binary.fill(0);
            for (int y = 0; y < hole.h; ++y)
                for (int x = 0; x < hole.w; ++x)
                    if (hole.at(x, y))
                        binary.scanLine(y)[x] = 255;
            QPainterPath path;
            for (const QPolygonF &poly : geom::traceMask(binary)) {
                QPolygonF there;
                for (const QPointF &p : poly)
                    there << shot.toDrawing(p.x(), p.y());
                path.addPolygon(there);
                path.closeSubpath();
            }
            if (path.isEmpty())
                return;
            FillRegion fill;
            fill.uid = newUid();
            fill.color = beside->color;
            fill.path = path;
            d.layer(ArtLayer::Colour).fills << fill;
            done = true;
        });
        return done;
    }

} // namespace

QString kindName(Kind kind)
{
    switch (kind) {
    case Kind::Gap:
        return QCoreApplication::translate("wp::cleancheck", "Gap");
    case Kind::Speck:
        return QCoreApplication::translate("wp::cleancheck", "Speck");
    case Kind::Hole:
        return QCoreApplication::translate("wp::cleancheck", "Unpainted");
    }
    return {};
}

QVector<Finding> checkDrawing(const Drawing &drawing, const PaletteList &palettes, const Settings &s)
{
    QVector<Finding> out;
    const ArtContent &line = drawing.layer(ArtLayer::Line);
    if (s.gaps || s.specks)
        vectorFindings(line, s, &out);
    // Painted pixels of the line art.
    if (!line.bitmap.isNull() && (s.gaps || s.specks)) {
        const Shot shot = shoot(drawing, { ArtLayer::Line }, [](QPainter &p, const ArtContent &art) {
            if (!art.bitmap.isNull())
                p.drawImage(art.bitmap.bounds(), art.bitmap.image());
        });
        if (!shot.image.isNull()) {
            Mask ink = maskOf(shot.image, 64);
            const double speck = s.speck * shot.scale;
            pieces(
                ink.w, ink.h, [&](int i) { return ink.set[i] != 0; },
                [&](const std::vector<int> &piece, const QRect &box) {
                    if (std::max(box.width(), box.height()) > std::max(1.0, speck))
                        return;
                    if (s.specks) {
                        Finding f;
                        f.kind = Kind::Speck;
                        f.bitmap = true;
                        f.safe = true;
                        // A soft edge round it goes with it.
                        f.box = QRectF(shot.toDrawing(box.left() - 1, box.top() - 1),
                            shot.toDrawing(box.right() + 2, box.bottom() + 2));
                        out << f;
                    }
                    for (int i : piece)
                        ink.set[i] = 0;
                });
            if (s.gaps)
                bitmapGaps(
                    ink, s.gap, [&](int x, int y) { return shot.toDrawing(x + 0.5, y + 0.5); }, s.gap * shot.scale, &out);
        }
    }
    if (s.holes && hasPaint(drawing)) {
        const Shot shot = composite(drawing, palettes);
        if (!shot.image.isNull())
            eachHole(shot.image, [&](const std::vector<int> &, const QRect &box) {
                Finding f;
                f.kind = Kind::Hole;
                f.box = QRectF(shot.toDrawing(box.left(), box.top()), shot.toDrawing(box.right() + 1, box.bottom() + 1));
                f.safe = std::max(f.box.width(), f.box.height()) <= s.hole;
                out << f;
            });
    }
    return out;
}

QVector<Cel> cels(const Scene &scene, Uid only)
{
    QVector<Cel> out;
    for (const Layer *l : scene.drawingLayers()) {
        if (only && l->uid != only)
            continue;
        if (!only && !l->visible)
            continue;
        QSet<QString> seen;
        for (int f = 0; f < l->exposure.size() && f < scene.frameCount; ++f) {
            const QString &name = l->exposure[f];
            if (!name.isEmpty() && !seen.contains(name) && l->findDrawing(name)) {
                seen.insert(name);
                out.append({ l->uid, name, f });
            }
        }
    }
    return out;
}

QVector<Finding> checkCel(const Scene &scene, const Cel &cel, const Settings &settings)
{
    const Layer *l = scene.findLayer(cel.layer);
    const Drawing *d = l ? l->findDrawing(cel.drawing) : nullptr;
    if (!d)
        return {};
    auto out = checkDrawing(*d, scene.palettes, settings);
    for (Finding &f : out) {
        f.layer = cel.layer;
        f.drawing = cel.drawing;
        f.frame = cel.frame;
    }
    return out;
}

QVector<Finding> check(const Scene &scene, const Settings &settings, Uid layer)
{
    QVector<Finding> out;
    for (const Cel &cel : cels(scene, layer))
        out += checkCel(scene, cel, settings);
    return out;
}

int repair(Document &doc, const QVector<Finding> &findings)
{
    std::map<std::pair<Uid, QString>, QVector<Finding>> byCel;
    for (const Finding &f : findings)
        if (f.safe)
            byCel[{ f.layer, f.drawing }] << f;
    int done = 0;
    bool open = false;
    for (const auto &[key, list] : byCel) {
        const Layer *l = doc.layer(key.first);
        const Drawing *now = l ? l->findDrawing(key.second) : nullptr;
        if (!now || l->isEffectivelyLocked())
            continue;
        Drawing d = *now;
        int here = 0;
        for (const Finding &f : list) {
            const bool ok = f.kind == Kind::Gap   ? closeGap(d, f)
                          : f.kind == Kind::Speck ? removeSpeck(d, f)
                                                  : paintHole(d, doc.scene().palettes, f);
            here += ok;
        }
        if (!here)
            continue;
        if (!std::exchange(open, true))
            doc.beginMacro(QCoreApplication::translate("wp::cleancheck", "Clean-up Repair"));
        doc.setDrawing(key.first, d, QCoreApplication::translate("wp::cleancheck", "Clean-up Repair"));
        done += here;
    }
    if (open)
        doc.endMacro();
    return done;
}

} // namespace wp::cleancheck
