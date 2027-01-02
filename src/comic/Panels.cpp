#include "comic/Panels.h"

#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace wp::comic {

namespace {

    QString words(const char *text) { return QCoreApplication::translate("wp::Comic", text); }
    constexpr double kSmallest = 400; // A panel of 20 x 20

    double dot(const QPointF &a, const QPointF &b) { return a.x() * b.x() + a.y() * b.y(); }
    double length(const QPointF &p) { return std::hypot(p.x(), p.y()); }
    QPointF unit(const QPointF &p)
    {
        const double l = length(p);
        return l > 1e-9 ? p / l : QPointF();
    }
    // Out of a clockwise (on screen) polygon, across side i.
    QPointF outward(const QPolygonF &p, int i)
    {
        const QPointF d = unit(p[(i + 1) % p.size()] - p[i]);
        return { d.y(), -d.x() };
    }

    QPointF meet(const QPointF &a, const QPointF &da, const QPointF &b, const QPointF &db, const QPointF &otherwise)
    {
        const double cross = da.x() * db.y() - da.y() * db.x();
        if (std::abs(cross) < 1e-6)
            return otherwise;
        const double t = ((b.x() - a.x()) * db.y() - (b.y() - a.y()) * db.x()) / cross;
        return a + da * t;
    }

    // Every side moved inwards.
    QPolygonF inset(const QPolygonF &p, double by)
    {
        const int n = p.size();
        if (n < 3 || by == 0)
            return p;
        QPolygonF out(n);
        for (int i = 0; i < n; ++i) {
            const int before = (i + n - 1) % n;
            const QPointF a = p[before] - outward(p, before) * by, da = p[i] - p[before];
            const QPointF b = p[i] - outward(p, i) * by, db = p[(i + 1) % n] - p[i];
            out[i] = meet(a, da, b, db, b);
        }
        return out;
    }

    QPolygonF rounded(const QPolygonF &p, double radius)
    {
        const int n = p.size();
        if (radius <= 0.5 || n < 3)
            return p;
        QPolygonF out;
        for (int i = 0; i < n; ++i) {
            const QPointF at = p[i], from = p[(i + n - 1) % n], to = p[(i + 1) % n];
            const double cut = std::min({ radius, length(from - at) / 2, length(to - at) / 2 });
            const QPointF a = at + unit(from - at) * cut, b = at + unit(to - at) * cut;
            for (int s = 0; s <= 8; ++s) {
                const double t = s / 8.0;
                out << a * ((1 - t) * (1 - t)) + at * (2 * t * (1 - t)) + b * (t * t);
            }
        }
        return out;
    }

    // The slow waver of a line drawn by hand, closing on itself.
    double waver(double along, double total, int seed, int which)
    {
        double sum = 0;
        for (int k = 0; k < 3; ++k) {
            const double turns = std::max(1.0, std::round(total / (330.0 / (k * 1.6 + 1))));
            const double phase = std::fmod(double(seed) * 2.399963 * (k + 1) + which * 1.3, 2 * std::numbers::pi);
            sum += std::sin(2 * std::numbers::pi * turns * along / total + phase) / (2 * k + 1.6);
        }
        return sum;
    }

    QPolygonF unsteady(const QPolygonF &p, const Frame &f)
    {
        double total = 0;
        for (int i = 0; i < p.size(); ++i)
            total += length(p[(i + 1) % p.size()] - p[i]);
        if (total < 1)
            return p;
        const double amount = f.hand * std::clamp(f.line * 0.35, 1.5, 5.0);
        QPolygonF out;
        double along = 0;
        for (int i = 0; i < p.size(); ++i) {
            const QPointF a = p[i], b = p[(i + 1) % p.size()];
            const double l = length(b - a);
            const QPointF across(unit(b - a).y(), -unit(b - a).x());
            const int steps = std::max(1, int(l / 10));
            for (int s = 0; s < steps; ++s) {
                const double at = along + l * s / steps;
                out << a + (b - a) * (double(s) / steps) + across * (waver(at, total, f.seed, 0) * amount);
            }
            along += l;
        }
        return out;
    }

