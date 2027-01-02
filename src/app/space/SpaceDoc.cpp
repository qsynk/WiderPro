#include "app/space/SpaceDoc.h"

#include "core/Document.h"
#include "core/Scene.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace wp::space {

Vec operator+(const Vec &a, const Vec &b) { return { a[0] + b[0], a[1] + b[1], a[2] + b[2] }; }
Vec operator-(const Vec &a, const Vec &b) { return { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; }
Vec operator*(const Vec &a, double k) { return { a[0] * k, a[1] * k, a[2] * k }; }
double dot(const Vec &a, const Vec &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec &a, const Vec &b)
{
    return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
}
double length(const Vec &a) { return std::sqrt(dot(a, a)); }
Vec normalised(const Vec &a)
{
    const double l = length(a);
    return l > 1e-12 ? a * (1.0 / l) : Vec { 0, 0, 0 };
}
Vec vecOf(const QJsonValue &v)
{
    const QJsonArray a = v.toArray();
    return { a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble() };
}
namespace {
    QString num(double v)
    {
        return QString::number(std::abs(v) < 1e-9 ? 0.0 : v, 'g', 9);
    }
}
QString words(const Vec &v)
{
    return num(v[0]) + QLatin1Char(' ') + num(v[1]) + QLatin1Char(' ') + num(v[2]);
}
QString commas(const Vec &v)
{
    return num(v[0]) + QLatin1Char(',') + num(v[1]) + QLatin1Char(',') + num(v[2]);
}
QString quoted(const QString &name)
{
    QString n = name;
    n.remove(QLatin1Char('"'));
    n.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return QLatin1Char('"') + n + QLatin1Char('"');
}

bool isSpaceLayer(const Layer *layer)
{
    return layer && layer->type == LayerType::Generator
        && layer->generator.type == GeneratorSettings::Type::Space3D && layer->generator.space;
}

namespace {
    const Layer *firstSpace(const Layer &folder, bool hidden = false)
    {
        for (const auto &child : folder.children) {
            if (!hidden && (!child->visible || child->locked))
                continue;
            if (isSpaceLayer(child.get()))
                return child.get();
            if (const Layer *inside = firstSpace(*child, hidden))
                return inside;
        }
        return nullptr;
    }
}

Uid activeLayer(const Document &doc)
{
    if (const Layer *current = doc.currentLayer(); isSpaceLayer(current))
        return current->uid;
    const Layer *found = firstSpace(*doc.rootLayer());
    return found ? found->uid : 0;
}

Uid viewLayer(const Document &doc)
{
    if (const Uid shown = activeLayer(doc))
        return shown;
    const Layer *found = firstSpace(*doc.rootLayer(), true);
    return found ? found->uid : 0;
}

Uid ensureLayer(Document &doc)
{
    if (const Uid there = activeLayer(doc)) {
        doc.setCurrentLayer(there);
        return there;
    }
    return addSpaceLayer(doc);
}

Uid addSpaceLayer(Document &doc)
{
    // Under the layer drawn on, which then lies over the picture.
    Layer *current = doc.currentLayer();
    Uid parent = doc.rootLayer()->uid;
    int index = int(doc.rootLayer()->children.size());
    if (current && current->parent) {
        parent = current->parent->uid;
        index = current->indexInParent() + 1;
    }
    auto layer = std::make_unique<Layer>(LayerType::Generator,
        doc.scene().uniqueLayerName(QCoreApplication::translate("wp::Space", "3D")));
    layer->generator.type = GeneratorSettings::Type::Space3D;
    layer->generator.space = Scene3D::create();
    Layer *made = doc.insertLayer(
        std::move(layer), parent, index, QCoreApplication::translate("wp::Space", "Add 3D Layer"));
    if (!made)
        return 0;
    doc.setCurrentLayer(made->uid);
    return made->uid;
}

std::shared_ptr<const Scene3D> posed(const Layer &layer, double frame)
{
    const GeneratorSettings &g = layer.generator;
    if (!g.space || (g.tracks.isEmpty() && !g.space->runs()))
        return g.space;
    auto copy = g.space->clone();
    QString all = QStringLiteral("set frame %1\n").arg(frame);
    for (auto it = g.tracks.cbegin(); it != g.tracks.cend(); ++it)
        all += QStringLiteral("set %1 %2\n").arg(quoted(it.key()), num(it->valueAt(frame)));
    // All at once; where something no longer exists, one by one.
    if (!copy->apply(all))
        for (const QString &line : all.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            copy->apply(line);
    return copy;
}

QJsonObject outline(const Scene3D &space)
{
    return space.query(QStringLiteral("outline"));
}

QJsonArray objects(const Scene3D &space)
{
    return outline(space).value(QLatin1String("objects")).toArray();
}

QJsonObject object(const Scene3D &space, int id)
{
    if (id <= 0)
        return {};
    return space.query(QStringLiteral("object %1").arg(id));
}

int currentObject(const Scene3D &space)
{
    return space.query(QStringLiteral("selection")).value(QLatin1String("obj")).toInt();
}

bool isFigure(const QJsonObject &o)
{
    return o.value(QLatin1String("type")).toString() == QLatin1String("figure");
}

QJsonArray bones(const Scene3D &space, int id)
{
    if (id <= 0)
        return {};
    return space.query(QStringLiteral("bones %1").arg(id)).value(QLatin1String("bones")).toArray();
}

namespace {

    // Every value a key can hold, by its path.
    QMap<QString, double> values(const Scene3D &space)
    {
        static const char axis[3] = { 'x', 'y', 'z' };
        QMap<QString, double> out;
        const QJsonObject all = outline(space);
        for (const QJsonValue &v : all.value(QLatin1String("objects")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString name = o.value(QLatin1String("name")).toString();
            const QString base = QStringLiteral("obj/%1/").arg(name);
            for (const char *what : { "pos", "rot", "scl" }) {
                const Vec n = vecOf(o.value(QLatin1String(what)));
                for (int i = 0; i < 3; ++i)
                    out.insert(base + QLatin1String(what) + QLatin1Char('/') + QLatin1Char(axis[i]), n[i]);
            }
            out.insert(base + QStringLiteral("visible"), o.value(QLatin1String("visible")).toBool() ? 1 : 0);
            // Faces: every shape there is to move, so that it can be keyed.
            const QJsonObject weights = o.value(QLatin1String("weights")).toObject();
            for (const QJsonValue &s : o.value(QLatin1String("shapes")).toArray())
                out.insert(base + QStringLiteral("shape/") + s.toString(), weights.value(s.toString()).toDouble());
            for (const QJsonValue &list : o.value(QLatin1String("expression_shapes")).toObject())
                for (const QJsonValue &s : list.toArray()) {
                    const QString shape = s.toArray().at(0).toString();
                    out.insert(base + QStringLiteral("shape/") + shape, weights.value(shape).toDouble());
                }
            if (!isFigure(o))
                continue;
            for (const QJsonValue &bv : bones(space, o.value(QLatin1String("id")).toInt())) {
                const QJsonObject b = bv.toObject();
                const QString bone = QStringLiteral("bone/%1/%2/").arg(name, b.value(QLatin1String("name")).toString());
                const Vec turn = vecOf(b.value(QLatin1String("pose"))), move = vecOf(b.value(QLatin1String("move")));
                for (int i = 0; i < 3; ++i)
                    out.insert(bone + QLatin1Char(axis[i]), turn[i]);
                if (b.value(QLatin1String("parent")).toInt() < 0)
                    for (int i = 0; i < 3; ++i)
                        out.insert(bone + QLatin1Char('p') + QLatin1Char(axis[i]), move[i]);
            }
        }
        const QJsonObject camera = all.value(QLatin1String("camera")).toObject();
        for (const char *what : { "eye", "target" }) {
            const Vec n = vecOf(camera.value(QLatin1String(what)));
            for (int i = 0; i < 3; ++i)
                out.insert(QStringLiteral("cam/%1/%2").arg(QLatin1String(what)).arg(QLatin1Char(axis[i])), n[i]);
        }
        for (const char *what : { "lens", "roll", "ortho" })
            out.insert(QStringLiteral("cam/") + QLatin1String(what), camera.value(QLatin1String(what)).toDouble());
        const QJsonArray shift = camera.value(QLatin1String("shift")).toArray();
        out.insert(QStringLiteral("cam/shift/x"), shift.at(0).toDouble());
        out.insert(QStringLiteral("cam/shift/y"), shift.at(1).toDouble());
        return out;
    }

    // The same angle, as near to `before` as it can be said.
    double unwound(double angle, double before)
    {
        return angle + 360.0 * std::round((before - angle) / 360.0);
    }

    bool isAngle(const QString &path)
    {
        return (path.startsWith(QLatin1String("bone/")) && !path.section(QLatin1Char('/'), -1).startsWith(QLatin1Char('p')))
            || path.contains(QLatin1String("/rot/")) || path == QLatin1String("cam/roll");
    }

    // The part of a path that keys go together for: "bone/Mannequin", "obj/Cube".
    QString owner(const QString &path)
    {
        const QString kind = path.section(QLatin1Char('/'), 0, 0);
        if (kind == QLatin1String("cam"))
            return kind;
        return path.section(QLatin1Char('/'), 1, 1);
    }

} // namespace

void commit(Document &doc, Uid layer, std::shared_ptr<Scene3D> next, const QString &text,
    const QString &mergeKey)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l) || !next)
        return;
    const int frame = doc.currentFrame();
    QMap<QString, AnimatedValue> tracks = l->generator.tracks;
    if (!tracks.isEmpty()) {
        const QMap<QString, double> before = values(*posed(*l, frame));
        const QMap<QString, double> after = values(*next);
        const bool animation = doc.scene().kind == ProjectKind::Animation;
        QSet<QString> keyed;
        QMap<QString, QSet<int>> frames; // Where each owner has keys
        for (auto it = tracks.cbegin(); it != tracks.cend(); ++it) {
            keyed.insert(owner(it.key()));
            for (auto k = it->keys().cbegin(); k != it->keys().cend(); ++k)
                frames[owner(it.key())].insert(k.key());
        }
        for (auto it = after.cbegin(); it != after.cend(); ++it) {
            const bool changed = !before.contains(it.key())
                || std::abs(before.value(it.key()) - it.value()) > 1e-6;
            auto track = tracks.find(it.key());
            if (!changed)
                continue;
            if (track == tracks.end()) {
                if (!animation || !keyed.contains(owner(it.key())) || !before.contains(it.key()))
                    continue;
                // A new value among keyed ones: it keeps the old one at their
                // frames.
                track = tracks.insert(it.key(), AnimatedValue(before.value(it.key())));
                for (const int k : std::as_const(frames[owner(it.key())]))
                    track->setKey(k, before.value(it.key()));
            }
            double value = it.value();
            if (isAngle(it.key()))
                value = unwound(value, track->valueAt(frame));
            if (animation || track->hasKey(frame))
                track->setKey(frame, value);
            else
                // Not an animation: a value with keys is simply replaced.
                *track = AnimatedValue(value);
        }
    }
    std::shared_ptr<const Scene3D> kept = std::move(next);
    doc.modifyLayer(
        layer, text,
        [&](Layer &x) {
            x.generator.space = kept;
            x.generator.tracks = tracks;
        },
        mergeKey);
}

