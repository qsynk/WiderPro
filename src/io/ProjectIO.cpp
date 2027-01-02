#include "core/rig/Rig.h"
#include "io/ProjectIO.h"
#include "io/NodeJson.h"
#include "core/Symbols.h"
#include "io/ProjectContainer.h"
#include "io/ProjectHooks.h"
#include <QScopedValueRollback>

#include <QBuffer>
#include <QCache>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QList>
#include <QJsonDocument>
#include <QMutex>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

    QString tr(const char *s)
    {
        return QCoreApplication::translate("wp::io", s);
    }

    void setError(QString *error, const QString &msg)
    {
        if (error)
            *error = msg;
    }

    // Project saves round coordinates for compactness. Replay needs the
    // original subpixel positions and pressures, including nested timelines.
    thread_local bool exactCoordinates = false;
    // See ProjectHooks.h.
    thread_local const detail::Hooks *hooks = nullptr;
    double round3(double v)
    {
        if (exactCoordinates)
            return v;
        return std::round(v * 1000.0) / 1000.0;
    }

    QString colorToString(const QColor &c)
    {
        if (!c.isValid())
            return {};
        return c.name(QColor::HexArgb);
    }

    QColor colorFromString(const QString &s)
    {
        if (s.isEmpty())
            return {};
        return QColor::fromString(s);
    }

    QJsonArray pointToJson(const QPointF &p)
    {
        return { round3(p.x()), round3(p.y()) };
    }

    QPointF pointFromJson(const QJsonValue &v)
    {
        const QJsonArray a = v.toArray();
        return QPointF(a.at(0).toDouble(), a.at(1).toDouble());
    }

    QJsonObject pathToJson(const QPainterPath &path)
    {
        QJsonArray elems;
        std::vector<double> *out = hooks ? hooks->elementsOut : nullptr;
        if (out) {
            const auto first = qint64(out->size());
            for (int i = 0; i < path.elementCount(); ++i) {
                const QPainterPath::Element e = path.elementAt(i);
                out->insert(out->end(), { double(int(e.type)), e.x, e.y });
            }
            return { { "fill", path.fillRule() == Qt::WindingFill ? "winding" : "oddeven" },
                { "eAt", QJsonArray { first, path.elementCount() * 3 } } };
        }
        for (int i = 0; i < path.elementCount(); ++i) {
            const QPainterPath::Element e = path.elementAt(i);
            elems.append(int(e.type));
            elems.append(round3(e.x));
            elems.append(round3(e.y));
        }
        return { { "fill", path.fillRule() == Qt::WindingFill ? "winding" : "oddeven" },
            { "e", elems } };
    }

    QPainterPath pathFromJson(const QJsonObject &obj)
    {
        QPainterPath path;
        path.setFillRule(
            obj.value("fill").toString() == "winding" ? Qt::WindingFill : Qt::OddEvenFill);
        QJsonArray e = obj.value("e").toArray();
        if (hooks && hooks->elementsIn) {
            const QJsonArray at = obj.value("eAt").toArray();
            const qint64 first = at.at(0).toInteger(), count = at.at(1).toInteger();
            const auto &all = *hooks->elementsIn;
            if (first >= 0 && count >= 0 && first + count <= qint64(all.size()))
                for (qint64 i = first; i < first + count; ++i)
                    e.append(all[size_t(i)]);
        }
        for (int i = 0; i + 2 < e.size(); i += 3) {
            const int type = e.at(i).toInt();
            const QPointF p(e.at(i + 1).toDouble(), e.at(i + 2).toDouble());
            if (type == QPainterPath::MoveToElement) {
                path.moveTo(p);
            } else if (type == QPainterPath::LineToElement) {
                path.lineTo(p);
            } else if (type == QPainterPath::CurveToElement && i + 8 < e.size()) {
                const QPointF c2(e.at(i + 4).toDouble(), e.at(i + 5).toDouble());
                const QPointF end(e.at(i + 7).toDouble(), e.at(i + 8).toDouble());
                path.cubicTo(p, c2, end);
                i += 6; // Consumed two CurveToData elements
            }
        }
        return path;
    }

    // While set, images are written as tokens and collected here.
    thread_local EmbeddedImages *collectImages = nullptr;
    // While set, tokens are read back as these decoded images.
    thread_local const EmbeddedImages *decodedImages = nullptr;
    // While set, layers are written without their drawings.
    thread_local bool omitDrawings = false;

    constexpr qint64 kMaxPixels = 64LL * 1024 * 1024; // Same cap as Drawing::ensureCovers

    // Encoded pictures by QImage::cacheKey(), which changes with the pixels.
    class PngCache {
    public:
        PngCache() { m_cache.setMaxCost(384 * 1024); } // KiB
        QByteArray find(qint64 key)
        {
            const QMutexLocker lock(&m_mutex);
            const QByteArray *hit = m_cache.object(key);
            return hit ? *hit : QByteArray();
        }
        void insert(qint64 key, const QByteArray &png)
        {
            const QMutexLocker lock(&m_mutex);
            m_cache.insert(key, new QByteArray(png), png.size() / 1024 + 1);
        }

    private:
        QMutex m_mutex;
        QCache<qint64, QByteArray> m_cache;
    };
    PngCache &pngCache()
    {
        static PngCache cache;
        return cache;
    }

    QJsonValue imageToBase64(const QImage &img)
    {
        if (collectImages) {
            collectImages->images.append(img);
            return QLatin1StringView(collectImages->token(collectImages->images.size() - 1));
        }
        return QLatin1StringView(encodedPng(img).toBase64());
    }

    QImage decodePng(const QByteArray &png)
    {
        QImage img;
        QByteArray data = png;
        QBuffer buf(&data);
        buf.open(QIODevice::ReadOnly);
        QImageReader reader(&buf, "PNG");
        // Cap the dimensions before decoding: a tiny PNG can claim 2^31 x 2^31 pixels.
        const QSize sz = reader.size();
        if (sz.isValid() && sz.width() <= 32767 && sz.height() <= 32767
            && qint64(sz.width()) * sz.height() <= kMaxPixels)
            reader.read(&img);
        if (!img.isNull()) {
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            pngCache().insert(img.cacheKey(), png);
        }
        return img;
    }

    QImage imageFromBase64(const QString &s)
    {
        if (decodedImages) {
            const QByteArray prefix = decodedImages->token(-1);
            if (s.startsWith(QLatin1StringView(prefix)))
                return decodedImages->images.value(
                    QStringView(s).mid(prefix.size()).chopped(1).toLongLong());
        }
        return decodePng(QByteArray::fromBase64(s.toLatin1()));
    }

    QJsonObject strokeToJson(const VectorStroke &s)
    {
        QJsonArray pts;
        std::vector<double> *out = hooks ? hooks->pointsOut : nullptr;
        const auto first = out ? qint64(out->size()) : 0;
        if (out)
            for (const StrokePoint &p : s.points)
                out->insert(
                    out->end(), { p.pos.x(), p.pos.y(), p.pressure, p.tiltX, p.tiltY });
        for (const StrokePoint &p : out ? QVector<StrokePoint>() : s.points) {
            pts.append(round3(p.pos.x()));
            pts.append(round3(p.pos.y()));
            pts.append(round3(p.pressure));
            pts.append(round3(p.tiltX));
            pts.append(round3(p.tiltY));
        }
        QJsonObject o { { "uid", idToString(s.uid) }, { "type", int(s.type) },
            { "color", idToString(s.color) }, { "width", round3(s.width) },
            { "minWidth", round3(s.minWidth) }, { "cap", int(s.cap) }, { "join", int(s.join) },
            { "pts", pts } };
        if (out) {
            o.remove("pts");
            o["ptsAt"] = QJsonArray { first, s.points.size() * 5 };
        }
        const auto &m = s.modifiers;
        if (m.enabled())
            o["modifiers"] = QJsonObject { { "buildFrames", m.buildFrames }, { "boil", m.boil },
                { "boilStep", m.boilStep }, { "thickness", m.thickness }, { "dash", m.dash },
                { "gap", m.gap }, { "grain", m.grain }, { "grainStep", m.grainStep },
                { "grainScale", m.grainScale } };
        if (s.closed)
            o["closed"] = true;
        if (!s.smooth)
            o["smooth"] = false;
        if (s.opacity < 1.0f)
            o["opacity"] = round3(s.opacity);
        return o;
    }

    VectorStroke strokeFromJson(const QJsonObject &o)
    {
        VectorStroke s;
        s.uid = idFromString(o.value("uid").toString());
        if (!s.uid)
            s.uid = newUid();
        s.type = StrokeType(std::clamp(o.value("type").toInt(), 0, 2));
        s.color = idFromString(o.value("color").toString());
        s.width = float(o.value("width").toDouble(4));
        s.minWidth = float(o.value("minWidth").toDouble(0));
        s.cap = Qt::PenCapStyle(o.value("cap").toInt(int(Qt::RoundCap)));
        s.join = Qt::PenJoinStyle(o.value("join").toInt(int(Qt::RoundJoin)));
        s.closed = o.value("closed").toBool(false);
        s.smooth = o.value("smooth").toBool(true);
        s.opacity = float(o.value("opacity").toDouble(1.0));
        if (o.contains("modifiers")) {
            const auto m = o.value("modifiers").toObject();
            s.modifiers.buildFrames = std::clamp(m.value("buildFrames").toInt(), 0, 100000);
            s.modifiers.boil = std::clamp(m.value("boil").toDouble(), 0., 65536.);
            s.modifiers.boilStep = std::clamp(m.value("boilStep").toInt(2), 1, 240);
            s.modifiers.thickness = std::clamp(m.value("thickness").toDouble(1), 0.01, 20.);
            s.modifiers.dash = std::clamp(m.value("dash").toDouble(), 0., 1.e6);
            s.modifiers.gap = std::clamp(m.value("gap").toDouble(), 0., 1.e6);
            s.modifiers.grain = std::clamp(m.value("grain").toDouble(), 0., 1.);
            s.modifiers.grainStep = std::clamp(m.value("grainStep").toInt(2), 1, 240);
            s.modifiers.grainScale = std::clamp(m.value("grainScale").toDouble(1), .25, 8.);
        }
        if (hooks && hooks->pointsIn) {
            const QJsonArray at = o.value("ptsAt").toArray();
            const qint64 first = at.at(0).toInteger(), count = at.at(1).toInteger();
            const auto &all = *hooks->pointsIn;
            if (first >= 0 && count >= 0 && first + count <= qint64(all.size())) {
                s.points.reserve(count / 5);
                for (qint64 i = first; i + 4 < first + count; i += 5) {
                    const double *v = all.data() + i;
                    s.points.push_back(
                        { QPointF(v[0], v[1]), float(v[2]), float(v[3]), float(v[4]) });
                }
            }
        }
        const QJsonArray pts = o.value("pts").toArray();
        s.points.reserve(s.points.size() + pts.size() / 5);
        for (int i = 0; i + 4 < pts.size(); i += 5) {
            StrokePoint p;
            p.pos = QPointF(pts.at(i).toDouble(), pts.at(i + 1).toDouble());
            p.pressure = float(pts.at(i + 2).toDouble(1));
            p.tiltX = float(pts.at(i + 3).toDouble());
            p.tiltY = float(pts.at(i + 4).toDouble());
            s.points.push_back(p);
        }
        return s;
    }

    QJsonObject artToJson(const ArtContent &a)
    {
        QJsonObject o;
        if (!a.fills.isEmpty()) {
            QJsonArray fills;
            for (const FillRegion &f : a.fills) {
                QJsonObject item { { "uid", idToString(f.uid) },
                    { "color", idToString(f.color) }, { "path", pathToJson(f.path) } };
                if (!f.textSource.isEmpty())
                    item["textSource"] = f.textSource;
                if (!f.gradient.isNull()) {
                    QJsonArray stops;
                    for (const auto &[at, colour] : f.gradient.stops)
                        stops << at << colorToString(colour);
                    item["gradient"] = QJsonObject { { "radial", f.gradient.radial },
                        { "from", pointToJson(f.gradient.from) }, { "to", pointToJson(f.gradient.to) },
                        { "stops", stops } };
                }
                fills.append(item);
            }
            o["fills"] = fills;
        }
        if (!a.strokes.isEmpty()) {
            QJsonArray strokes;
            for (const VectorStroke &s : a.strokes)
                strokes.append(strokeToJson(s));
            o["strokes"] = strokes;
        }
        if (!a.bitmap.isNull()) {
            o["bitmap"] = QJsonObject { { "png", imageToBase64(a.bitmap.image) },
                { "origin", pointToJson(a.bitmap.origin) }, { "scale", a.bitmap.scale } };
        }
        return o;
    }

    ArtContent artFromJson(const QJsonObject &o)
    {
        ArtContent a;
        for (const QJsonValue &v : o.value("fills").toArray()) {
            const QJsonObject fo = v.toObject();
            FillRegion f;
            f.uid = idFromString(fo.value("uid").toString());
            if (!f.uid)
                f.uid = newUid();
            f.color = idFromString(fo.value("color").toString());
            f.path = pathFromJson(fo.value("path").toObject());
            f.textSource = fo.value("textSource").toObject();
            const QJsonObject go = fo.value("gradient").toObject();
            const QJsonArray stops = go.value("stops").toArray();
            for (int i = 0; i + 1 < stops.size(); i += 2) {
                const QColor c = colorFromString(stops.at(i + 1).toString());
                f.gradient.stops << QGradientStop(
                    std::clamp(stops.at(i).toDouble(), 0.0, 1.0), c.isValid() ? c : QColor(Qt::black));
            }
            f.gradient.radial = go.value("radial").toBool();
            f.gradient.from = pointFromJson(go.value("from"));
            f.gradient.to = pointFromJson(go.value("to"));
            a.fills.push_back(f);
        }
        for (const QJsonValue &v : o.value("strokes").toArray())
            a.strokes.push_back(strokeFromJson(v.toObject()));
        const QJsonObject bo = o.value("bitmap").toObject();
        if (!bo.isEmpty()) {
            a.bitmap.image = imageFromBase64(bo.value("png").toString());
            a.bitmap.origin = pointFromJson(bo.value("origin"));
            const double sc = bo.value("scale").toDouble(1.0);
            // Zero, negative or non-finite scales would divide by zero in Drawing::ensureCovers.
            a.bitmap.scale = std::isfinite(sc) && sc > 0.0 ? std::clamp(sc, 1.0 / 1024.0, 1024.0) : 1.0;
        }
        return a;
    }

    QJsonObject animatedToJson(const AnimatedValue &v)
    {
        QJsonObject o { { "base", v.baseValue() } };
        if (v.step() > 1)
            o["step"] = v.step();
        if (v.isAnimated()) {
            QJsonArray keys;
            for (const Keyframe &k : v.keys()) {
                QJsonObject ko { { "f", k.frame }, { "v", k.value }, { "i", int(k.interp) } };
                if (!k.autoTangents) {
                    ko["auto"] = false;
                    ko["ih"] = pointToJson(k.inHandle);
                    ko["oh"] = pointToJson(k.outHandle);
                }
                keys.append(ko);
            }
            o["keys"] = keys;
        }
        return o;
    }

    AnimatedValue animatedFromJson(const QJsonObject &o, double defaultBase)
    {
        AnimatedValue v(o.value("base").toDouble(defaultBase));
        v.setStep(o.value("step").toInt(1));
        for (const QJsonValue &kv : o.value("keys").toArray()) {
            const QJsonObject ko = kv.toObject();
            Keyframe k;
            k.frame = ko.value("f").toInt();
            k.value = ko.value("v").toDouble();
            k.interp = Interpolation(std::clamp(ko.value("i").toInt(), 0, 2));
            k.autoTangents = ko.value("auto").toBool(true);
            if (!k.autoTangents) {
                k.inHandle = pointFromJson(ko.value("ih"));
                k.outHandle = pointFromJson(ko.value("oh"));
            }
            v.setKey(k);
        }
        return v;
    }

    // A 3D layer. It says it is a clear solid colour, so that a program that
    // does not know 3D shows nothing rather than something else.
    // A scene as text. It is asked for again and again while it stays the same:
    // a recording writes the project down at every step.
    QString packedSpace(const Scene3D &space)
    {
        static QMutex mutex;
        static QList<std::pair<quint64, QString>> known;
        const quint64 revision = space.revision();
        {
            const QMutexLocker lock(&mutex);
            for (qsizetype i = 0; i < known.size(); ++i)
                if (known[i].first == revision) {
                    known.move(i, 0);
                    return known.first().second;
                }
        }
        const QString text = QString::fromLatin1(space.save().toBase64());
        const QMutexLocker lock(&mutex);
        known.prepend({ revision, text });
        while (known.size() > 8)
            known.removeLast();
        return text;
    }

    QJsonObject spaceToJson(const GeneratorSettings &g)
    {
        QJsonObject o { { "type", int(GeneratorSettings::Type::Solid) },
            { "params", QJsonObject { { "color", "#00000000" } } }, { "kind", "3d" } };
        o["space"] = hooks && hooks->spaceOut
            ? hooks->spaceOut(*g.space)
            : QJsonObject { { "data", packedSpace(*g.space) } };
        QJsonObject tracks;
        for (auto it = g.tracks.cbegin(); it != g.tracks.cend(); ++it)
            tracks[it.key()] = animatedToJson(*it);
        if (!tracks.isEmpty())
            o["tracks"] = tracks;
        return o;
    }

    GeneratorSettings spaceFromJson(const QJsonObject &o)
    {
        GeneratorSettings g;
        g.type = GeneratorSettings::Type::Space3D;
        const QJsonObject space = o.value("space").toObject();
        std::shared_ptr<Scene3D> loaded = hooks && hooks->spaceIn
            ? hooks->spaceIn(space)
            : Scene3D::load(QByteArray::fromBase64(space.value("data").toString().toLatin1()));
        g.space = loaded ? loaded : Scene3D::create();
        const QJsonObject tracks = o.value("tracks").toObject();
        for (auto it = tracks.begin(); it != tracks.end(); ++it)
            g.tracks.insert(it.key(), animatedFromJson(it.value().toObject(), 0));
        return g;
    }

    QJsonArray exposureToJson(const QVector<QString> &exposure)
    {
        // Run-length encoded: [name, count, name, count, ...]
        QJsonArray out;
        int i = 0;
        while (i < exposure.size()) {
            int j = i;
            while (j + 1 < exposure.size() && exposure[j + 1] == exposure[i])
                ++j;
            out.append(exposure[i]);
            out.append(j - i + 1);
            i = j + 1;
        }
        return out;
    }

    QVector<QString> exposureFromJson(const QJsonArray &a)
    {
        // Each run is clamped, and so is the expanded total (a hostile file could
        // otherwise chain many 100k runs into gigabytes of strings).
        constexpr int kMaxExposureFrames = 1000000;
        QVector<QString> out;
        for (int i = 0; i + 1 < a.size() && out.size() < kMaxExposureFrames; i += 2) {
            const QString name = a.at(i).toString();
            const int count = std::clamp(a.at(i + 1).toInt(), 0,
                std::min(100000, kMaxExposureFrames - int(out.size())));
            for (int c = 0; c < count; ++c)
                out.push_back(name);
        }
        return out;
    }

    QJsonObject paramsToJson(const QVariantMap &params)
    {
        QJsonObject out;
        for (auto it = params.cbegin(); it != params.cend(); ++it) {
            if (it.value().typeId() == QMetaType::QColor)
                out[it.key()]
                    = QJsonObject { { "color", colorToString(it.value().value<QColor>()) } };
            else
                out[it.key()] = QJsonValue::fromVariant(it.value());
        }
        return out;
    }

    QVariantMap paramsFromJson(const QJsonObject &o, QVariantMap defaults)
    {
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (it.value().isObject() && it.value().toObject().contains("color"))
                defaults[it.key()]
                    = colorFromString(it.value().toObject().value("color").toString());
            else
                defaults[it.key()] = it.value().toVariant();
        }
        return defaults;
    }

    QJsonObject effectToJson(const LayerEffect &e)
    {
        QJsonObject params;
        for (auto it = e.params.cbegin(); it != e.params.cend(); ++it) {
            if (it.value().typeId() == QMetaType::QColor)
                params[it.key()]
                    = QJsonObject { { "color", colorToString(it.value().value<QColor>()) } };
            else
                params[it.key()] = QJsonValue::fromVariant(it.value());
        }
        QJsonObject o { { "type", int(e.type) }, { "enabled", e.enabled }, { "params", params } };
        if (!e.tracks.isEmpty()) {
            QJsonObject tracks;
            for (auto it = e.tracks.cbegin(); it != e.tracks.cend(); ++it)
                if (it->isAnimated())
                    tracks[it.key()] = animatedToJson(*it);
            if (!tracks.isEmpty())
                o["tracks"] = tracks;
        }
        if (e.mask) {
            o["mask"] = QJsonObject { { "art", artToJson(e.mask->art) },
                { "enabled", e.mask->enabled }, { "linked", e.mask->linked },
                { "outsideVisible", e.mask->outsideVisible } };
        }
        return o;
    }

    LayerEffect effectFromJson(const QJsonObject &o)
    {
        // An effect of a newer version is kept as it is. It draws nothing here.
        LayerEffect e = LayerEffect::create(LayerEffect::Type(std::max(0, o.value("type").toInt())));
        e.enabled = o.value("enabled").toBool(true);
        const QJsonObject params = o.value("params").toObject();
        for (auto it = params.begin(); it != params.end(); ++it) {
            if (it.value().isObject() && it.value().toObject().contains("color"))
                e.params[it.key()]
                    = colorFromString(it.value().toObject().value("color").toString());
            else
                e.params[it.key()] = it.value().toVariant();
        }
        const QJsonObject tracks = o.value("tracks").toObject();
        for (auto it = tracks.begin(); it != tracks.end(); ++it)
            if (const AnimatedValue v = animatedFromJson(it.value().toObject(), 0); v.isAnimated())
                e.tracks.insert(it.key(), v);
        if (o.contains("mask")) {
            const QJsonObject mo = o.value("mask").toObject();
            LayerMask m;
            m.art = artFromJson(mo.value("art").toObject());
            m.enabled = mo.value("enabled").toBool(true);
            m.linked = mo.value("linked").toBool(true);
            m.outsideVisible = mo.value("outsideVisible").toBool(true);
            e.mask = std::move(m);
        }
        return e;
    }

} // namespace