    // The half of `p` where dot(x, normal) >= limit.
    QPolygonF half(const QPolygonF &p, const QPointF &normal, double limit)
    {
        QPolygonF out;
        for (int i = 0; i < p.size(); ++i) {
            const QPointF a = p[i], b = p[(i + 1) % p.size()];
            const double da = dot(a, normal) - limit, db = dot(b, normal) - limit;
            if (da >= 0)
                out << a;
            if ((da > 0 && db < 0) || (da < 0 && db > 0))
                out << a + (b - a) * (da / (da - db));
        }
        return out;
    }

    QPointF centre(const QPolygonF &p) { return p.boundingRect().center(); }

    Drawing borderOf(const Frame &f, const QString &name)
    {
        Drawing d;
        d.name = name;
        if (f.line <= 0)
            return d;
        const QPolygonF shape = outline(f);
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Pencil;
        s.closed = true;
        s.smooth = false;
        s.cap = Qt::FlatCap;
        s.join = Qt::MiterJoin;
        s.color = freeColor(f.colour);
        s.width = float(f.line);
        // Drawn by hand the line is not equally thick all round.
        s.minWidth = f.hand > 0 ? 0.0f : float(f.line);
        double total = 0;
        for (int i = 0; i < shape.size(); ++i)
            total += length(shape[(i + 1) % shape.size()] - shape[i]);
        double along = 0;
        for (int i = 0; i < shape.size(); ++i) {
            StrokePoint pt;
            pt.pos = shape[i];
            if (f.hand > 0)
                pt.pressure = float(std::clamp(0.85 + 0.15 * f.hand * waver(along, total, f.seed, 3), 0.6, 1.0));
            s.points << pt;
            along += length(shape[(i + 1) % shape.size()] - shape[i]);
        }
        d.layer(ArtLayer::Line).strokes << s;
        return d;
    }

    // The inside of the frame and the ink of its line: nothing drawn in the
    // folder shows outside the line, and the line itself is whole.
    LayerMask maskOf(const Frame &f)
    {
        const QPolygonF shape = outline(f);
        const double pen = f.line;
        const QRect box = shape.boundingRect().adjusted(-pen - 2, -pen - 2, pen + 2, pen + 2).toAlignedRect();
        LayerMask mask;
        mask.outsideVisible = false;
        QImage img(box.size(), QImage::Format_ARGB32_Premultiplied);
        if (img.isNull())
            return mask;
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            p.translate(-box.topLeft());
            QPainterPath path;
            path.addPolygon(shape);
            path.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawPath(path);
            if (f.line > 0) {
                Frame white = f;
                white.colour = Qt::white;
                Renderer::drawDrawing(p, borderOf(white, {}), PaletteList());
            }
        }
        mask.art.bitmap.setImage(img);
        mask.art.bitmap.origin = box.topLeft();
        return mask;
    }

    bool isBorder(const Layer &l) { return l.comic.contains(QStringLiteral("panelBorder")); }

    Layer *borderLayer(const Layer &folder)
    {
        for (const auto &c : folder.children)
            if (isBorder(*c))
                return c.get();
        return nullptr;
    }

    std::unique_ptr<Layer> celLayer(const Document &doc, const QString &name, ArtMode mode)
    {
        auto l = std::make_unique<Layer>(LayerType::Drawing, name);
        l->uid = newUid();
        l->artMode.fill(mode);
        Drawing d;
        d.name = QStringLiteral("1");
        l->drawings[d.name] = d;
        l->resizeExposure(doc.scene().frameCount);
        for (QString &cell : l->exposure)
            cell = d.name;
        l->followLength = true;
        return l;
    }

    QString freeName(const Document &doc)
    {
        int n = int(panels(doc).size()) + 1;
        const auto taken = [&doc](const QString &name) {
            const auto all = doc.scene().layersInOrder();
            return std::any_of(all.begin(), all.end(), [&name](const Layer *l) { return l->name == name; });
        };
        while (taken(words("Panel %1").arg(n)))
            ++n;
        return words("Panel %1").arg(n);
    }

    std::unique_ptr<Layer> folderFor(const Document &doc, const Frame &frame, const QString &name)
    {
        auto folder = std::make_unique<Layer>(LayerType::Group, name);
        folder->uid = newUid();
        folder->blend = BlendMode::PassThrough;
        folder->comic = { { QStringLiteral("panel"), frame.toJson() } };
        folder->mask = maskOf(frame);
        folder->resizeExposure(doc.scene().frameCount);
        auto border = celLayer(doc, words("Border"), ArtMode::Vector);
        border->comic = { { QStringLiteral("panelBorder"), true } };
        border->drawings.at(QStringLiteral("1")) = borderOf(frame, QStringLiteral("1"));
        folder->addChild(std::move(border));
        return folder;
    }

    // In front of everything but the words, which go over the panels.
    int frontIndex(const Document &doc)
    {
        const Layer *root = doc.rootLayer();
        const QString lettering = QCoreApplication::translate("wp::Lettering", "Lettering");
        int i = 0;
        while (i < int(root->children.size()) && root->children[size_t(i)]->name.startsWith(lettering))
            ++i;
        return i;
    }

} // namespace

