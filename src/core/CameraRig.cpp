#include "core/CameraRig.h"

#include "core/Commands.h"
#include "core/Document.h"
#include "core/Scene.h"

#include <QCoreApplication>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QPainterPath>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp {

// The moves of further cameras are written by the project code, which knows
// how keys are stored.
namespace io {
    QJsonObject transformToJson(const LayerTransform &t);
    LayerTransform transformFromJson(const QJsonObject &o);
}

namespace {
    const char *const kMoveIds[] = { "push-in", "pull-out", "pan-left", "pan-right", "truck-in",
        "whip-pan", "zoom-burst", "arc-roll", "focus", "shake-small", "shake-strong", "handheld" };

    QRect paintedPixels(const QImage &image)
    {
        int top = -1, bottom = -1, left = image.width(), right = -1;
        const bool direct = image.format() == QImage::Format_ARGB32_Premultiplied
            || image.format() == QImage::Format_ARGB32;
        if (!direct)
            return image.rect();
        for (int y = 0; y < image.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            int x0 = 0;
            while (x0 < image.width() && qAlpha(row[x0]) < 8)
                ++x0;
            if (x0 == image.width())
                continue;
            int x1 = image.width() - 1;
            while (qAlpha(row[x1]) < 8)
                --x1;
            if (top < 0)
                top = y;
            bottom = y;
            left = std::min(left, x0);
            right = std::max(right, x1);
        }
        return top < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
    }

    // Scanning a picture is the slow part: once for each state of it.
    QRect paintedPixelsCached(const QImage &image)
    {
        static std::mutex mutex;
        static QHash<qint64, QRect> known;
        const std::lock_guard lock(mutex);
        if (const auto it = known.constFind(image.cacheKey()); it != known.cend())
            return *it;
        if (known.size() > 4000)
            known.clear();
        const QRect r = paintedPixels(image);
        known.insert(image.cacheKey(), r);
        return r;
    }

    QRectF artBounds(const ArtContent &art)
    {
        QRectF out;
        for (const VectorStroke &s : art.strokes)
            if (s.type != StrokeType::Invisible)
                out |= s.bounds();
        for (const FillRegion &f : art.fills)
            out |= f.path.controlPointRect();
        if (!art.bitmap.isNull()) {
            const QRect r = paintedPixelsCached(art.bitmap.image());
            if (!r.isEmpty())
                out |= QRectF(art.bitmap.toLocal(r.topLeft()),
                    art.bitmap.toLocal(QPointF(r.x() + r.width(), r.y() + r.height())));
        }
        return out;
    }

    QTransform flatTransform(const Layer &layer, double frame)
    {
        QTransform t = layer.transform.matrixAt(frame);
        for (const Layer *p = layer.parent; p; p = p->parent)
            t = t * p->transform.matrixAt(frame);
        return t;
    }

    double depthScale(double depth)
    {
        depth = std::clamp(depth, camera::kNearest, camera::kFarthest);
        return camera::kFocalDistance / (camera::kFocalDistance + depth);
    }

    const LayerTransform &moveOf(const Scene &scene, int camera)
    {
        return camera > 0 && camera <= scene.rig.others.size() ? scene.rig.others[camera - 1].move
                                                               : scene.camera;
    }

    QPointF pointAt(const QMap<int, QPointF> &points, int frame)
    {
        // A smooth curve through the clicked places; held before and after.
        const auto next = points.lowerBound(frame);
        if (next == points.cend())
            return points.last();
        if (next.key() == frame || next == points.cbegin())
            return next.value();
        const auto prev = std::prev(next);
        const auto before = prev == points.cbegin() ? prev : std::prev(prev);
        const auto after = std::next(next) == points.cend() ? next : std::next(next);
        const double span = next.key() - prev.key();
        const double t = (frame - prev.key()) / span;
        const QPointF m0 = (next.value() - before.value()) / std::max(1, next.key() - before.key());
        const QPointF m1 = (after.value() - prev.value()) / std::max(1, after.key() - prev.key());
        const double t2 = t * t, t3 = t2 * t;
        return prev.value() * (2 * t3 - 3 * t2 + 1) + m0 * span * (t3 - 2 * t2 + t)
            + next.value() * (-2 * t3 + 3 * t2) + m1 * span * (t3 - t2);
    }