QJsonObject effectJson(const LayerEffect &effect)
{
    return effectToJson(effect);
}

LayerEffect effectFromJsonObject(const QJsonObject &obj)
{
    return effectFromJson(obj);
}

namespace detail {

ScopedHooks::ScopedHooks(const Hooks &h)
    : m_before(hooks), m_imagesOut(collectImages), m_imagesIn(decodedImages)
{
    hooks = &h;
    collectImages = h.imagesOut;
    decodedImages = h.imagesIn;
}

ScopedHooks::~ScopedHooks()
{
    hooks = m_before;
    collectImages = m_imagesOut;
    decodedImages = m_imagesIn;
}

} // namespace detail

EmbeddedImages::EmbeddedImages()
    : nonce(QByteArray::number(QRandomGenerator::system()->generate64(), 36))
{
}

QByteArray EmbeddedImages::token(qsizetype i) const
{
    const QByteArray prefix = "@wpimg-" + nonce + ':';
    return i < 0 ? prefix : prefix + QByteArray::number(i) + '@';
}

QByteArray encodedPng(const QImage &img)
{
    // The reader has the same limits. Never publish an unreadable bitmap.
    if (img.isNull() || img.width() > 32767 || img.height() > 32767
        || qint64(img.width()) * img.height() > kMaxPixels)
        return {};
    QByteArray png = pngCache().find(img.cacheKey());
    if (!png.isEmpty())
        return png;
    QBuffer buf(&png);
    // Quality 80 is a light compression level: several times faster than the
    // default for files a few percent larger.
    if (!buf.open(QIODevice::WriteOnly) || !img.save(&buf, "PNG", 80))
        return {};
    pngCache().insert(img.cacheKey(), png);
    return png;
}