Frame Frame::rect(const QRectF &box)
{
    Frame f;
    const QRectF r = box.normalized();
    f.corners = QPolygonF({ r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() });
    return f;
}

QJsonObject Frame::toJson() const
{
    QJsonArray points;
    for (const QPointF &p : corners)
        points << p.x() << p.y();
    return { { "points", points }, { "line", line }, { "round", round }, { "hand", hand }, { "seed", seed },
        { "colour", colour.name(QColor::HexArgb) } };
}

std::optional<Frame> Frame::fromJson(const QJsonObject &o)
{
    const QJsonArray points = o.value("points").toArray();
    if (points.size() < 6 || points.size() > 512 || points.size() % 2)
        return std::nullopt;
    Frame f;
    for (int i = 0; i < points.size(); i += 2) {
        const double x = points[i].toDouble(), y = points[i + 1].toDouble();
        if (!(std::abs(x) < 1e6 && std::abs(y) < 1e6))
            return std::nullopt;
        f.corners << QPointF(x, y);
    }
    f.line = std::clamp(o.value("line").toDouble(8), 0.0, 200.0);
    f.round = std::clamp(o.value("round").toDouble(), 0.0, 5000.0);
    f.hand = std::clamp(o.value("hand").toDouble(), 0.0, 1.0);
    f.seed = o.value("seed").toInt(1);
    const QColor colour(o.value("colour").toString());
    f.colour = colour.isValid() ? colour : QColor(Qt::black);
    return f;
}

double Gaps::along(const QPointF &direction) const
{
    const QPointF d = unit(direction);
    // A line running down parts panels that are side by side.
    return std::hypot(d.y() * across, d.x() * down);
}

double area(const QPolygonF &p)
{
    double sum = 0;
    for (int i = 0; i < p.size(); ++i) {
        const QPointF a = p[i], b = p[(i + 1) % p.size()];
        sum += a.x() * b.y() - b.x() * a.y();
    }
    return sum / 2;
}

QPolygonF tidy(const QPolygonF &p)
{
    QPolygonF out = p;
    for (int i = 0; out.size() > 3 && i < out.size();) {
        const QPointF a = out[(i + out.size() - 1) % out.size()], b = out[i], c = out[(i + 1) % out.size()];
        const QPointF ab = b - a, bc = c - b;
        const double bend = std::abs(ab.x() * bc.y() - ab.y() * bc.x());
        if (length(ab) < 0.5 || (length(bc) > 0.5 && bend < 0.002 * length(ab) * length(bc) && dot(ab, bc) > 0))
            out.removeAt(i);
        else
            ++i;
    }
    if (area(out) < 0)
        std::reverse(out.begin(), out.end());
    return out;
}