    int lastFrame(const CameraFollow &f, int frameCount)
    {
        const int end = frameCount - 1;
        return f.to < 0 ? end : std::min(f.to, end);
    }

    // Where the followed camera looks, one place per frame from `from`.
    QVector<QPointF> followPath(const Scene &scene, int camera, const CameraFollow &f)
    {
        const int from = std::clamp(f.from, 0, std::max(0, scene.frameCount - 1));
        const int to = std::max(from, lastFrame(f, scene.frameCount));
        // Clicked places belong to the layer they were clicked on, too.
        const Layer *layer = f.layer ? scene.findLayer(f.layer) : nullptr;

        QVector<QPointF> targets;
        targets.reserve(to - from + 1);
        QVector<bool> seen;
        for (int frame = from; frame <= to; ++frame) {
            std::optional<QPointF> p = camera::targetAt(scene, f, frame);
            if (p && layer) {
                // The camera moves less for what is far, so it has to go further.
                const double depth = camera::depthOf(*layer, frame);
                if (depth != 0)
                    p = *p / depthScale(depth);
            }
            seen.push_back(p.has_value());
            targets.push_back(p.value_or(targets.isEmpty() ? QPointF() : targets.last()));
        }
        // Empty cells at the start look where the first drawing will be.
        if (const int first = int(seen.indexOf(true)); first > 0)
            std::fill_n(targets.begin(), first, targets[first]);
        else if (first < 0)
            for (int i = 0; i < targets.size(); ++i)
                targets[i] = moveOf(scene, camera).matrixAt(from + i).map(QPointF()) + f.offset;

        // Two filters one after the other: the camera starts and stops softly
        // and, being a mean of where the target has been, never passes it.
        const double slack = std::clamp(100.0 - f.closeness, 0.0, 100.0) / 100.0;
        const double tau = slack * slack * 1.2; // Seconds
        const double a = tau <= 0 ? 1.0 : 1.0 - std::exp(-1.0 / (std::max(1.0, scene.fps) * tau));
        QVector<QPointF> out;
        out.reserve(targets.size());
        QPointF aim, mid, at;
        const QRectF frameRect = scene.cameraRect();
        for (int i = 0; i < targets.size(); ++i) {
            const int ahead = std::clamp(i + std::max(0, f.lookAhead), 0, int(targets.size()) - 1);
            const QPointF target = targets[ahead] - f.offset;
            if (i == 0) {
                aim = mid = at = target;
            } else {
                const double scale
                    = std::abs(moveOf(scene, camera).channel(Channel::ScaleX).valueAt(from + i));
                const double hx = frameRect.width() * scale * f.deadZone / 200.0;
                const double hy = frameRect.height() * scale * f.deadZone / 200.0;
                aim = QPointF(std::clamp(aim.x(), target.x() - hx, target.x() + hx),
                    std::clamp(aim.y(), target.y() - hy, target.y() + hy));
                mid += (aim - mid) * a;
                at += (mid - at) * a;
            }
            out.push_back(at);
        }
        return out;
    }

    QPointF cachedPath(const Scene &scene, int camera, const CameraFollow &f, double frame)
    {
        const std::lock_guard lock(scene.rig.cache.mutex);
        auto &paths = scene.rig.cache.paths;
        if (paths.size() != scene.rig.cameraCount())
            paths = QVector<QVector<QPointF>>(scene.rig.cameraCount());
        if (paths[camera].isEmpty())
            paths[camera] = followPath(scene, camera, f);
        const auto &path = paths[camera];
        const double at = std::clamp(frame - std::max(0, f.from), 0.0, double(path.size() - 1));
        const int i = int(at);
        const int j = std::min(i + 1, int(path.size()) - 1);
        return path[i] + (path[j] - path[i]) * (at - i);
    }