QImage decodedPng(const QByteArray &png)
{
    return decodePng(png);
}

std::unique_ptr<Scene> sceneFromSkeleton(const QByteArray &text, const EmbeddedImages &images)
{
    const QScopedValueRollback<const EmbeddedImages *> decode(decodedImages, &images);
    return sceneFromJson(QJsonDocument::fromJson(text).object());
}

Drawing drawingFromFragment(const QByteArray &text, const EmbeddedImages &images)
{
    const QScopedValueRollback<const EmbeddedImages *> decode(decodedImages, &images);
    return drawingFromJson(QJsonDocument::fromJson(text).object());
}

QByteArray sceneSkeleton(const Scene &scene, EmbeddedImages *images)
{
    const QScopedValueRollback<bool> precision(exactCoordinates, true);
    const QScopedValueRollback<bool> omit(omitDrawings, true);
    const QScopedValueRollback<EmbeddedImages *> collect(collectImages, images);
    return QJsonDocument(sceneToJson(scene)).toJson(QJsonDocument::Compact);
}

QByteArray drawingFragment(const Drawing &drawing, EmbeddedImages *images)
{
    const QScopedValueRollback<bool> precision(exactCoordinates, true);
    const QScopedValueRollback<EmbeddedImages *> collect(collectImages, images);
    return QJsonDocument(drawingToJson(drawing)).toJson(QJsonDocument::Compact);
}

QString idToString(quint64 id)
{
    return QString::number(id, 16);
}

quint64 idFromString(const QString &s)
{
    bool ok = false;
    const quint64 v = s.toULongLong(&ok, 16);
    return ok ? v : 0;
}

QJsonObject drawingToJson(const Drawing &d)
{
    QJsonArray art;
    for (const ArtContent &a : d.art)
        art.append(artToJson(a));
    QJsonObject o { { "name", d.name }, { "art", art } };
    if (!d.subArt.empty()) {
        QJsonObject sub;
        for (const auto &kv : d.subArt)
            if (!kv.second.isEmpty())
                sub[idToString(kv.first)] = artToJson(kv.second);
        if (!sub.isEmpty())
            o["sub"] = sub;
    }
    if (!d.references.isEmpty()) {
        QJsonArray refs;
        for (const auto &ref : d.references)
            refs.append(QJsonObject { { "label", ref.label }, { "png", imageToBase64(ref.image) },
                { "opacity", ref.opacity }, { "visible", ref.visible } });
        o["references"] = refs;
    }
    if (d.mark != DrawingMark::None)
        o["mark"] = int(d.mark);
    if (d.retake) {
        o["retake"] = true;
        o["retakeRound"] = d.retakeRound;
    }
    if (!d.pivot.isNull())
        o["pivot"] = pointToJson(d.pivot);
    return o;
}

Drawing drawingFromJson(const QJsonObject &o)
{
    if (hooks && hooks->drawingIn)
        return hooks->drawingIn(o);
    Drawing d;
    d.name = o.value("name").toString();
    const auto refs = o.value("references").toArray();
    for (int i = 0; i < refs.size() && i < 8; ++i) {
        const auto ref = refs[i].toObject();
        const auto png = ref.value("png").toString();
        if (png.size() > (32 << 20))
            continue;
        const auto image = imageFromBase64(png);
        if (!image.isNull() && image.width() <= 2048 && image.height() <= 2048)
            d.references.append(CelReference { ref.value("label").toString().left(256), image,
                std::clamp(ref.value("opacity").toDouble(.35), 0., 1.), ref.value("visible").toBool(true) });
    }
    d.mark = DrawingMark(std::clamp(o.value("mark").toInt(0), 0, 3));
    d.retake = o.value("retake").toBool(false);
    d.retakeRound = d.retake ? std::max(1, o.value("retakeRound").toInt(1)) : 0;
    if (o.contains("pivot"))
        d.pivot = pointFromJson(o.value("pivot"));
    const QJsonArray art = o.value("art").toArray();
    for (int i = 0; i < kArtLayerCount && i < art.size(); ++i)
        d.art[size_t(i)] = artFromJson(art.at(i).toObject());
    const QJsonObject sub = o.value("sub").toObject();
    for (auto it = sub.begin(); it != sub.end(); ++it)
        if (const quint64 id = idFromString(it.key()))
            d.subArt[id] = artFromJson(it.value().toObject());
    return d;
}

