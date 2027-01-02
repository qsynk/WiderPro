#include "comic/EffectLines.h"

#include "core/Document.h"
#include "core/Scene.h"

#include <QCoreApplication>
#include <QLineF>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <random>

namespace wp::comic {

namespace {

    QString words(const char *text) { return QCoreApplication::translate("wp::Comic", text); }
    constexpr double kPi = std::numbers::pi;
    constexpr int kParts = 8;

    // The standard generator is the same everywhere; its distributions are not.
    struct Random {
        std::mt19937 rng;
        double operator()() { return rng() / 4294967296.0; }
    };

    // How far from the centre the clear area ends in direction `dir`.
    double clearTo(const EffectLines &e, const QPointF &dir)
    {
        const double rx = std::max(1.0, e.place.b.x()), ry = std::max(1.0, e.place.b.y());
        if (e.settings.box)
            return std::min(rx / std::max(1e-9, std::abs(dir.x())), ry / std::max(1e-9, std::abs(dir.y())));
        return 1.0 / std::hypot(dir.x() / rx, dir.y() / ry);
    }

    double reachOf(const EffectLines &e, const QRectF &frame)
    {
        double reach = 0;
        for (const QPointF &c : { frame.topLeft(), frame.topRight(), frame.bottomLeft(), frame.bottomRight() })
            reach = std::max(reach, QLineF(e.place.a, c).length());
        return std::max(reach, std::max({ e.place.b.x(), e.place.b.y(), 1.0 }) * 1.2) * 1.02;
    }

} // namespace

QPointF EffectLine::at(double t) const
{
    if (!bent)
        return from + (to - from) * t;
    return from * ((1 - t) * (1 - t)) + control * (2 * t * (1 - t)) + to * (t * t);
}

QJsonObject EffectLines::toJson() const
{
    const LineSettings &s = settings;
    return { { "focus", focus }, { "count", s.count }, { "length", s.length }, { "variation", s.variation },
        { "thickness", s.thickness }, { "gap", s.gap }, { "seed", double(s.seed) }, { "taper", s.taper },
        { "bundle", s.bundle }, { "box", s.box }, { "flash", s.flash }, { "rain", s.rain }, { "ax", place.a.x() },
        { "ay", place.a.y() }, { "bx", place.b.x() }, { "by", place.b.y() }, { "half", place.halfWidth },
        { "bend", place.bend }, { "colour", QString::number(colour) } };
}

std::optional<EffectLines> EffectLines::fromJson(const QJsonObject &o)
{
    if (!o.contains("focus"))
        return std::nullopt;
    const auto number = [&o](const char *key, double low, double high, double otherwise) {
        const double v = o.value(QLatin1String(key)).toDouble(otherwise);
        return v >= low && v <= high ? v : otherwise;
    };
    EffectLines e;
    e.focus = o.value("focus").toBool();
    LineSettings &s = e.settings;
    s.count = int(number("count", 1, 2000, s.count));
    s.length = number("length", 0.02, 1, s.length);
    s.variation = number("variation", 0, 1, s.variation);
    s.thickness = number("thickness", 0.1, 500, s.thickness);
    s.gap = number("gap", 0, 0.95, s.gap);
    s.seed = unsigned(number("seed", 0, 4e9, 1));
    s.taper = number("taper", 0, 1, s.taper);
    s.bundle = int(number("bundle", 1, 50, 1));
    s.box = o.value("box").toBool();
    s.flash = o.value("flash").toBool();
    s.rain = o.value("rain").toBool();
    e.place.a = { number("ax", -1e6, 1e6, 0), number("ay", -1e6, 1e6, 0) };
    e.place.b = { number("bx", -1e6, 1e6, 100), number("by", -1e6, 1e6, 100) };
    e.place.halfWidth = number("half", 0, 1e6, 100);
    e.place.bend = number("bend", -1e6, 1e6, 0);
    e.colour = ColorId(o.value("colour").toString().toULongLong());
    return e;
}

QVector<EffectLine> effectLines(const EffectLines &e, const QRectF &frame)
{
    QVector<EffectLine> out;
    const LineSettings &s = e.settings;
    if (e.focus && s.flash)
        return out;
    Random random { std::mt19937(s.seed) };
    const int n = std::clamp(s.count, 1, 2000);
    const double vary = std::clamp(s.variation, 0.0, 1.0);
    const double length = std::clamp(s.length, 0.02, 1.0);
    const int bundle = std::clamp(s.bundle, 1, n);
    const int bundles = (n + bundle - 1) / bundle;

    if (e.focus) {
        const double reach = reachOf(e, frame);
        double centre = 0;
        for (int i = 0; i < n; ++i) {
            double angle;
            if (bundle == 1) {
                angle = 2 * kPi * (i + (random() - 0.5) * (0.4 + vary)) / n;
            } else {
                if (i % bundle == 0)
                    centre = 2 * kPi * (i / bundle + (random() - 0.5) * (0.4 + vary)) / bundles;
                angle = centre + (random() - 0.5) * kPi / bundles * 0.9;
            }
            const QPointF dir(std::cos(angle), std::sin(angle));
            const double inner = clearTo(e, dir);
            const double room = std::max(0.0, reach - inner);
            const double tip = inner + room * ((1 - length) + vary * 0.35 * random() * length);
            EffectLine l;
            l.from = e.place.a + dir * reach;
            l.to = e.place.a + dir * std::min(tip, reach - 1);
            l.width = s.thickness * (1 - vary * 0.8 * random());
            out.push_back(l);
        }
        return out;
    }

    const QPointF axis = e.place.b - e.place.a;
    const double span = std::hypot(axis.x(), axis.y());
    if (span < 1)
        return out;
    const QPointF u = axis / span, v(-u.y(), u.x());
    // The middle of the band: a straight line, or one pushed aside.
    const auto along = [&](double t, double across) {
        const QPointF p = e.place.a + axis * t + v * (e.place.bend * 4 * t * (1 - t) / 2);
        const QPointF tangent = axis + v * (e.place.bend * 4 * (1 - 2 * t) / 2);
        const double l = std::max(1e-6, std::hypot(tangent.x(), tangent.y()));
        return p + QPointF(-tangent.y(), tangent.x()) / l * across;
    };
    const double gap = std::clamp(s.gap, 0.0, 0.95);
    double centre = 0;
    for (int i = 0; i < n; ++i) {
        // Evenly spread across the band, then shaken. Rain falls anywhere.
        double across;
        if (s.rain) {
            across = 2 * random() - 1;
        } else if (bundle == 1) {
            across = 2 * (i + 0.5 + (random() - 0.5) * (0.5 + vary)) / n - 1;
        } else {
            if (i % bundle == 0)
                centre = 2 * (i / bundle + 0.5 + (random() - 0.5) * (0.5 + vary)) / bundles - 1;
            across = centre + (random() - 0.5) / bundles * 1.1;
        }
        across = std::clamp(across, -1.0, 1.0);
        if (gap > 0)
            across = std::copysign(gap + std::abs(across) * (1 - gap), across);
        const double len = length * (s.rain ? 0.22 : 1.0) * (1 - vary * (s.rain ? 0.5 : 0.75) * random());
        const double start = (1 - len) * random();
        const double off = across * e.place.halfWidth;
        EffectLine l;
        l.from = along(start, off);
        l.to = along(start + len, off);
        if (e.place.bend != 0) {
            l.bent = true;
            // A curve through the middle point of this piece.
            l.control = along(start + len / 2, off) * 2 - (l.from + l.to) / 2;
        }
        l.width = s.thickness * (1 - vary * 0.75 * random());
        out.push_back(l);
    }
    return out;
}

double linePressure(const EffectLines &e, double t)
{
    // Focus lines are pointed at the inner end, speed lines at both.
    const double pointed = e.focus ? 1.0 - t : std::sin(kPi * std::pow(t, 0.75));
    return 1.0 - std::clamp(e.settings.taper, 0.0, 1.0) * (1.0 - pointed);
}

// Exact for straight lines, and far cheaper than the outline of a free stroke:
// the preview redraws all of them at every movement of a handle.
QPainterPath linePath(const EffectLines &e, const EffectLine &l)
{
    QPainterPath out;
    out.setFillRule(Qt::WindingFill);
    if (QLineF(l.from, l.to).length() <= 0)
        return out;
    QPolygonF shape(2 * (kParts + 1));
    for (int i = 0; i <= kParts; ++i) {
        const double t = double(i) / kParts;
        const QPointF at = l.at(t);
        const QPointF d = l.at(std::min(1.0, t + 0.01)) - l.at(std::max(0.0, t - 0.01));
        const double d1 = std::max(1e-9, std::hypot(d.x(), d.y()));
        const QPointF half = QPointF(-d.y(), d.x()) / d1 * (l.width / 2 * linePressure(e, t));
        shape[i] = at + half;
        shape[2 * kParts + 1 - i] = at - half;
    }
    out.addPolygon(shape);
    return out;
}

QPainterPath flashPath(const EffectLines &e, const QRectF &frame)
{
    const LineSettings &s = e.settings;
    Random random { std::mt19937(s.seed) };
    const double vary = std::clamp(s.variation, 0.0, 1.0), length = std::clamp(s.length, 0.02, 1.0);
    const int n = std::clamp(s.count, 3, 2000);
    const double reach = reachOf(e, frame);
    // The white middle: spikes of black reach in to the clear area.
    QPolygonF star;
    for (int i = 0; i < n; ++i) {
        for (int half = 0; half < 2; ++half) {
            const double angle = 2 * kPi * (i + half * 0.5 + (random() - 0.5) * 0.4 * vary) / n;
            const QPointF dir(std::cos(angle), std::sin(angle));
            const double inner = clearTo(e, dir);
            const double deep = inner * (1 + vary * 0.35 * random());
            const double valley = std::min(reach * 0.98, inner * (1.15 + length * (0.5 + vary * random())));
            star << e.place.a + dir * (half ? valley : deep);
        }
    }
    QPainterPath out;
    out.setFillRule(Qt::OddEvenFill);
    out.addEllipse(e.place.a, reach, reach);
    out.addPolygon(star);
    out.closeSubpath();
    return out;
}

QVector<QPainterPath> effectAreas(const EffectLines &e, const QRectF &frame)
{
    if (e.focus && e.settings.flash)
        return { flashPath(e, frame) };
    QVector<QPainterPath> out;
    for (const EffectLine &l : effectLines(e, frame))
        out << linePath(e, l);
    return out;
}

void addEffectArt(ArtContent &art, const EffectLines &e, const QRectF &frame, const QTransform &toLocal,
    double stagePerUnit)
{
    const double scale = std::max(1e-6, stagePerUnit);
    if (e.focus && e.settings.flash) {
        FillRegion fill;
        fill.uid = newUid();
        fill.path = toLocal.map(flashPath(e, frame));
        fill.color = e.colour;
        art.fills.push_back(fill);
        return;
    }
    for (const EffectLine &l : effectLines(e, frame)) {
        VectorStroke s;
        s.uid = newUid();
        s.type = StrokeType::Brush;
        s.color = e.colour;
        s.width = float(l.width / scale);
        s.minWidth = 0;
        s.smooth = false;
        for (int i = 0; i <= kParts; ++i) {
            const double t = double(i) / kParts;
            StrokePoint p;
            p.pos = toLocal.map(l.at(t));
            p.pressure = float(linePressure(e, t));
            s.points.push_back(p);
        }
        art.strokes.push_back(s);
    }
}

std::optional<EffectLines> effectLinesOf(const Layer &layer)
{
    const QJsonValue v = layer.comic.value(QStringLiteral("lines"));
    return v.isObject() ? EffectLines::fromJson(v.toObject()) : std::nullopt;
}

Uid addEffectLayer(Document &doc, const EffectLines &e)
{
    const Layer *current = doc.currentLayer();
    const Layer *parent = current && current->parent && !current->parent->isEffectivelyLocked() ? current->parent
                                                                                               : doc.rootLayer();
    const int index = current && current->parent == parent ? current->indexInParent() : 0;
    const QString name = e.focus ? words("Focus Lines") : words("Speed Lines");
    auto layer = std::make_unique<Layer>(LayerType::Drawing, doc.scene().uniqueLayerName(name));
    layer->uid = newUid();
    layer->artMode.fill(ArtMode::Vector);
    layer->comic = { { QStringLiteral("lines"), e.toJson() } };
    Drawing d;
    d.name = QStringLiteral("1");
    // The layer may sit in a folder that is moved.
    const QTransform toLocal = parent->worldTransform(doc.currentFrame()).inverted();
    addEffectArt(d.layer(ArtLayer::Line), e, doc.scene().cameraRect(), toLocal,
        std::sqrt(std::abs(parent->worldTransform(doc.currentFrame()).determinant())));
    layer->drawings[d.name] = d;
    layer->resizeExposure(doc.scene().frameCount);
    for (int frame = doc.currentFrame(); frame < doc.scene().frameCount; ++frame)
        layer->exposure[frame] = d.name;
    layer->followLength = true;
    Layer *added = doc.insertLayer(std::move(layer), parent->uid, index, name);
    if (!added)
        return 0;
    const Uid uid = added->uid;
    doc.setCurrentLayer(uid);
    return uid;
}

void setEffectLines(Document &doc, Uid layer, const EffectLines &e)
{
    const Layer *l = doc.layer(layer);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked() || l->drawings.empty())
        return;
    const QString text = words("Adjust Effect Lines");
    const QTransform world = l->worldTransform(doc.currentFrame());
    doc.beginMacro(text);
    doc.modifyLayer(layer, text, [&e](Layer &at) { at.comic.insert(QStringLiteral("lines"), e.toJson()); });
    Drawing d = doc.layer(layer)->drawings.begin()->second;
    ArtContent &art = d.layer(ArtLayer::Line);
    art.strokes.clear();
    art.fills.clear();
    addEffectArt(art, e, doc.scene().cameraRect(), world.inverted(), std::sqrt(std::abs(world.determinant())));
    doc.setDrawing(layer, d, text);
    doc.endMacro();
}

void releaseEffectLines(Document &doc, Uid layer)
{
    const Layer *l = doc.layer(layer);
    if (l && l->comic.contains(QStringLiteral("lines")))
        doc.modifyLayer(layer, words("Turn into Ordinary Lines"),
            [](Layer &at) { at.comic.remove(QStringLiteral("lines")); });
}

} // namespace wp::comic