    // How far the frame has to move to lie inside the border.
    QPointF intoBorder(const QRectF &frame, const QRectF &border)
    {
        auto axis = [](double lo, double hi, double min, double max) {
            if (hi - lo > max - min)
                return (min + max) / 2 - (lo + hi) / 2;
            if (lo < min)
                return min - lo;
            return hi > max ? max - hi : 0.0;
        };
        return { axis(frame.left(), frame.right(), border.left(), border.right()),
            axis(frame.top(), frame.bottom(), border.top(), border.bottom()) };
    }
    // The camera as a layer at `depth` meets it: it moves and zooms less the
    // farther the layer is; rotation is the same for all.
    QTransform cameraAtDepth(const QTransform &cam, double depth)
    {
        const double f = depthScale(depth);
        const QPointF centre = cam.map(QPointF());
        const QPointF axis = cam.map(QPointF(1, 0)) - centre;
        const double zoom = std::hypot(axis.x(), axis.y());
        QTransform t;
        t.translate(centre.x() * f, centre.y() * f);
        t.rotate(std::atan2(axis.y(), axis.x()) * 180.0 / std::numbers::pi);
        const double scale = 1 + (zoom - 1) * f;
        t.scale(scale, scale);
        return t;
    }
} // namespace

int CameraRig::cameraAt(double frame) const
{
    if (others.isEmpty() || cuts.isEmpty())
        return 0;
    auto it = cuts.upperBound(int(std::floor(frame)));
    if (it == cuts.cbegin())
        return 0;
    return std::clamp(std::prev(it).value(), 0, int(others.size()));
}

const CameraFollow &CameraRig::followOf(int camera) const
{
    return camera > 0 && camera <= others.size() ? others[camera - 1].follow : follow;
}

CameraFollow &CameraRig::followOf(int camera)
{
    return camera > 0 && camera <= others.size() ? others[camera - 1].follow : follow;
}

bool CameraRig::anyFollow() const
{
    return follow.active()
        || std::any_of(others.begin(), others.end(),
            [](const CameraSetup &s) { return s.follow.active(); });
}

bool CameraRig::isDefault() const
{
    return others.isEmpty() && cuts.isEmpty() && follow == CameraFollow();
}

namespace {
    QJsonArray rectToJson(const QRectF &r) { return { r.x(), r.y(), r.width(), r.height() }; }

    QJsonObject followToJson(const CameraFollow &f)
    {
        QJsonObject o { { "target", int(f.target) }, { "enabled", f.enabled },
            { "closeness", f.closeness }, { "deadZone", f.deadZone }, { "lookAhead", f.lookAhead },
            { "x", f.horizontal }, { "y", f.vertical }, { "from", f.from }, { "to", f.to },
            { "blendIn", f.blendIn }, { "blendOut", f.blendOut },
            { "box", QJsonArray { f.box.width(), f.box.height() } },
            { "offset", QJsonArray { f.offset.x(), f.offset.y() } } };
        if (f.layer)
            o["layer"] = QString::number(f.layer);
        if (!f.border.isEmpty())
            o["border"] = rectToJson(f.border);
        if (f.borderDepth != 0)
            o["borderDepth"] = f.borderDepth;
        if (!f.points.isEmpty()) {
            QJsonArray points;
            for (auto it = f.points.cbegin(); it != f.points.cend(); ++it)
                points.append(QJsonArray { it.key(), it.value().x(), it.value().y() });
            o["points"] = points;
        }
        return o;
    }

    CameraFollow followFromJson(const QJsonObject &o)
    {
        CameraFollow f;
        f.target = CameraFollow::Target(std::clamp(o.value("target").toInt(), 0, 2));
        f.enabled = o.value("enabled").toBool(true);
        f.layer = o.value("layer").toString().toULongLong();
        f.closeness = std::clamp(o.value("closeness").toDouble(f.closeness), 0.0, 100.0);
        f.deadZone = std::clamp(o.value("deadZone").toDouble(), 0.0, 100.0);
        f.lookAhead = std::clamp(o.value("lookAhead").toInt(), 0, 240);
        f.horizontal = o.value("x").toBool(true);
        f.vertical = o.value("y").toBool(true);
        f.from = std::max(0, o.value("from").toInt());
        f.to = std::max(-1, o.value("to").toInt(-1));
        f.blendIn = std::clamp(o.value("blendIn").toInt(), 0, 100000);
        f.blendOut = std::clamp(o.value("blendOut").toInt(), 0, 100000);
        if (const auto b = o.value("box").toArray(); b.size() == 2)
            f.box = { std::max(4.0, b[0].toDouble()), std::max(4.0, b[1].toDouble()) };
        if (const auto b = o.value("offset").toArray(); b.size() == 2)
            f.offset = { b[0].toDouble(), b[1].toDouble() };
        f.borderDepth = o.value("borderDepth").toDouble();
        if (const auto b = o.value("border").toArray(); b.size() == 4)
            f.border = { b[0].toDouble(), b[1].toDouble(), b[2].toDouble(), b[3].toDouble() };
        for (const auto &v : o.value("points").toArray())
            if (const auto p = v.toArray(); p.size() == 3)
                f.points.insert(std::clamp(p[0].toInt(), 0, 99999),
                    QPointF(p[1].toDouble(), p[2].toDouble()));
        return f;
    }
} // namespace