QJsonObject transformToJson(const LayerTransform &t)
{
    QJsonArray channels;
    for (const AnimatedValue &v : t.channels)
        channels.append(animatedToJson(v));
    return { { "channels", channels } };
}

LayerTransform transformFromJson(const QJsonObject &o)
{
    LayerTransform t;
    const QJsonArray channels = o.value("channels").toArray();
    for (int i = 0; i < kChannelCount && i < channels.size(); ++i)
        t.channels[i] = animatedFromJson(channels.at(i).toObject(), t.channels[i].baseValue());
    return t;
}

QJsonObject layerToJson(const Layer &l)
{
    QJsonObject o { { "uid", idToString(l.uid) }, { "name", l.name }, { "type", int(l.type) },
        { "visible", l.visible }, { "locked", l.locked }, { "expanded", l.expanded },
        { "shy", l.shy }, { "blend", int(l.blend) },
        { "transform", transformToJson(l.transform) } };
    if (l.rig)
        o["rig"] = rig::toJson(*l.rig);
    if (l.rigidJoint >= 0)
        o["rigidJoint"] = l.rigidJoint;
    if (!l.fileSource.isEmpty()) {
        o["fileSource"] = l.fileSource;
        o["fileDrawing"] = l.fileDrawing;
        o["fileScale"] = l.fileScale;
    }
    if (l.type == LayerType::Generator) {
        if (l.generator.type == GeneratorSettings::Type::Space3D && l.generator.space)
            o["generator"] = spaceToJson(l.generator);
        else
            o["generator"] = QJsonObject { { "type", int(l.generator.type) },
                { "params", paramsToJson(l.generator.params) } };
    }
    if (l.type == LayerType::Instance) {
        const SymbolInstance &i = l.instance;
        QJsonObject shown { { "symbol", idToString(i.symbol) }, { "play", int(i.play) },
            { "first", i.first }, { "speed", i.speed }, { "frame", i.frame } };
        QJsonObject keys;
        for (auto it = i.keys.cbegin(); it != i.keys.cend(); ++it)
            keys[QString::number(it.key())] = it.value();
        if (!keys.isEmpty())
            shown["keys"] = keys;
        o["instance"] = shown;
    }
    if (l.tagColor.isValid())
        o["tag"] = colorToString(l.tagColor);
    // Clip Studio-style settings: written only when set, so older builds
    // and files stay compatible.
    if (l.clipToBelow)
        o["clipToBelow"] = true;
    if (l.lockAlpha)
        o["lockAlpha"] = true;
    if (l.reference)
        o["reference"] = true;
    if (l.type == LayerType::Group)
        o["explicitGroupBlend"] = true;
    if (l.playback.mode != CelPlayback::Mode::Normal)
        o["celPlayback"] = QJsonObject { { "mode", int(l.playback.mode) },
            { "offset", l.playback.offset }, { "first", l.playback.first }, { "last", l.playback.last } };
    if (l.monochrome)
        o["monochrome"] = true;
    if (!l.comic.isEmpty())
        o["comic"] = l.comic;
    if (l.wrapAround) {
        o["wrapAround"] = true;
        if (l.wrapTileWidth > 0 && l.wrapTileHeight > 0) {
            o["wrapTileWidth"] = l.wrapTileWidth;
            o["wrapTileHeight"] = l.wrapTileHeight;
        }
    }
    if (l.draft)
        o["draft"] = true;
    if (l.tint.isValid()) {
        o["tint"] = colorToString(l.tint);
        o["tintAmount"] = l.tintAmount;
    }
    if (l.followLength)
        o["followLength"] = true;
    if (l.selectionStore)
        o["selectionStore"] = true;
    if (l.selectionOutside)
        o["selectionOutside"] = true;
    if (l.correction) {
        const CorrectionInfo &c = *l.correction;
        o["correction"] = QJsonObject { { "role", int(c.role) }, { "customRole", c.customRole },
            { "author", c.author }, { "color", colorToString(c.color) },
            { "date", c.date.isValid() ? c.date.toString(Qt::ISODate) : QString() } };
    }
    if (l.mask)
        o["mask"] = QJsonObject { { "art", artToJson(l.mask->art) },
            { "enabled", l.mask->enabled }, { "linked", l.mask->linked },
            { "outsideVisible", l.mask->outsideVisible } };
    if (!l.effects.isEmpty()) {
        QJsonArray effects;
        for (const LayerEffect &e : l.effects)
            effects.append(effectToJson(e));
        o["effects"] = effects;
    }
    if (l.isDrawingLayer()) {
        QJsonArray modes;
        for (ArtMode m : l.artMode)
            modes.append(int(m));
        o["artMode"] = modes;
        QJsonArray drawings;
        if (!omitDrawings)
            for (const auto &kv : l.drawings)
                drawings.append(hooks && hooks->drawingOut ? hooks->drawingOut(kv.second)
                                                           : QJsonValue(drawingToJson(kv.second)));
        o["drawings"] = drawings;
        o["exposure"] = exposureToJson(l.exposure);
        if (!l.subLayers.isEmpty()) {
            QJsonArray subs;
            for (const SubLayerDef &d : l.subLayers)
                subs.append(QJsonObject { { "uid", idToString(d.uid) }, { "name", d.name },
                    { "role", int(d.role) }, { "anchor", int(d.anchor) }, { "mode", int(d.mode) },
                    { "visible", d.visible }, { "locked", d.locked }, { "opacity", d.opacity } });
            o["subLayers"] = subs;
        }
        if (!l.cellNotes.isEmpty()) {
            QJsonObject notes;
            for (auto it = l.cellNotes.cbegin(); it != l.cellNotes.cend(); ++it)
                notes[QString::number(it.key())] = it.value();
            o["cellNotes"] = notes;
        }
        if (!l.charts.isEmpty()) {
            QJsonArray charts;
            for (const InbetweenChart &c : l.charts) {
                QJsonArray ticks;
                for (double t : c.ticks)
                    ticks.append(round3(t));
                charts.append(QJsonObject {
                    { "from", c.fromDrawing }, { "to", c.toDrawing }, { "ticks", ticks } });
            }
            o["charts"] = charts;
        }
    }
    if (!l.children.empty()) {
        QJsonArray children;
        for (const auto &c : l.children)
            children.append(layerToJson(*c));
        o["children"] = children;
    }
    return o;
}

namespace {
    constexpr int kMaxLayerDepth = 64; // Deeper groups are dropped (untrusted files)
    std::unique_ptr<Layer> layerFromJsonAt(const QJsonObject &o, int depth);
} // namespace

std::unique_ptr<Layer> layerFromJson(const QJsonObject &o)
{
    return layerFromJsonAt(o, 0);
}