QVector<Frame> split(const Frame &frame, const QPointF &a, const QPointF &b, const Gaps &gaps)
{
    const QPointF d = unit(b - a);
    if (d.isNull())
        return {};
    // The normal points down, or right for an upright line: the first half is the other one.
    QPointF n(-d.y(), d.x());
    if (std::abs(n.y()) > std::abs(n.x()) * 0.6 ? n.y() < 0 : n.x() < 0)
        n = -n;
    const double c = dot(a, n), g = gaps.along(d) / 2;
    Frame first = frame, second = frame;
    first.corners = tidy(half(frame.corners, -n, -(c - g)));
    second.corners = tidy(half(frame.corners, n, c + g));
    if (first.corners.size() < 3 || second.corners.size() < 3 || area(first.corners) < kSmallest
        || area(second.corners) < kSmallest)
        return {};
    second.seed = frame.seed + 7;
    return { first, second };
}

Frame joined(const Frame &a, const Frame &b)
{
    // The convex outline around both.
    QVector<QPointF> points = a.corners + b.corners;
    std::sort(points.begin(), points.end(),
        [](const QPointF &l, const QPointF &r) { return l.x() < r.x() || (l.x() == r.x() && l.y() < r.y()); });
    QVector<QPointF> hull;
    const auto turns = [](const QPointF &o, const QPointF &p, const QPointF &q) {
        return (p.x() - o.x()) * (q.y() - o.y()) - (p.y() - o.y()) * (q.x() - o.x());
    };
    for (int pass = 0; pass < 2; ++pass) {
        const int base = hull.size();
        for (const QPointF &p : std::as_const(points)) {
            while (hull.size() >= base + 2 && turns(hull[hull.size() - 2], hull.last(), p) <= 0)
                hull.removeLast();
            hull << p;
        }
        hull.removeLast();
        std::reverse(points.begin(), points.end());
    }
    Frame f = a;
    f.corners = tidy(QPolygonF(hull));
    return f;
}

bool crosses(const Frame &frame, const QPointF &a, const QPointF &b)
{
    if (frame.contains(a) || frame.contains(b))
        return false;
    int met = 0;
    const QPolygonF &p = frame.corners;
    for (int i = 0; i < p.size(); ++i)
        if (QLineF(a, b).intersects(QLineF(p[i], p[(i + 1) % p.size()]), nullptr) == QLineF::BoundedIntersection)
            ++met;
    return met >= 2;
}

QVector<Frame> moveEdge(const QVector<Frame> &frames, int which, int edge, double by, double reach)
{
    struct Side {
        int frame, edge;
    };
    const auto size = [&frames](int f) { return int(frames[f].corners.size()); };
    // Two sides face each other across a gap.
    const auto faces = [&](const Side &a, const Side &b) {
        const QPolygonF &p = frames[a.frame].corners, &q = frames[b.frame].corners;
        const QPointF n = outward(p, a.edge);
        if (dot(n, outward(q, b.edge)) > -0.995)
            return false;
        const QPointF a0 = p[a.edge], a1 = p[(a.edge + 1) % p.size()];
        const QPointF b0 = q[b.edge], b1 = q[(b.edge + 1) % q.size()];
        const double gap = dot((b0 + b1) / 2 - a0, n);
        if (gap < -1 || gap > reach)
            return false;
        const QPointF d = unit(a1 - a0);
        const double lo = std::min(dot(b0 - a0, d), dot(b1 - a0, d)), hi = std::max(dot(b0 - a0, d), dot(b1 - a0, d));
        return std::min(hi, length(a1 - a0)) - std::max(lo, 0.0) > 1;
    };
    QVector<Side> moving { { which, edge } };
    const QPointF normal = outward(frames[which].corners, edge);
    for (int i = 0; i < moving.size(); ++i)
        for (int f = 0; f < frames.size(); ++f) {
            if (std::any_of(moving.begin(), moving.end(), [f](const Side &s) { return s.frame == f; }))
                continue;
            for (int e = 0; e < size(f); ++e)
                if (faces(moving[i], { f, e })) {
                    moving << Side { f, e };
                    break;
                }
        }
    QVector<Frame> out = frames;
    for (const Side &s : std::as_const(moving)) {
        const QPolygonF &p = frames[s.frame].corners;
        const int n = p.size(), i = s.edge, j = (i + 1) % n;
        const QPointF shift = normal * by, dir = p[j] - p[i];
        QPolygonF q = p;
        // The neighbouring sides keep their direction.
        q[i] = meet(p[(i + n - 1) % n], p[i] - p[(i + n - 1) % n], p[i] + shift, dir, p[i] + shift);
        q[j] = meet(p[(j + 1) % n], p[j] - p[(j + 1) % n], p[i] + shift, dir, p[j] + shift);
        if (area(q) < kSmallest || dot(q[j] - q[i], dir) <= 0 || dot(q[i] - p[(i + n - 1) % n], p[i] - p[(i + n - 1) % n]) <= 0
            || dot(q[j] - p[(j + 1) % n], p[j] - p[(j + 1) % n]) <= 0)
            return frames; // As far as it goes
        out[s.frame].corners = q;
    }
    return out;
}