QJsonObject CameraRig::toJson() const
{
    QJsonObject o;
    if (!(follow == CameraFollow()))
        o["follow"] = followToJson(follow);
    if (!others.isEmpty()) {
        QJsonArray list;
        for (const CameraSetup &s : others)
            list.append(QJsonObject {
                { "move", io::transformToJson(s.move) }, { "follow", followToJson(s.follow) } });
        o["others"] = list;
    }
    if (!cuts.isEmpty()) {
        QJsonArray list;
        for (auto it = cuts.cbegin(); it != cuts.cend(); ++it)
            list.append(QJsonArray { it.key(), it.value() });
        o["cuts"] = list;
    }
    return o;
}

void CameraRig::fromJson(const QJsonObject &o)
{
    follow = followFromJson(o.value("follow").toObject());
    others.clear();
    cuts.clear();
    for (const auto &v : o.value("others").toArray()) {
        if (others.size() >= 25)
            break;
        const QJsonObject s = v.toObject();
        others.push_back({ io::transformFromJson(s.value("move").toObject()),
            followFromJson(s.value("follow").toObject()) });
    }
    for (const auto &v : o.value("cuts").toArray())
        if (const auto c = v.toArray(); c.size() == 2)
            cuts.insert(std::clamp(c[0].toInt(), 0, 99999),
                std::clamp(c[1].toInt(), 0, int(others.size())));
    touch();
}