namespace {
std::unique_ptr<Layer> layerFromJsonAt(const QJsonObject &o, int depth)
{
    auto l = std::make_unique<Layer>(
        LayerType(std::clamp(o.value("type").toInt(), 0, int(LayerType::Instance))),
        o.value("name").toString());
    if (const quint64 uid = idFromString(o.value("uid").toString()))
        l->uid = uid;
    l->visible = o.value("visible").toBool(true);
    l->locked = o.value("locked").toBool(false);
    l->expanded = o.value("expanded").toBool(true);
    if (l->isDrawingLayer()) {
        l->fileSource = o.value("fileSource").toString();
        l->fileDrawing = o.value("fileDrawing").toString();
        l->fileScale = std::clamp(o.value("fileScale").toDouble(1), 1.0 / 1024, 1024.0);
    }
    l->shy = o.value("shy").toBool(false);
    const int blend = o.value("blend").toInt();
    const auto last = l->isContainer() ? BlendMode::PassThrough : BlendMode::LighterColor;
    l->blend = blend >= 0 && blend <= int(last) ? BlendMode(blend) : BlendMode::Normal;
    if (o.contains("generator")) {
        const QJsonObject go = o.value("generator").toObject();
        l->generator = GeneratorSettings::create(GeneratorSettings::Type(
            std::clamp(go.value("type").toInt(), 0, int(GeneratorSettings::Type::LensFlare))));
        l->generator.params = paramsFromJson(go.value("params").toObject(), l->generator.params);
        if (go.value("kind").toString() == QLatin1String("3d"))
            l->generator = spaceFromJson(go);
    }
    if (l->type == LayerType::Instance) {
        const QJsonObject shown = o.value("instance").toObject();
        SymbolInstance &i = l->instance;
        i.symbol = idFromString(shown.value("symbol").toString());
        i.play = SymbolInstance::Play(
            std::clamp(shown.value("play").toInt(1), 0, int(SymbolInstance::Play::Single)));
        i.first = std::clamp(shown.value("first").toInt(), -100000, 100000);
        i.speed = std::clamp(shown.value("speed").toDouble(1), 0.05, 20.0);
        i.frame = std::clamp(shown.value("frame").toInt(), 0, 99999);
        const QJsonObject keys = shown.value("keys").toObject();
        for (auto it = keys.begin(); it != keys.end(); ++it)
            i.keys.insert(std::clamp(it.key().toInt(), 0, 99999), std::clamp(it.value().toInt(), 0, 99999));
    }
    l->tagColor = colorFromString(o.value("tag").toString());
    l->clipToBelow = o.value("clipToBelow").toBool(false);
    l->lockAlpha = o.value("lockAlpha").toBool(false);
    l->reference = o.value("reference").toBool(false);
    l->draft = o.value("draft").toBool(false);
    l->tint = colorFromString(o.value("tint").toString());
    l->tintAmount = std::clamp(o.value("tintAmount").toDouble(0.5), 0.0, 1.0);
    l->followLength = o.value("followLength").toBool(false);
    l->selectionStore = o.value("selectionStore").toBool(false);
    l->selectionOutside = o.value("selectionOutside").toBool(false);
    if (o.contains("correction")) {
        const QJsonObject co = o.value("correction").toObject();
        CorrectionInfo c;
        c.role = CorrectionInfo::Role(std::clamp(
            co.value("role").toInt(), 0, int(CorrectionInfo::Role::Custom)));
        c.customRole = co.value("customRole").toString().left(200);
        c.author = co.value("author").toString().left(200);
        const QColor col = colorFromString(co.value("color").toString());
        if (col.isValid())
            c.color = col;
        c.date = QDate::fromString(co.value("date").toString(), Qt::ISODate);
        l->correction = c;
    }
    if (l->isDrawingLayer() && o.contains("celPlayback")) {
        const auto t = o.value("celPlayback").toObject();
        const auto mode = t.value("mode").toInt();
        if (mode > 0 && mode <= int(CelPlayback::Mode::PingPong)) {
            l->playback.mode = CelPlayback::Mode(mode);
            l->playback.offset = std::clamp(t.value("offset").toInt(), -100000, 100000);
            l->playback.first = std::clamp(t.value("first").toInt(), 0, 99999);
            l->playback.last = std::clamp(t.value("last").toInt(-1), -1, 99999);
        }
    }
    l->monochrome = l->isDrawingLayer() && o.value("monochrome").toBool();
    l->comic = o.value("comic").toObject();
    l->wrapAround = o.value("wrapAround").toBool(false);
    l->wrapTileWidth = std::clamp(o.value("wrapTileWidth").toInt(0), 0, 16384);
    l->wrapTileHeight = std::clamp(o.value("wrapTileHeight").toInt(0), 0, 16384);
    if (l->wrapTileWidth <= 0 || l->wrapTileHeight <= 0)
        l->wrapTileWidth = l->wrapTileHeight = 0;
    if (o.contains("mask")) {
        const QJsonObject mo = o.value("mask").toObject();
        LayerMask m;
        m.art = artFromJson(mo.value("art").toObject());
        m.enabled = mo.value("enabled").toBool(true);
        m.linked = mo.value("linked").toBool(true);
        m.outsideVisible = mo.value("outsideVisible").toBool(true);
        l->mask = m;
    }
    if (o.contains("rig"))
        l->rig = rig::fromJson(o.value("rig").toObject());
    l->rigidJoint = o.value("rigidJoint").toInt(-1);
    l->transform = transformFromJson(o.value("transform").toObject());
    for (const QJsonValue &v : o.value("effects").toArray())
        l->effects.push_back(effectFromJson(v.toObject()));
    // Art modes: files written before bitmap became the default for new layers
    // may lack the key (or some entries); those art layers were vector.
    const QJsonArray modes = o.value("artMode").toArray();
    for (int i = 0; i < kArtLayerCount; ++i)
        l->artMode[size_t(i)] = i < modes.size()
            ? ArtMode(std::clamp(modes.at(i).toInt(), 0, 1))
            : ArtMode::Vector;
    for (const QJsonValue &v : o.value("drawings").toArray()) {
        Drawing d = drawingFromJson(v.toObject());
        if (!d.name.isEmpty())
            l->drawings[d.name] = d;
    }
    l->exposure = exposureFromJson(o.value("exposure").toArray());
    for (const QJsonValue &v : o.value("subLayers").toArray()) {
        const QJsonObject so = v.toObject();
        SubLayerDef d;
        d.uid = idFromString(so.value("uid").toString());
        if (!d.uid)
            d.uid = newUid();
        d.name = so.value("name").toString();
        d.role = SubLayerDef::Role(
            std::clamp(so.value("role").toInt(), 0, int(SubLayerDef::Role::ColorizeMask)));
        d.anchor = ArtLayer(std::clamp(so.value("anchor").toInt(int(ArtLayer::Line)), 0, 3));
        d.mode = ArtMode(std::clamp(so.value("mode").toInt(int(ArtMode::Vector)), 0, 1));
        d.visible = so.value("visible").toBool(true);
        d.locked = so.value("locked").toBool(false);
        d.opacity = so.value("opacity").toDouble(1.0);
        l->subLayers.push_back(d);
    }
    const QJsonObject notes = o.value("cellNotes").toObject();
    for (auto it = notes.begin(); it != notes.end(); ++it)
        l->cellNotes.insert(it.key().toInt(), it.value().toString());
    for (const QJsonValue &v : o.value("charts").toArray()) {
        const QJsonObject co = v.toObject();
        InbetweenChart c;
        c.fromDrawing = co.value("from").toString();
        c.toDrawing = co.value("to").toString();
        for (const QJsonValue &t : co.value("ticks").toArray())
            c.ticks.push_back(t.toDouble());
        l->charts.push_back(c);
    }
    if (depth < kMaxLayerDepth)
        for (const QJsonValue &v : o.value("children").toArray())
            l->addChild(layerFromJsonAt(v.toObject(), depth + 1));
    // Old plain groups drew children directly onto the parent backdrop.
    // Keep that appearance for artwork that depends on blending outside the group.
    if (l->type == LayerType::Group && !o.contains("explicitGroupBlend")
        && l->blend == BlendMode::Normal && !l->hasActiveMask() && l->effects.isEmpty()
        && std::none_of(l->children.begin(), l->children.end(),
            [](const auto &c) { return c->type == LayerType::Adjustment; })
        && std::any_of(l->children.begin(), l->children.end(),
            [](const auto &c) { return c->blend != BlendMode::Normal; }))
        l->blend = BlendMode::PassThrough;
    return l;
}
} // namespace

QJsonObject paletteToJson(const Palette &p)
{
    QJsonArray swatches;
    for (const Swatch &s : p.swatches) {
        QJsonObject so { { "id", idToString(s.id) }, { "name", s.name }, { "type", int(s.type) },
            { "color", colorToString(s.color) } };
        if (s.isProtected)
            so["protected"] = true;
        if (s.type != Swatch::Type::Solid) {
            QJsonArray stops;
            for (const QGradientStop &st : s.stops)
                stops.append(QJsonArray { st.first, colorToString(st.second) });
            so["stops"] = stops;
            so["angle"] = s.gradientAngle;
        }
        swatches.append(so);
    }
    return { { "uid", idToString(p.uid) }, { "name", p.name }, { "swatches", swatches } };
}

Palette paletteFromJson(const QJsonObject &o)
{
    Palette p;
    p.uid = idFromString(o.value("uid").toString());
    if (!p.uid)
        p.uid = newUid();
    p.name = o.value("name").toString();
    for (const QJsonValue &v : o.value("swatches").toArray()) {
        const QJsonObject so = v.toObject();
        Swatch s;
        s.id = idFromString(so.value("id").toString());
        if (!s.id)
            s.id = newUid();
        s.name = so.value("name").toString();
        s.type = Swatch::Type(std::clamp(so.value("type").toInt(), 0, 2));
        s.color = colorFromString(so.value("color").toString());
        s.isProtected = so.value("protected").toBool(false);
        s.gradientAngle = so.value("angle").toDouble(0);
        for (const QJsonValue &sv : so.value("stops").toArray()) {
            const QJsonArray st = sv.toArray();
            s.stops.push_back({ st.at(0).toDouble(), colorFromString(st.at(1).toString()) });
        }
        p.swatches.push_back(s);
    }
    return p;
}

QJsonObject guideToJson(const Guide &g)
{
    QJsonObject obj { { "uid", idToString(g.uid) }, { "type", int(g.type) }, { "name", g.name },
        { "enabled", g.enabled }, { "locked", g.locked }, { "origin", pointToJson(g.origin) },
        { "angle", g.angle }, { "spacing", g.spacing }, { "horizonY", g.horizonY },
        { "vp1", pointToJson(g.vp1) }, { "vp2", pointToJson(g.vp2) }, { "vp3", pointToJson(g.vp3) },
        { "color", colorToString(g.color) } };
    if (g.type == Guide::Type::SymmetryRotation)
        obj["sectors"] = g.sectors;
    if (g.layer)
        obj["layer"] = idToString(g.layer);
    if (g.angleStep > 0)
        obj["angleStep"] = g.angleStep;
    if (g.marks != Guide::Marks::None)
        obj["marks"] = int(g.marks);
    if (!g.area.isEmpty())
        obj["area"] = QJsonArray { g.area.x(), g.area.y(), g.area.width(), g.area.height() };
    if (g.isFigure())
        obj["radii"] = pointToJson(g.radii);
    if (g.isCurve()) {
        QJsonArray points;
        for (const auto &point : g.points)
            points.append(pointToJson(point));
        obj["points"] = points;
    }
    return obj;
}