QVector<Frame> moveCorner(const QVector<Frame> &frames, int which, int corner, const QPointF &to, double reach)
{
    const QPointF from = frames[which].corners[corner], by = to - from;
    QVector<Frame> out = frames;
    out[which].corners[corner] = to;
    for (int f = 0; f < frames.size(); ++f) {
        if (f == which)
            continue;
        for (int i = 0; i < frames[f].corners.size(); ++i)
            if (length(frames[f].corners[i] - from) <= reach)
                out[f].corners[i] += by;
    }
    for (int f = 0; f < out.size(); ++f)
        if (area(out[f].corners) < kSmallest)
            return frames;
    return out;
}

QPolygonF outline(const Frame &f)
{
    const double in = f.line > 0 ? f.line / 2 : 0.0;
    QPolygonF p = rounded(inset(f.corners, in), f.round > 0 ? std::max(0.0, f.round - in) : 0);
    return f.hand > 0 ? unsteady(p, f) : p;
}

std::optional<Frame> frameOf(const Layer &layer)
{
    if (layer.type != LayerType::Group)
        return std::nullopt;
    const QJsonValue v = layer.comic.value(QStringLiteral("panel"));
    return v.isObject() ? Frame::fromJson(v.toObject()) : std::nullopt;
}

QVector<Panel> panels(const Document &doc)
{
    QVector<Panel> out;
    for (const Layer *l : doc.scene().layersInOrder())
        if (const auto f = frameOf(*l))
            out << Panel { l->uid, *f };
    return out;
}

Uid panelAround(const Document &doc, Uid layer)
{
    for (const Layer *l = doc.layer(layer); l; l = l->parent)
        if (frameOf(*l))
            return l->uid;
    return 0;
}

Uid panelAt(const Document &doc, const QPointF &stage)
{
    for (const Panel &p : panels(doc)) {
        const Layer *l = doc.layer(p.layer);
        if (l && l->isEffectivelyVisible() && p.frame.contains(l->worldTransform(doc.currentFrame()).inverted().map(stage)))
            return p.layer;
    }
    return 0;
}

Uid drawingLayerOf(const Document &doc, Uid panel)
{
    const Layer *folder = doc.layer(panel);
    if (!folder)
        return 0;
    for (const auto &c : folder->children)
        if (c->isDrawingLayer() && !isBorder(*c))
            return c->uid;
    return 0;
}

Uid addPanel(Document &doc, const Frame &frame)
{
    auto folder = folderFor(doc, frame, freeName(doc));
    auto art = celLayer(doc, doc.scene().uniqueLayerName(words("Art")), ArtMode::Bitmap);
    const Uid artUid = art->uid;
    folder->addChild(std::move(art));
    Layer *added = doc.insertLayer(std::move(folder), doc.rootLayer()->uid, frontIndex(doc), words("Add Panel"));
    if (!added)
        return 0;
    const Uid uid = added->uid;
    doc.setCurrentLayer(artUid);
    return uid;
}

void setFrames(Document &doc, const QVector<Panel> &changed, const QString &text)
{
    doc.beginMacro(text);
    for (const Panel &p : changed) {
        const Layer *folder = doc.layer(p.layer);
        if (!folder)
            continue;
        doc.modifyLayer(p.layer, text, [&p](Layer &l) {
            l.comic.insert(QStringLiteral("panel"), p.frame.toJson());
            const bool enabled = !l.mask || l.mask->enabled;
            l.mask = maskOf(p.frame);
            l.mask->enabled = enabled;
        });
        if (const Layer *border = borderLayer(*doc.layer(p.layer)))
            for (const auto &[name, drawing] : border->drawings) {
                Drawing made = borderOf(p.frame, name);
                doc.setDrawing(border->uid, made, text);
            }
    }
    doc.endMacro();
}