namespace camera {

QString name(int camera)
{
    return QCoreApplication::translate("wp", "Camera %1").arg(QChar(u'A' + std::clamp(camera, 0, 25)));
}

void mapFrames(CameraRig &rig, const std::function<int(int)> &map)
{
    const auto follow = [&](CameraFollow &f) {
        f.from = map(f.from);
        if (f.to >= 0)
            f.to = std::max(f.from, map(f.to));
        QMap<int, QPointF> points;
        for (auto it = f.points.cbegin(); it != f.points.cend(); ++it)
            points.insert(map(it.key()), it.value());
        f.points = points;
    };
    follow(rig.follow);
    for (CameraSetup &s : rig.others)
        follow(s.follow);
    QMap<int, int> cuts;
    for (auto it = rig.cuts.cbegin(); it != rig.cuts.cend(); ++it)
        cuts.insert(map(it.key()), it.value());
    rig.cuts = cuts;
}

void mapStage(CameraRig &rig, double factor, const QPointF &by)
{
    const auto follow = [&](CameraFollow &f) {
        for (QPointF &p : f.points)
            p = p * factor + by;
        if (!f.border.isEmpty())
            f.border = QRectF(f.border.topLeft() * factor + by, f.border.size() * factor);
        f.offset *= factor;
        f.box *= factor;
    };
    follow(rig.follow);
    for (CameraSetup &s : rig.others)
        follow(s.follow);
}

QString moveId(CameraMove move)
{
    return QString::fromLatin1(kMoveIds[int(move)]);
}

std::optional<CameraMove> moveFromId(const QString &id)
{
    for (int i = 0; i < int(std::size(kMoveIds)); ++i)
        if (id == QLatin1String(kMoveIds[i]))
            return CameraMove(i);
    return std::nullopt;
}

double followWeight(const CameraFollow &f, int frameCount, double frame)
{
    const int to = lastFrame(f, frameCount);
    if (!f.active() || frame < f.from || frame > to)
        return 0;
    auto ramp = [](double step, int length) {
        if (length <= 0)
            return 1.0;
        const double t = std::clamp(step / (length + 1), 0.0, 1.0);
        return t * t * (3 - 2 * t);
    };
    return ramp(frame - f.from + 1, f.blendIn) * ramp(to - frame + 1, f.blendOut);
}

QRectF inkBounds(const Drawing &drawing)
{
    QRectF out;
    for (const ArtContent &art : drawing.art)
        out |= artBounds(art);
    for (const auto &[uid, art] : drawing.subArt)
        out |= artBounds(art);
    return out;
}

QRectF layerBounds(const Layer &layer, int frame)
{
    QRectF out;
    if (layer.isDrawingLayer()) {
        if (const Drawing *d = layer.drawingAt(layer.sourceFrame(frame))) {
            const QRectF r = inkBounds(*d);
            if (!r.isEmpty())
                out = flatTransform(layer, frame).mapRect(r);
        }
    }
    for (const auto &child : layer.children)
        if (child->visible && !child->selectionStore)
            out |= layerBounds(*child, frame);
    return out;
}

std::optional<QPointF> targetAt(const Scene &scene, const CameraFollow &f, int frame)
{
    if (f.target == CameraFollow::Target::Points) {
        if (f.points.isEmpty())
            return std::nullopt;
        return pointAt(f.points, frame);
    }
    const Layer *layer
        = f.target == CameraFollow::Target::Layer ? scene.findLayer(f.layer) : nullptr;
    if (!layer)
        return std::nullopt;
    const QRectF r = layerBounds(*layer, frame);
    if (!r.isEmpty())
        return r.center();
    // A peg with nothing on it yet is a point of its own.
    if (layer->isContainer())
        return flatTransform(*layer, frame).map(QPointF());
    return std::nullopt;
}

QTransform pose(const Scene &scene, int camera, double frame, bool shaken)
{
    QTransform cam = moveOf(scene, camera).matrixAt(frame);
    const CameraFollow &f = scene.rig.followOf(camera);
    const double weight = followWeight(f, scene.frameCount, frame);
    if (weight > 0) {
        const QPointF keyed = cam.map(QPointF());
        const QPointF path = cachedPath(scene, camera, f, frame);
        cam *= QTransform::fromTranslate(f.horizontal ? (path.x() - keyed.x()) * weight : 0,
            f.vertical ? (path.y() - keyed.y()) * weight : 0);
    }
    if (shaken)
        cam = scene.shakeAt(frame) * cam;
    if (weight > 0 && !f.border.isEmpty()) {
        const QTransform seen = f.borderDepth != 0 ? cameraAtDepth(cam, f.borderDepth) : cam;
        const QPointF by = intoBorder(seen.mapRect(scene.cameraRect()), f.border) * weight
            / depthScale(f.borderDepth);
        cam *= QTransform::fromTranslate(by.x(), by.y());
    }
    return cam;
}

double depthOf(const Layer &layer, double frame)
{
    double depth = 0;
    for (const Layer *l = &layer; l; l = l->parent)
        depth += l->transform.channel(Channel::PosZ).valueAt(frame);
    return depth;
}

namespace {
    bool deep(const Layer &layer)
    {
        const AnimatedValue &z = layer.transform.channel(Channel::PosZ);
        if (z.isAnimated() || z.baseValue() != 0)
            return true;
        return std::any_of(layer.children.begin(), layer.children.end(),
            [](const auto &c) { return deep(*c); });
    }
}

bool hasDepth(const Scene &scene)
{
    return scene.root && deep(*scene.root);
}

QTransform parallax(const Scene &scene, double frame, double depth)
{
    if (depth == 0)
        return {};
    const QTransform cam = scene.cameraMatrixAt(frame);
    if (cam.isIdentity())
        return {};
    bool ok = false;
    const QTransform inverse = cameraAtDepth(cam, depth).inverted(&ok);
    return ok ? inverse * cam : QTransform();
}

QRectF seenArea(const Scene &scene, double depth)
{
    QRectF out;
    for (int frame = 0; frame < scene.frameCount; ++frame)
        out |= cameraAtDepth(scene.cameraMatrixAt(frame), depth).mapRect(scene.cameraRect());
    return out;
}

const Layer *background(const Scene &scene, int frame)
{
    // Back to front: the first layer large enough is what closes the picture.
    const auto layers = scene.layersInOrder();
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) {
        const Layer *l = *it;
        if (!l->isDrawingLayer() || l->selectionStore || l->draft || !l->isEffectivelyVisible())
            continue;
        const QRectF r = layerBounds(*l, frame);
        if (r.width() >= scene.width * 0.98 && r.height() >= scene.height * 0.98)
            return l;
    }
    return nullptr;
}