Guide guideFromJson(const QJsonObject &o)
{
    Guide g = Guide::create(
        Guide::Type(std::clamp(o.value("type").toInt(), 0, int(Guide::Type::SymmetryRotation))));
    if (const quint64 uid = idFromString(o.value("uid").toString()))
        g.uid = uid;
    g.name = o.value("name").toString(g.name);
    g.layer = idFromString(o.value("layer").toString());
    g.angleStep = std::clamp(o.value("angleStep").toDouble(), 0.0, 90.0);
    g.marks = Guide::Marks(std::clamp(o.value("marks").toInt(), 0, 2));
    g.enabled = o.value("enabled").toBool(true);
    if (g.type == Guide::Type::SymmetryRotation)
        g.sectors = std::clamp(o.value("sectors").toInt(g.sectors), 2, Guide::maxSectors);
    const auto area = o.value("area").toArray();
    if (area.size() == 4 && area[2].toDouble() > 0 && area[3].toDouble() > 0)
        g.area = QRectF(std::clamp(area[0].toDouble(), -1.e6, 1.e6),
            std::clamp(area[1].toDouble(), -1.e6, 1.e6),
            std::clamp(area[2].toDouble(), .1, 1.e6), std::clamp(area[3].toDouble(), .1, 1.e6));
    g.locked = o.value("locked").toBool(false);
    g.origin = pointFromJson(o.value("origin"));
    g.angle = o.value("angle").toDouble(g.angle);
    g.spacing = o.value("spacing").toDouble(g.spacing);
    if (g.isFigure() && o.contains("radii")) {
        const auto r = pointFromJson(o.value("radii"));
        g.radii = { std::clamp(r.x(), .01, 1.e6), std::clamp(r.y(), .01, 1.e6) };
    }
    if (g.isCurve()) {
        const auto pts = o.value("points").toArray();
        if (pts.size() >= 2 && pts.size() <= 4096) {
            g.points.clear();
            for (const auto &pt : pts)
                g.points.append(pointFromJson(pt));
        }
    }
    g.horizonY = o.value("horizonY").toDouble(0);
    if (o.contains("vp1"))
        g.vp1 = pointFromJson(o.value("vp1"));
    if (o.contains("vp2"))
        g.vp2 = pointFromJson(o.value("vp2"));
    if (o.contains("vp3"))
        g.vp3 = pointFromJson(o.value("vp3"));
    const QColor c = colorFromString(o.value("color").toString());
    if (c.isValid())
        g.color = c;
    return g;
}

QJsonObject replayCheckpoint(const Scene &scene)
{
    QScopedValueRollback<bool> precision(exactCoordinates, true);
    return sceneToJson(scene);
}

QJsonObject sceneToJson(const Scene &scene)
{
    QJsonArray palettes;
    for (const Palette &p : scene.palettes.palettes)
        palettes.append(paletteToJson(p));
    QJsonArray layers;
    for (const auto &l : scene.root->children)
        layers.append(layerToJson(*l));
    QJsonArray guides;
    for (const Guide &g : scene.guides)
        guides.append(guideToJson(g));
    const QJsonObject s { { "name", scene.name }, { "width", scene.width },
        { "height", scene.height }, { "fps", scene.fps }, { "frameCount", scene.frameCount },
        { "background", colorToString(scene.backgroundColor) }, { "palettes", palettes },
        { "camera", transformToJson(scene.camera) }, { "guides", guides }, { "layers", layers } };
    QJsonObject sceneObj = s;
    // A recording is of what is drawn: it would pack the sound at every step.
    if (!scene.sound.isEmpty() && !omitDrawings)
        sceneObj["sound"] = detail::soundToJson(scene.sound, hooks ? hooks->soundOut : nullptr);
    {
        const CameraShake &cs = scene.cameraShake;
        sceneObj["cameraShake"]
            = QJsonObject { { "enabled", cs.enabled }, { "amplitude", cs.amplitude },
                  { "rotation", cs.rotation }, { "frequency", cs.frequency }, { "seed", cs.seed },
                  { "start", cs.startFrame }, { "end", cs.endFrame }, { "decay", cs.decay } };
    }
    if (!scene.rig.isDefault())
        sceneObj["cameraRig"] = scene.rig.toJson();
    {
        const Timesheet &ts = scene.timesheet;
        QJsonArray dialogue;
        for (const DialogueEntry &d : ts.dialogue)
            dialogue.append(QJsonObject { { "uid", idToString(d.uid) }, { "start", d.start },
                { "end", d.end }, { "speaker", d.speaker }, { "text", d.text } });
        auto mapToJson = [](const QMap<int, QString> &m) {
            QJsonObject o;
            for (auto it = m.cbegin(); it != m.cend(); ++it)
                o[QString::number(it.key())] = it.value();
            return o;
        };
        sceneObj["timesheet"]
            = QJsonObject { { "dialogue", dialogue }, { "camera", mapToJson(ts.cameraNotes) },
                  { "memos", mapToJson(ts.memos) }, { "framesPerSheet", ts.framesPerSheet } };
        if (!scene.colourModel.isEmpty())
            sceneObj["colourModel"] = QJsonObject { { "name", scene.colourModel.name },
                { "png", imageToBase64(scene.colourModel.image) } };
        if (!scene.layerSets.isEmpty()) {
            QJsonArray sets;
            for (const LayerSet &set : scene.layerSets) {
                QJsonArray entries;
                for (const LayerSet::Entry &e : set.entries)
                    entries.append(QJsonObject { { "uid", idToString(e.uid) },
                        { "visible", e.visible }, { "opacity", e.opacity } });
                sets.append(QJsonObject { { "name", set.name }, { "layers", entries } });
            }
            sceneObj["layerSets"] = sets;
        }
        if (!scene.nodes.isEmpty())
            sceneObj["nodes"] = nodesToJson(scene.nodes);
        const CutInfo &c = scene.cut;
        sceneObj["cut"] = QJsonObject { { "title", c.title }, { "episode", c.episode },
            { "part", c.part }, { "scene", c.scene }, { "cut", c.cut }, { "artist", c.artist },
            { "memo", c.memo }, { "slate", c.slateOnRenders } };
        if (c.workSeconds > 0) {
            QJsonObject cut = sceneObj["cut"].toObject();
            cut["workSeconds"] = double(c.workSeconds);
            sceneObj["cut"] = cut;
        }
        if (c.lengthLocked) {
            QJsonObject cut = sceneObj["cut"].toObject();
            cut["lengthLocked"] = true;
            sceneObj["cut"] = cut;
        }
    }
    sceneObj["timelineName"] = scene.timelineName;
    {
        const TimelineMarks &m = scene.marks;
        QJsonArray flags;
        for (const FrameFlag &f : m.flags)
            flags.append(QJsonObject { { "frame", f.frame }, { "name", f.name },
                { "colour", f.colour.isValid() ? colorToString(f.colour) : QString() } });
        if (!flags.isEmpty())
            sceneObj["flags"] = flags;
        if (m.playStart >= 0 || m.playEnd >= 0)
            sceneObj["playRange"] = QJsonArray { m.playStart, m.playEnd };
        if (m.followContent)
            sceneObj["rangeFollowsContent"] = true;
        if (m.locked)
            sceneObj["flagsLocked"] = true;
    }
    if (scene.kind != ProjectKind::Animation)
        sceneObj["kind"] = projectKindId(scene.kind);
    if (!scene.pageOrder.isEmpty())
        sceneObj["pageOrder"] = QJsonArray::fromStringList(scene.pageOrder);
    if (scene.symbol) {
        sceneObj["symbol"] = idToString(scene.symbolId);
        if (!scene.symbolFolder.isEmpty())
            sceneObj["symbolFolder"] = scene.symbolFolder;
    }
    if (!scene.pageNotes.isEmpty())
        sceneObj["pageNotes"] = scene.pageNotes;
    if (scene.pageSeconds > 0)
        sceneObj["pageSeconds"] = scene.pageSeconds;
    if (!scene.shotAction.isEmpty())
        sceneObj["shotAction"] = scene.shotAction;
    if (!scene.shotDialogue.isEmpty())
        sceneObj["shotDialogue"] = scene.shotDialogue;
    QJsonArray timelines;
    for (const auto &[name, other] : scene.otherTimelines)
        timelines.append(sceneToJson(*other).value("scene"));
    if (!timelines.isEmpty())
        sceneObj["otherTimelines"] = timelines;
    // Prevent older readers silently dropping inactive timelines on re-save.
    return { { "format", "widerpro" }, { "version", timelines.isEmpty() ? 1 : kFormatVersion },
        { "scene", sceneObj } };
}