bool edit(Document &doc, Uid layer, const QString &script, const QString &text, QString *error,
    const QString &mergeKey)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l)) {
        if (error)
            *error = QCoreApplication::translate("wp::Space", "This is not a 3D layer.");
        return false;
    }
    auto next = posed(*l, doc.currentFrame())->edited(script, error);
    if (!next)
        return false;
    commit(doc, layer, std::move(next), text, mergeKey);
    return true;
}

namespace {

    QStringList ownPaths(const Scene3D &space, int id, const QMap<QString, double> &all)
    {
        const QString name = object(space, id).value(QLatin1String("name")).toString();
        QStringList out;
        const QString obj = QStringLiteral("obj/%1/").arg(name), bone = QStringLiteral("bone/%1/").arg(name);
        for (auto it = all.cbegin(); it != all.cend(); ++it) {
            if (it.key().startsWith(bone)
                || (it.key().startsWith(obj) && !it.key().endsWith(QLatin1String("visible"))
                    && !it.key().contains(QLatin1String("/scl/"))))
                out << it.key();
        }
        return out;
    }

} // namespace

bool keyObject(Document &doc, Uid layer, int id)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l) || id <= 0)
        return false;
    const int frame = doc.currentFrame();
    const auto now = posed(*l, frame);
    const QMap<QString, double> all = values(*now);
    const QStringList paths = ownPaths(*now, id, all);
    if (paths.isEmpty())
        return false;
    QMap<QString, AnimatedValue> tracks = l->generator.tracks;
    for (const QString &path : paths) {
        auto track = tracks.find(path);
        if (track == tracks.end())
            track = tracks.insert(path, AnimatedValue(all.value(path)));
        double value = all.value(path);
        if (isAngle(path))
            value = unwound(value, track->valueAt(frame));
        track->setKey(frame, value);
    }
    doc.modifyLayer(layer, QCoreApplication::translate("wp::Space", "Key Pose"),
        [&](Layer &x) { x.generator.tracks = tracks; });
    return true;
}