void setFrame(Document &doc, Uid panel, const Frame &frame, const QString &text)
{
    setFrames(doc, { { panel, frame } }, text);
}

Uid cut(Document &doc, Uid panel, const QPointF &a, const QPointF &b, const Gaps &gaps)
{
    const Layer *folder = doc.layer(panel);
    const auto frame = folder ? frameOf(*folder) : std::nullopt;
    if (!frame || folder->isEffectivelyLocked())
        return 0;
    const auto halves = split(*frame, a, b, gaps);
    if (halves.size() != 2)
        return 0;
    const Uid parent = folder->parent->uid;
    const int index = folder->indexInParent();
    auto other = folderFor(doc, halves[1], freeName(doc));
    auto art = celLayer(doc, doc.scene().uniqueLayerName(words("Art")), ArtMode::Bitmap);
    other->addChild(std::move(art));
    doc.beginMacro(words("Cut Panel"));
    setFrame(doc, panel, halves[0], words("Cut Panel"));
    Layer *added = doc.insertLayer(std::move(other), parent, index, words("Cut Panel"));
    const Uid uid = added ? added->uid : 0;
    doc.endMacro();
    return uid;
}

QVector<Uid> cutAlong(Document &doc, const QPointF &a, const QPointF &b, const Gaps &gaps)
{
    QVector<Panel> hit;
    for (const Panel &p : panels(doc))
        if (crosses(p.frame, a, b))
            hit << p;
    if (hit.isEmpty())
        if (const Uid uid = panelAt(doc, (a + b) / 2))
            hit << Panel { uid, *frameOf(*doc.layer(uid)) };
    QVector<Uid> out;
    if (hit.isEmpty())
        return out;
    doc.beginMacro(words("Cut Panel"));
    for (const Panel &p : std::as_const(hit))
        if (const Uid made = cut(doc, p.layer, a, b, gaps))
            out << made;
    doc.endMacro();
    return out;
}

bool join(Document &doc, Uid panel, Uid other)
{
    const Layer *a = doc.layer(panel), *b = doc.layer(other);
    const auto fa = a ? frameOf(*a) : std::nullopt, fb = b ? frameOf(*b) : std::nullopt;
    if (!fa || !fb || a == b || a->isEffectivelyLocked() || b->isEffectivelyLocked())
        return false;
    QVector<Uid> content;
    for (const auto &c : b->children)
        if (!isBorder(*c)) {
            // An empty layer to draw on has no reason to come along.
            const bool empty = c->isDrawingLayer()
                && std::all_of(c->drawings.begin(), c->drawings.end(), [](const auto &d) { return d.second.isEmpty(); });
            if (!empty)
                content << c->uid;
        }
    doc.beginMacro(words("Join Panels"));
    setFrame(doc, panel, joined(*fa, *fb), words("Join Panels"));
    // Behind the border, in front of what was there.
    int at = 1;
    for (Uid uid : std::as_const(content))
        doc.moveLayer(uid, panel, at++);
    doc.removeLayer(other);
    doc.endMacro();
    return true;
}

QVector<Layout> layouts()
{
    return {
        { "one", words("One panel"), false },
        { "two", words("Two rows"), false },
        { "three", words("Three rows"), false },
        { "four", words("Four panels"), false },
        { "top-wide", words("Wide above two"), false },
        { "bottom-wide", words("Two above wide"), false },
        { "six", words("Six panels"), false },
        { "slant", words("Slanted action"), false },
        { "strip-even", words("Strip: even"), true },
        { "strip-beats", words("Strip: tall and short"), true },
        { "strip-pairs", words("Strip: with pairs"), true },
    };
}