std::unique_ptr<Scene> sceneFromJson(const QJsonObject &root, QString *error)
{
    if (root.value("format").toString() != QLatin1String("widerpro")) {
        setError(error, tr("This is not a WiderPro project file."));
        return nullptr;
    }
    if (root.value("version").toInt() > kFormatVersion) {
        setError(error, tr("This project was saved by a newer version of WiderPro."));
        return nullptr;
    }
    const QJsonObject s = root.value("scene").toObject();
    auto scene = std::make_unique<Scene>();
    if (s.contains("sound") && !detail::readSound(s.value("sound").toObject(), scene->sound,
            hooks ? hooks->soundIn : nullptr, error))
        return nullptr;
    scene->timelineName = s.value("timelineName").toString(scene->timelineName).trimmed();
    if (scene->timelineName.isEmpty())
        scene->timelineName = QStringLiteral("Timeline 1");
    if (s.contains("otherTimelines") && !s.value("otherTimelines").isArray()) {
        setError(error, tr("The timeline list is damaged."));
        return nullptr;
    }
    for (const auto &v : s.value("otherTimelines").toArray()) {
        const auto data = v.toObject();
        const auto name = data.value("timelineName").toString().trimmed();
        if (name.isEmpty() || name == scene->timelineName || scene->otherTimelines.contains(name)
            || data.contains("otherTimelines") || !data.value("layers").isArray()) {
            setError(error, tr("The project has invalid or duplicate timelines."));
            return nullptr;
        }
        auto other = sceneFromJson({ { "format", "widerpro" }, { "scene", data } }, error);
        if (!other)
            return nullptr;
        scene->otherTimelines.emplace(name, std::move(other));
    }
    scene->kind = projectKindFromId(s.value("kind").toString());
    for (const auto &v : s.value("pageOrder").toArray())
        scene->pageOrder << v.toString();
    scene->pageNotes = s.value("pageNotes").toString();
    scene->pageSeconds = std::clamp(s.value("pageSeconds").toDouble(), 0.0, 600.0);
    scene->shotAction = s.value("shotAction").toString().left(20000);
    scene->shotDialogue = s.value("shotDialogue").toString().left(20000);
    scene->name = s.value("name").toString(scene->name);
    scene->width = std::clamp(s.value("width").toInt(1920), 16, 16384);
    scene->height = std::clamp(s.value("height").toInt(1080), 16, 16384);
    scene->fps = std::clamp(s.value("fps").toDouble(24), 1.0, 120.0);
    scene->frameCount = std::clamp(s.value("frameCount").toInt(48), 1, 100000);
    const QColor bg = colorFromString(s.value("background").toString());
    scene->backgroundColor = bg.isValid() ? bg : QColor(Qt::white);
    for (const QJsonValue &v : s.value("palettes").toArray())
        scene->palettes.palettes.push_back(paletteFromJson(v.toObject()));
    scene->camera = transformFromJson(s.value("camera").toObject());
    for (const QJsonValue &v : s.value("flags").toArray()) {
        const QJsonObject o = v.toObject();
        scene->marks.flags.push_back({ std::clamp(o.value("frame").toInt(), 0, 99999),
            o.value("name").toString(), colorFromString(o.value("colour").toString()) });
    }
    if (const QJsonArray r = s.value("playRange").toArray(); r.size() == 2) {
        scene->marks.playStart = std::clamp(r[0].toInt(-1), -1, 99999);
        scene->marks.playEnd = std::clamp(r[1].toInt(-1), -1, 99999);
    }
    scene->marks.followContent = s.value("rangeFollowsContent").toBool();
    scene->marks.locked = s.value("flagsLocked").toBool();
    {
        const QJsonObject sh = s.value("cameraShake").toObject();
        CameraShake &cs = scene->cameraShake;
        cs.enabled = sh.value("enabled").toBool(false);
        cs.amplitude = sh.value("amplitude").toDouble(cs.amplitude);
        cs.rotation = sh.value("rotation").toDouble(cs.rotation);
        cs.frequency = sh.value("frequency").toDouble(cs.frequency);
        cs.seed = sh.value("seed").toInt(cs.seed);
        cs.startFrame = sh.value("start").toInt(cs.startFrame);
        cs.endFrame = sh.value("end").toInt(cs.endFrame);
        cs.decay = sh.value("decay").toDouble(cs.decay);
    }
    scene->rig.fromJson(s.value("cameraRig").toObject());
    for (const QJsonValue &v : s.value("guides").toArray())
        scene->guides.push_back(guideFromJson(v.toObject()));
    {
        const QJsonObject ts = s.value("timesheet").toObject();
        for (const QJsonValue &v : ts.value("dialogue").toArray()) {
            const QJsonObject d = v.toObject();
            DialogueEntry e;
            e.uid = idFromString(d.value("uid").toString());
            if (!e.uid)
                e.uid = newUid();
            e.start = d.value("start").toInt();
            e.end = d.value("end").toInt();
            e.speaker = d.value("speaker").toString();
            e.text = d.value("text").toString();
            scene->timesheet.dialogue.push_back(e);
        }
        auto mapFromJson = [](const QJsonObject &o) {
            QMap<int, QString> m;
            for (auto it = o.begin(); it != o.end(); ++it)
                m.insert(it.key().toInt(), it.value().toString());
            return m;
        };
        scene->timesheet.cameraNotes = mapFromJson(ts.value("camera").toObject());
        scene->timesheet.memos = mapFromJson(ts.value("memos").toObject());
        scene->timesheet.framesPerSheet
            = std::clamp(ts.value("framesPerSheet").toInt(144), 24, 1000);
        const QJsonObject cm = s.value("colourModel").toObject();
        if (!cm.isEmpty()) {
            scene->colourModel.image = imageFromBase64(cm.value("png").toString());
            scene->colourModel.name = cm.value("name").toString();
        }
        const QJsonObject c = s.value("cut").toObject();
        scene->cut.title = c.value("title").toString();
        scene->cut.episode = c.value("episode").toString();
        scene->cut.part = c.value("part").toString();
        scene->cut.scene = c.value("scene").toString();
        scene->cut.cut = c.value("cut").toString();
        scene->cut.artist = c.value("artist").toString();
        scene->cut.memo = c.value("memo").toString();
        scene->cut.slateOnRenders = c.value("slate").toBool(false);
        scene->cut.lengthLocked = c.value("lengthLocked").toBool(false);
        scene->cut.workSeconds
            = qint64(std::clamp(c.value("workSeconds").toDouble(), 0.0, 1.e10));
    }
    for (const QJsonValue &v : s.value("layerSets").toArray()) {
        LayerSet set;
        set.name = v.toObject().value("name").toString().left(200);
        for (const QJsonValue &ev : v.toObject().value("layers").toArray()) {
            const QJsonObject eo = ev.toObject();
            set.entries.push_back({ idFromString(eo.value("uid").toString()),
                eo.value("visible").toBool(true),
                std::clamp(eo.value("opacity").toDouble(100.0), 0.0, 100.0) });
        }
        scene->layerSets.push_back(set);
    }
    scene->nodes = nodesFromJson(s.value("nodes").toObject());
    for (const QJsonValue &v : s.value("layers").toArray())
        scene->root->addChild(layerFromJson(v.toObject()));
    if (!rig::validTree(*scene->root)) {
        setError(error, tr("The character rig is damaged."));
        return nullptr;
    }
    scene->setFrameCount(scene->frameCount);
    scene->symbol = s.contains("symbol");
    scene->symbolId = idFromString(s.value("symbol").toString());
    scene->symbolFolder = s.value("symbolFolder").toString().left(200);
    symbols::link(*scene);
    return scene;
}

// Check embedded image fields before replacing the previous good file. Avoid
// walking stroke points, frame lists and arbitrary effect parameters.
static bool artworkEncoded(const QJsonObject &obj)
{
    if (obj.contains("png") && obj.value("png").toString().isEmpty())
        return false;
    for (auto key : {"scene", "layer", "colourModel", "mask", "art", "bitmap"}) {
        const auto v = obj.value(key);
        if (v.isObject() && !artworkEncoded(v.toObject()))
            return false;
    }
    for (auto key : {"otherTimelines", "layers", "children", "drawings", "art", "effects",
             "references"}) {
        for (const auto &v : obj.value(key).toArray())
            if (!artworkEncoded(v.toObject()))
                return false;
    }
    for (const auto &v : obj.value("sub").toObject())
        if (!artworkEncoded(v.toObject()))
            return false;
    return true;
}

static bool writeJson(const QJsonObject &obj, const QString &path, QString *error)
{
    if (!artworkEncoded(obj)) {
        setError(error, tr("An embedded image is too large or could not be encoded. The file was left unchanged."));
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(error, file.errorString());
        return false;
    }
    const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (bytes.isEmpty() || file.write(bytes) != bytes.size()) {
        setError(error, tr("Could not write the complete file. Check available disk space."));
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        setError(error, file.errorString());
        return false;
    }
    return true;
}

static bool readJson(const QString &path, QJsonObject *out, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, file.errorString());
        return false;
    }
    QJsonParseError perr;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        setError(error, tr("The file is damaged: %1").arg(perr.errorString()));
        return false;
    }
    *out = doc.object();
    return true;
}

static QString digest(const QJsonObject &obj)
{
    return QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(obj).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
}

// Keep links inside the project folder portable across moves and Save As.
// Runtime paths stay absolute. Loading never reads the linked artwork.
void detail::mapSources(QJsonObject &scene, const QDir &dir, bool saving)
{
    auto mapArray = [&](const QString &key) {
        QJsonArray data = scene.value(key).toArray();
        bool changed = false;
        for (qsizetype i = 0; i < data.size(); ++i) {
            QJsonObject child = data.at(i).toObject();
            const auto before = child;
            detail::mapSources(child, dir, saving);
            if (child != before) {
                data.replace(i, child);
                changed = true;
            }
        }
        if (changed)
            scene.insert(key,data);
    };
    mapArray(QStringLiteral("otherTimelines"));
    mapArray(QStringLiteral("layers"));
    mapArray(QStringLiteral("children"));
    const auto path = scene.value("fileSource").toString();
    if (path.isEmpty())
        return;
    if (saving) {
        const auto rel = dir.relativeFilePath(path);
        if (!rel.startsWith(QLatin1String("../")))
            scene["fileSource"] = rel;
    } else if (QDir::isRelativePath(path)) {
        scene["fileSource"] = QDir::cleanPath(dir.absoluteFilePath(path));
    }
}