namespace {

    const char *const kCameraPaths[] = { "cam/eye/x", "cam/eye/y", "cam/eye/z", "cam/target/x", "cam/target/y",
        "cam/target/z", "cam/lens" };

} // namespace

bool keyCamera(Document &doc, Uid layer)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l))
        return false;
    const int frame = doc.currentFrame();
    const QMap<QString, double> all = values(*posed(*l, frame));
    QMap<QString, AnimatedValue> tracks = l->generator.tracks;
    for (const char *path : kCameraPaths) {
        const QString name = QLatin1String(path);
        auto track = tracks.find(name);
        if (track == tracks.end())
            track = tracks.insert(name, AnimatedValue(all.value(name)));
        track->setKey(frame, all.value(name));
    }
    doc.modifyLayer(layer, QCoreApplication::translate("wp::Space", "Key View"),
        [&](Layer &x) { x.generator.tracks = tracks; });
    return true;
}

bool keyValues(Document &doc, Uid layer, const QStringList &paths)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l))
        return false;
    const int frame = doc.currentFrame();
    const QMap<QString, double> all = values(*posed(*l, frame));
    QMap<QString, AnimatedValue> tracks = l->generator.tracks;
    for (const QString &name : paths) {
        if (!all.contains(name))
            return false;
        auto track = tracks.find(name);
        if (track == tracks.end())
            track = tracks.insert(name, AnimatedValue(all.value(name)));
        track->setKey(frame, all.value(name));
    }
    doc.modifyLayer(layer, QCoreApplication::translate("wp::Space", "Key Light"),
        [&](Layer &x) { x.generator.tracks = tracks; });
    return true;
}