bool edgeSeen(const Scene &scene, int frame)
{
    const Layer *l = background(scene, frame);
    if (!l)
        return false;
    const double depth = depthOf(*l, frame);
    const QRectF art = layerBounds(*l, frame).adjusted(-1.5, -1.5, 1.5, 1.5);
    const QTransform cam = cameraAtDepth(scene.cameraMatrixAt(frame), depth);
    const QPolygonF corners = cam.map(QPolygonF(scene.cameraRect()));
    return std::any_of(corners.begin(), corners.end(),
        [&](const QPointF &p) { return !art.contains(p); });
}

namespace {
    struct Pose {
        double x, y, scale, turn;
    };

    const Channel kMoveChannels[]
        = { Channel::PosX, Channel::PosY, Channel::ScaleX, Channel::ScaleY, Channel::Rotation };

    double valueOf(const Pose &p, Channel c)
    {
        switch (c) {
        case Channel::PosX:
            return p.x;
        case Channel::PosY:
            return p.y;
        case Channel::Rotation:
            return p.turn;
        default:
            return p.scale;
        }
    }

    // Keys every channel at these frames, eased from the first to the last.
    void keyPoses(LayerTransform &t, const QVector<std::pair<int, Pose>> &keys, CameraEase ease,
        double strength)
    {
        const int from = keys.first().first, to = keys.last().first;
        for (Channel c : kMoveChannels) {
            AnimatedValue &v = t.channel(c);
            for (const int f : v.keys().keys())
                if (f >= from && f <= to)
                    v.removeKey(f);
            for (int i = 0; i < keys.size(); ++i) {
                Keyframe k;
                k.frame = keys[i].first;
                k.value = valueOf(keys[i].second, c);
                k.interp = ease == CameraEase::Linear ? Interpolation::Linear : Interpolation::Smooth;
                k.autoTangents = false;
                const double in = i > 0 ? (k.frame - keys[i - 1].first) * strength : 0;
                const double out = i + 1 < keys.size() ? (keys[i + 1].first - k.frame) * strength : 0;
                k.inHandle = QPointF(ease == CameraEase::EaseIn ? 0 : -in, 0);
                k.outHandle = QPointF(ease == CameraEase::EaseOut ? 0 : out, 0);
                // In the middle of a move the camera keeps going.
                if (i > 0 && i + 1 < keys.size()) {
                    const double slope = (valueOf(keys[i + 1].second, c) - valueOf(keys[i - 1].second, c))
                        / std::max(1, keys[i + 1].first - keys[i - 1].first);
                    k.inHandle = QPointF(-in, -slope * in);
                    k.outHandle = QPointF(out, slope * out);
                }
                v.setKey(k);
            }
        }
    }
} // namespace