// Worker threads for image coding: leaves a core for the UI.
QThreadPool *detail::codecPool()
{
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool; // Never destroyed: safe during exit
        p->setMaxThreadCount(std::max(1, QThread::idealThreadCount() - 1));
        return p;
    }();
    return pool;
}

bool saveScene(const Scene &scene, const QString &path, QString *error, const Progress &progress)
{
    return saveProject(scene, path, {}, error, progress);
}

bool saveSceneText(
    const Scene &scene, const QString &path, QString *error, const Progress &progress)
{
    // Build the project text once with small tokens for the pictures, then
    // stream it to the file with each picture put in place, hashing on the
    // way. The result is exactly QJsonDocument's compact form.
    EmbeddedImages art;
    QByteArray text;
    {
        const QScopedValueRollback<EmbeddedImages *> collect(collectImages, &art);
        auto project = sceneToJson(scene);
        auto data = project.value("scene").toObject();
        detail::mapSources(data, QFileInfo(path).absoluteDir(), true);
        project["scene"] = data;
        text = QJsonDocument(project).toJson(QJsonDocument::Compact);
    }
    const auto fail = [&](const QString &message) {
        setError(error, message);
        return false;
    };
    if (text.isEmpty())
        return fail(tr("Could not write the complete file. Check available disk space."));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(file.errorString());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    bool written = true;
    const auto put = [&](QByteArrayView bytes) {
        hash.addData(bytes);
        written = written && file.write(bytes.data(), bytes.size()) == bytes.size();
    };
    // JSON members are sorted, so the pictures appear in another order than
    // they were collected in. Find each token in the text.
    struct Slot {
        qsizetype pos, size, image;
    };
    QList<Slot> places;
    const QByteArray prefix = art.token(-1);
    for (qsizetype pos = text.indexOf(prefix); pos >= 0;) {
        const qsizetype digits = pos + prefix.size();
        const qsizetype end = text.indexOf('@', digits);
        places.append({ pos, end + 1 - pos, text.mid(digits, end - digits).toLongLong() });
        pos = text.indexOf(prefix, end);
    }
    const qsizetype window = 4 * detail::codecPool()->maxThreadCount();
    qsizetype at = 0;
    for (qsizetype i = 0; i < places.size(); i += window) {
        if (progress && !progress(double(i) / double(places.size())))
            return fail(tr("Cancelled."));
        const auto batch = places.mid(i, window);
        const auto encoded = QtConcurrent::blockingMapped<QList<QByteArray>>(detail::codecPool(), batch,
            [&art](const Slot &slot) { return encodedPng(art.images.at(slot.image)).toBase64(); });
        for (qsizetype k = 0; k < batch.size(); ++k) {
            if (encoded.at(k).isEmpty())
                return fail(tr("An embedded image is too large or could not be encoded. The file "
                               "was left unchanged."));
            put(QByteArrayView(text).sliced(at, batch[k].pos - at));
            put(encoded.at(k));
            at = batch[k].pos + batch[k].size;
        }
    }
    // The checksum covers the project without the checksum itself.
    put(QByteArrayView(text).sliced(at, text.size() - 1 - at));
    hash.addData("}");
    const QByteArray tail = ",\"sha256\":\"" + hash.result().toHex() + "\"}";
    written = written && file.write(tail) == tail.size();
    if (!written) {
        file.cancelWriting();
        return fail(tr("Could not write the complete file. Check available disk space."));
    }
    if (!file.commit())
        return fail(file.errorString());
    if (progress)
        progress(1.0);
    return true;
}

// Finds the checksum member near the end of a project file and compares it
// with the bytes around it. Files this app wrote pass without parsing.
static bool rawChecksumMatches(const QByteArray &bytes)
{
    constexpr int kMember = 10 + 64 + 2; // "sha256":"<64 hex>" with its comma
    const qsizetype key = bytes.lastIndexOf(",\"sha256\":\"");
    if (key < 0 || key + kMember > bytes.size() || bytes.at(key + 11 + 64) != '"')
        return false;
    const QByteArray saved = bytes.mid(key + 11, 64);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayView(bytes).first(key));
    hash.addData(QByteArrayView(bytes).sliced(key + 11 + 65));
    return hash.result().toHex() == saved;
}

std::unique_ptr<Scene> loadScene(const QString &path, QString *error, const Progress &progress)
{
    if (isProjectContainer(path))
        return loadProject(path, nullptr, nullptr, error, progress);
    const auto fail = [&](const QString &message) -> std::unique_ptr<Scene> {
        setError(error, message);
        return nullptr;
    };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(file.errorString());
    QByteArray bytes = file.readAll();
    file.close();
    const bool verified = rawChecksumMatches(bytes);

    // Lift the pictures out of the text before parsing: they are nearly all
    // of a painted project, and this way they decode in parallel. A quote
    // inside a JSON string is always escaped, so the pattern only matches a
    // real member.
    EmbeddedImages art;
    QList<QByteArrayView> pictures;
    QByteArray text;
    {
        const QByteArray pattern = "\"png\":\"iVBORw0KGgo";
        constexpr qsizetype kMemberStart = 7; // "png":"
        qsizetype at = 0;
        for (;;) {
            const qsizetype hit = bytes.indexOf(pattern, at);
            const qsizetype start = hit + kMemberStart;
            const qsizetype end = hit < 0 ? -1 : bytes.indexOf('"', start);
            if (end < 0)
                break;
            text.append(QByteArrayView(bytes).sliced(at, start - at));
            text.append(art.token(pictures.size()));
            pictures.append(QByteArrayView(bytes).sliced(start, end - start));
            at = end;
        }
        text.append(QByteArrayView(bytes).sliced(at));
    }
    QJsonParseError parse;
    QJsonObject obj = QJsonDocument::fromJson(text, &parse).object();
    if (parse.error != QJsonParseError::NoError)
        return fail(tr("The file is damaged: %1").arg(parse.errorString()));
    text.clear();
    if (obj.contains("sha256")) {
        const QString saved = obj.take("sha256").toString();
        if (!verified) {
            // Not our exact bytes (reformatted by another program, perhaps):
            // compare the canonical form before calling it damaged.
            auto whole = QJsonDocument::fromJson(bytes).object();
            whole.remove("sha256");
            if (saved != digest(whole))
                return fail(tr("Project integrity check failed. Try a backup or an earlier "
                               "numbered save."));
        }
    }
    auto data = obj.value("scene").toObject();
    if (!data.value("layers").isArray())
        return fail(tr("The project is missing its layer list."));

    const qsizetype window = 8 * detail::codecPool()->maxThreadCount();
    for (qsizetype i = 0; i < pictures.size(); i += window) {
        if (progress && !progress(double(i) / double(pictures.size())))
            return fail(tr("Cancelled."));
        art.images += QtConcurrent::blockingMapped<QList<QImage>>(detail::codecPool(),
            pictures.mid(i, window), [](QByteArrayView base64) {
                return decodePng(QByteArray::fromBase64(
                    QByteArray::fromRawData(base64.data(), base64.size())));
            });
    }
    pictures.clear();
    bytes = {};
    detail::mapSources(data, QFileInfo(path).absoluteDir(), false);
    obj["scene"] = data;
    const QScopedValueRollback<const EmbeddedImages *> decode(decodedImages, &art);
    auto scene = sceneFromJson(obj, error);
    if (progress)
        progress(1.0);
    return scene;
}

bool saveTemplate(
    const Layer &layer, const PaletteList &palettes, const QString &path, QString *error)
{
    QJsonArray pals;
    for (const Palette &p : palettes.palettes)
        pals.append(paletteToJson(p));
    const QJsonObject obj { { "format", "widerpro-template" }, { "version", kFormatVersion },
        { "layer", layerToJson(layer) }, { "palettes", pals } };
    return writeJson(obj, path, error);
}

std::unique_ptr<Layer> loadTemplate(const QString &path, PaletteList *palettesOut, QString *error)
{
    QJsonObject obj;
    if (!readJson(path, &obj, error))
        return nullptr;
    if (obj.value("format").toString() != QLatin1String("widerpro-template")) {
        setError(error, tr("This is not a WiderPro template."));
        return nullptr;
    }
    if (palettesOut)
        for (const QJsonValue &v : obj.value("palettes").toArray())
            palettesOut->palettes.push_back(paletteFromJson(v.toObject()));
    return layerFromJson(obj.value("layer").toObject());
}

bool savePalette(const Palette &palette, const QString &path, QString *error)
{
    QJsonObject obj = paletteToJson(palette);
    obj["format"] = "widerpro-palette";
    return writeJson(obj, path, error);
}

bool loadPalette(const QString &path, Palette *out, QString *error)
{
    QJsonObject obj;
    if (!readJson(path, &obj, error))
        return false;
    if (obj.value("format").toString() != QLatin1String("widerpro-palette")) {
        setError(error, tr("This is not a WiderPro palette."));
        return false;
    }
    *out = paletteFromJson(obj);
    return true;
}

} // namespace wp::io