bool turntable(Document &doc, Uid layer)
{
    const Layer *l = doc.scene().findLayer(layer);
    const int frames = doc.scene().frameCount;
    if (!isSpaceLayer(l) || frames < 2)
        return false;
    const QMap<QString, double> all = values(*posed(*l, doc.currentFrame()));
    const double x = all.value(QStringLiteral("cam/eye/x")) - all.value(QStringLiteral("cam/target/x"));
    const double z = all.value(QStringLiteral("cam/eye/z")) - all.value(QStringLiteral("cam/target/z"));
    QMap<QString, AnimatedValue> tracks = l->generator.tracks;
    // Height, target and lens stay as they are now.
    for (const char *path : kCameraPaths)
        tracks.insert(QLatin1String(path), AnimatedValue(all.value(QLatin1String(path))));
    // A key about every other frame of a short turn keeps the circle round.
    const int steps = std::min(frames, 48);
    AnimatedValue ex(all.value(QStringLiteral("cam/eye/x"))), ez(all.value(QStringLiteral("cam/eye/z")));
    for (int i = 0; i < steps; ++i) {
        const int at = int(std::lround(double(i) * frames / steps));
        // The frame after the last would be the first again.
        const double a = 2 * 3.14159265358979323846 * at / frames;
        ex.setKey(at, all.value(QStringLiteral("cam/target/x")) + x * std::cos(a) + z * std::sin(a));
        ez.setKey(at, all.value(QStringLiteral("cam/target/z")) - x * std::sin(a) + z * std::cos(a));
    }
    tracks.insert(QStringLiteral("cam/eye/x"), ex);
    tracks.insert(QStringLiteral("cam/eye/z"), ez);
    doc.modifyLayer(layer, QCoreApplication::translate("wp::Space", "Turntable"),
        [&](Layer &x2) { x2.generator.tracks = tracks; });
    return true;
}