void applyMove(CameraState &state, int camera, CameraMove move, int from, int to, CameraEase ease,
    const QSizeF &frame, const QRectF &focus)
{
    from = std::max(0, from);
    to = std::max(from + 1, to);
    const double unit = frame.width() / 1920.0;
    if (move == CameraMove::ShakeSmall || move == CameraMove::ShakeStrong
        || move == CameraMove::Handheld) {
        CameraShake &s = state.shake;
        s.enabled = true;
        s.startFrame = from;
        s.endFrame = to;
        s.decay = 0;
        s.amplitude = (move == CameraMove::ShakeStrong ? 30 : move == CameraMove::Handheld ? 14 : 7) * unit;
        s.rotation = move == CameraMove::ShakeStrong ? 1.4 : move == CameraMove::Handheld ? 0.5 : 0.2;
        s.frequency = move == CameraMove::Handheld ? 2.2 : move == CameraMove::ShakeStrong ? 14 : 10;
        return;
    }
    LayerTransform &t = state.transform(camera);
    const Pose a { t.channel(Channel::PosX).valueAt(from), t.channel(Channel::PosY).valueAt(from),
        t.channel(Channel::ScaleX).valueAt(from), t.channel(Channel::Rotation).valueAt(from) };
    Pose b = a;
    const double w = frame.width() * a.scale, h = frame.height() * a.scale;
    const int length = to - from;
    double strength = 0.42;
    switch (move) {
    case CameraMove::PushIn:
        b.scale = a.scale / 1.4;
        break;
    case CameraMove::PullOut:
        b.scale = a.scale * 1.4;
        break;
    case CameraMove::PanLeft:
        b.x = a.x - w * 0.5;
        break;
    case CameraMove::PanRight:
        b.x = a.x + w * 0.5;
        break;
    case CameraMove::TruckIn:
        b.x = a.x + w * 0.18;
        b.y = a.y + h * 0.08;
        b.scale = a.scale / 1.3;
        break;
    case CameraMove::WhipPan:
        b.x = a.x + w;
        strength = 0.85;
        break;
    case CameraMove::ZoomBurst: {
        Pose peak = a;
        peak.scale = a.scale / 1.7;
        b.scale = a.scale / 1.5;
        keyPoses(t, { { from, a }, { from + std::max(1, length / 3), peak }, { to, b } }, ease, 0.3);
        return;
    }
    case CameraMove::ArcRoll: {
        Pose start = a, mid = a;
        start.turn = a.turn - 6;
        start.x = a.x - w * 0.08;
        mid.y = a.y - h * 0.06;
        b.turn = a.turn + 6;
        b.x = a.x + w * 0.08;
        keyPoses(t, { { from, start }, { from + std::max(1, length / 2), mid }, { to, b } }, ease,
            strength);
        return;
    }
    case CameraMove::FocusTo:
        if (focus.isEmpty())
            return;
        b.x = focus.center().x();
        b.y = focus.center().y();
        b.scale = std::max(0.05,
            std::max(focus.width() / frame.width(), focus.height() / frame.height()) * 1.25);
        break;
    default:
        return;
    }
    keyPoses(t, { { from, a }, { to, b } }, ease, strength);
}

void bake(const Scene &scene, CameraState &state, int camera)
{
    const CameraFollow &f = scene.rig.followOf(camera);
    if (!f.active())
        return;
    QVector<QPointF> centres;
    for (int frame = 0; frame < scene.frameCount; ++frame) {
        // Without the shake, which stays a shake of its own.
        const QPointF shaken = pose(scene, camera, frame).map(QPointF());
        const QTransform plain = moveOf(scene, camera).matrixAt(frame);
        const QPointF shake = (scene.shakeAt(frame) * plain).map(QPointF()) - plain.map(QPointF());
        centres.push_back(shaken - shake);
    }
    LayerTransform &t = state.transform(camera);
    for (const Channel c : { Channel::PosX, Channel::PosY }) {
        AnimatedValue &v = t.channel(c);
        v.clearKeys();
        v.setStep(1);
        for (int frame = 0; frame < centres.size(); ++frame) {
            Keyframe k;
            k.frame = frame;
            k.value = c == Channel::PosX ? centres[frame].x() : centres[frame].y();
            k.interp = Interpolation::Linear;
            v.setKey(k);
        }
    }
    state.rig.followOf(camera).enabled = false;
}

} // namespace camera

void Document::modifyCameraState(
    const QString &text, const std::function<void(CameraState &)> &fn, const QString &mergeKey)
{
    const CameraState before { m_scene->camera, m_scene->rig, m_scene->cameraShake };
    CameraState after = before;
    fn(after);
    auto apply = [this](const CameraState &state) {
        m_scene->camera = state.move;
        m_scene->rig = state.rig;
        m_scene->cameraShake = state.shake;
        notifyCameraChanged();
    };
    m_undo->push(new SnapshotCommand<CameraState>(
        text, before, after, apply, CmdCameraState, mergeKey));
}

} // namespace wp