QVector<Frame> layoutFrames(const QString &id, const QRectF &page, const Gaps &gaps, const Frame &look)
{
    struct Row {
        double height; // Share of the page
        QVector<double> columns; // Shares of the row
        double slant = 0; // Lean of the cuts below and between, as a share of the height
        double inset = 0; // Narrower than the page, as a share of its width
    };
    QVector<Row> rows;
    const auto even = [&rows](int n, int columns) {
        for (int i = 0; i < n; ++i)
            rows << Row { 1, QVector<double>(columns, 1.0) };
    };
    if (id == "one")
        even(1, 1);
    else if (id == "two")
        even(2, 1);
    else if (id == "three")
        even(3, 1);
    else if (id == "four")
        even(2, 2);
    else if (id == "six")
        even(3, 2);
    else if (id == "top-wide")
        rows = { { 1.2, { 1 } }, { 1, { 1, 1 } } };
    else if (id == "bottom-wide")
        rows = { { 1, { 1, 1 } }, { 1.2, { 1 } } };
    else if (id == "slant")
        rows = { { 1, { 1.3, 1 }, 0.05 }, { 1.2, { 1 }, -0.05 }, { 1, { 1, 1.4 } } };
    else if (id == "strip-even")
        even(5, 1);
    else if (id == "strip-beats")
        rows = { { 1.6, { 1 } }, { 0.8, { 1 }, 0, 0.08 }, { 2.2, { 1 } }, { 0.8, { 1 }, 0, 0.08 }, { 1.4, { 1 } } };
    else if (id == "strip-pairs")
        rows = { { 1.4, { 1 } }, { 1, { 1, 1 } }, { 1.6, { 1 } }, { 1, { 1.4, 1 } }, { 1.4, { 1 } } };
    else
        return {};

    double total = 0;
    for (const Row &r : std::as_const(rows))
        total += r.height;
    const auto whole = [&look](const QRectF &r) {
        Frame f = look;
        f.corners = Frame::rect(r).corners;
        return f;
    };
    QVector<Frame> out;
    // Rows are cut off the page one by one, then each row into its columns.
    Frame rest = whole(page);
    double sum = 0;
    for (int i = 0; i < rows.size(); ++i) {
        const Row &r = rows[i];
        sum += r.height;
        Frame row = rest;
        if (i + 1 < rows.size()) {
            const double y = page.top() + page.height() * sum / total;
            const double lean = r.slant * page.height() / 2;
            const auto halves = split(rest, { page.left(), y - lean }, { page.right(), y + lean }, gaps);
            if (halves.size() != 2)
                break;
            row = halves[0];
            rest = halves[1];
        }
        if (r.inset > 0) {
            const QRectF b = row.bounds();
            row.corners = Frame::rect(b.adjusted(b.width() * r.inset, 0, -b.width() * r.inset, 0)).corners;
        }
        double width = 0, done = 0;
        for (double c : r.columns)
            width += c;
        for (int c = 0; c + 1 < r.columns.size(); ++c) {
            done += r.columns[c];
            const double x = page.left() + page.width() * done / width;
            const double lean = r.slant * page.height() / 2;
            const auto halves = split(row, { x + lean, page.top() }, { x - lean, page.bottom() }, gaps);
            if (halves.size() != 2)
                break;
            out << halves[0];
            row = halves[1];
        }
        out << row;
    }
    for (int i = 0; i < out.size(); ++i)
        out[i].seed = look.seed + i * 7;
    return out;
}

QVector<Uid> applyLayout(Document &doc, const QString &id, const QRectF &page, const Gaps &gaps, const Frame &look)
{
    const auto frames = layoutFrames(id, page, gaps, look);
    QVector<Uid> out;
    if (frames.isEmpty())
        return out;
    doc.beginMacro(words("Panel Layout"));
    // The last first, so that the first panel is the top one in the list.
    for (int i = int(frames.size()) - 1; i >= 0; --i)
        if (const Uid uid = addPanel(doc, frames[i]))
            out.prepend(uid);
    doc.endMacro();
    if (!out.isEmpty())
        doc.setCurrentLayer(drawingLayerOf(doc, out.first()));
    return out;
}

} // namespace wp::comic