bool removeKeys(Document &doc, Uid layer, int id)
{
    const Layer *l = doc.scene().findLayer(layer);
    if (!isSpaceLayer(l) || id <= 0)
        return false;
    const int frame = doc.currentFrame();
    const auto now = posed(*l, frame);
    QMap<QString, AnimatedValue> tracks = l->generator.tracks;
    bool any = false;
    for (const QString &path : ownPaths(*now, id, values(*now))) {
        auto track = tracks.find(path);
        if (track == tracks.end() || !track->hasKey(frame))
            continue;
        any = true;
        track->removeKey(frame);
        if (!track->isAnimated())
            tracks.erase(track);
    }
    if (any)
        doc.modifyLayer(layer, QCoreApplication::translate("wp::Space", "Remove Pose Key"),
            [&](Layer &x) { x.generator.tracks = tracks; });
    return any;
}

bool hasKeys(const Layer &layer, const Scene3D &space, int id)
{
    const QString name = object(space, id).value(QLatin1String("name")).toString();
    const QString obj = QStringLiteral("obj/%1/").arg(name), bone = QStringLiteral("bone/%1/").arg(name);
    for (auto it = layer.generator.tracks.cbegin(); it != layer.generator.tracks.cend(); ++it)
        if (it.key().startsWith(obj) || it.key().startsWith(bone))
            return true;
    return false;
}

QList<int> keyFrames(const Layer &layer)
{
    QList<int> out;
    for (auto it = layer.generator.tracks.cbegin(); it != layer.generator.tracks.cend(); ++it)
        for (auto k = it->keys().cbegin(); k != it->keys().cend(); ++k)
            if (!out.contains(k.key()))
                out << k.key();
    std::sort(out.begin(), out.end());
    return out;
}

bool hasKeyAt(const Layer &layer, int frame)
{
    return std::any_of(layer.generator.tracks.cbegin(), layer.generator.tracks.cend(),
        [frame](const AnimatedValue &v) { return v.hasKey(frame); });
}

void moveKeys(Document &doc, Uid layer, int from, int to)
{
    doc.modifyLayer(layer, QCoreApplication::translate("wp::Space", "Move Keyframe"), [&](Layer &l) {
        for (AnimatedValue &v : l.generator.tracks) {
            if (!v.hasKey(from))
                continue;
            if (v.hasKey(to))
                v.removeKey(to);
            v.moveKey(from, to);
        }
    });
}

QString framingScript(const Scene3D &space, const QSize &frame, int id, const double *azimuth,
    const double *elevation, double fill, const QRectF &area)
{
    Vec low { 1e30, 1e30, 1e30 }, high { -1e30, -1e30, -1e30 };
    const auto take = [&](const Vec &p) {
        for (int i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], p[i]);
            high[i] = std::max(high[i], p[i]);
        }
    };
    const QJsonObject all = outline(space);
    for (const QJsonValue &v : all.value(QLatin1String("objects")).toArray()) {
        const QJsonObject o = v.toObject();
        if ((id && o.value(QLatin1String("id")).toInt() != id) || !o.value(QLatin1String("visible")).toBool())
            continue;
        const QJsonArray box = o.value(QLatin1String("box")).toArray();
        // A posed figure is measured by its bones: its box is the rest one.
        if (isFigure(o)) {
            const double height = box.isEmpty() ? 1.7 : box.at(1).toArray().at(1).toDouble() - box.at(0).toArray().at(1).toDouble();
            for (const QJsonValue &b : bones(space, o.value(QLatin1String("id")).toInt()))
                for (const char *end : { "head", "tail" }) {
                    const Vec p = vecOf(b.toObject().value(QLatin1String(end)));
                    const double pad = std::max(0.02, height * 0.05);
                    take(p - Vec { pad, 0, pad });
                    take(p + Vec { pad, b.toObject().value(QLatin1String("human")).toString() == QLatin1String("head") ? pad * 2 : pad * 0.3, pad });
                }
        } else if (!box.isEmpty()) {
            take(vecOf(box.at(0)));
            take(vecOf(box.at(1)));
        }
    }
    if (low[0] > high[0])
        return {};
    const Vec middle = (low + high) * 0.5;
    const QJsonObject camera = all.value(QLatin1String("camera")).toObject();
    const Vec from = vecOf(camera.value(QLatin1String("eye"))) - vecOf(camera.value(QLatin1String("target")));
    const double pi = 3.14159265358979323846;
    const double az = azimuth ? *azimuth : std::atan2(from[0], from[2]) * 180 / pi;
    const double el = elevation ? *elevation
                                : std::asin(std::clamp(normalised(from)[1], -1.0, 1.0)) * 180 / pi;
    // The directions of the picture, and the distance at which every corner
    // of the box is inside it.
    const double a = az * pi / 180, e = el * pi / 180;
    const Vec back { std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e) };
    const Vec right { std::cos(a), 0, -std::sin(a) };
    const Vec up = cross(back, right);
    const double lens = camera.value(QLatin1String("lens")).toDouble(45);
    // Into `area` of the picture: smaller by its height, and moved there with
    // the camera's shift.
    const double width = std::max(1, frame.width()), height = std::max(1, frame.height());
    const QRectF in = area.isEmpty() ? QRectF(0, 0, width, height) : area;
    const double tall = 12.0 / lens * fill * in.height() / height; // Half of it, at 1 m
    const double wide = tall * in.width() / in.height();
    const QString shift = QStringLiteral(" shift=%1,%2")
                              .arg(num((width / 2 - in.center().x()) / height),
                                  num((in.center().y() - height / 2) / height));
    double dist = 0.1, size = 0.01;
    for (int i = 0; i < 8; ++i) {
        const Vec c { i & 1 ? high[0] : low[0], i & 2 ? high[1] : low[1], i & 4 ? high[2] : low[2] };
        const Vec d = c - middle;
        dist = std::max(dist, dot(d, back) + std::abs(dot(d, right)) / wide);
        dist = std::max(dist, dot(d, back) + std::abs(dot(d, up)) / tall);
        size = std::max(size, length(d));
    }
    if (camera.value(QLatin1String("ortho")).toDouble() > 0)
        return QStringLiteral("cam target=%1 az=%2 el=%3 dist=%4 ortho=%5%6")
            .arg(commas(middle), num(az), num(el), num(dist),
                num(size * 2.2 * std::max(height / in.height(), height / in.width())), shift);
    return QStringLiteral("cam target=%1 az=%2 el=%3 dist=%4%5")
        .arg(commas(middle), num(az), num(el), num(dist), shift);
}

WpSpaceView frameView(const QSize &frame)
{
    WpSpaceView v {};
    v.width = std::max(1, frame.width());
    v.height = std::max(1, frame.height());
    v.line_scale = 1.0;
    return v;
}

QTransform pictureToStage(const Document &doc, const Layer &layer, int frame)
{
    const Scene &s = doc.scene();
    return QTransform::fromTranslate(-s.width / 2.0, -s.height / 2.0) * layer.worldTransform(frame)
        * s.cameraMatrixAt(frame);
}

} // namespace wp::space
