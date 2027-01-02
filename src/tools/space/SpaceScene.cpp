#include "tools/space/SpaceScene.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace wp::space {

namespace {
    constexpr double kPi = 3.14159265358979323846;
    double rad(double d) { return d * kPi / 180; }
    double deg(double r) { return r * 180 / kPi; }
}

Vec Frame::dir(const Vec &v) const
{
    return { m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2],
        m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2],
        m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2] };
}

Frame Frame::then(const Frame &inner) const
{
    Frame out;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            out.m[r][c] = m[r][0] * inner.m[0][c] + m[r][1] * inner.m[1][c] + m[r][2] * inner.m[2][c];
    out.t = point(inner.t);
    return out;
}

Frame Frame::inverse() const
{
    const Vec a { m[0][0], m[0][1], m[0][2] }, b { m[1][0], m[1][1], m[1][2] },
        c { m[2][0], m[2][1], m[2][2] };
    const double det = space::dot(a, space::cross(b, c));
    Frame out;
    if (std::abs(det) < 1e-18)
        return out;
    const Vec c0 = space::cross(b, c) * (1 / det), c1 = space::cross(c, a) * (1 / det),
              c2 = space::cross(a, b) * (1 / det);
    for (int r = 0; r < 3; ++r) {
        out.m[r][0] = c0[r];
        out.m[r][1] = c1[r];
        out.m[r][2] = c2[r];
    }
    out.t = out.dir(t) * -1.0;
    return out;
}

Frame Frame::turnOnly() const
{
    Frame out;
    for (int i = 0; i < 3; ++i) {
        const Vec a = axis(i);
        for (int r = 0; r < 3; ++r)
            out.m[r][i] = a[r];
    }
    return out;
}

Frame Frame::turn(const Vec &axisIn, double degrees)
{
    const Vec a = normalised(axisIn);
    const double c = std::cos(rad(degrees)), s = std::sin(rad(degrees)), k = 1 - c;
    Frame f;
    f.m[0][0] = c + a[0] * a[0] * k;
    f.m[0][1] = a[0] * a[1] * k - a[2] * s;
    f.m[0][2] = a[0] * a[2] * k + a[1] * s;
    f.m[1][0] = a[1] * a[0] * k + a[2] * s;
    f.m[1][1] = c + a[1] * a[1] * k;
    f.m[1][2] = a[1] * a[2] * k - a[0] * s;
    f.m[2][0] = a[2] * a[0] * k - a[1] * s;
    f.m[2][1] = a[2] * a[1] * k + a[0] * s;
    f.m[2][2] = c + a[2] * a[2] * k;
    return f;
}

Frame Frame::trs(const Vec &pos, const Vec &degrees, const Vec &scale)
{
    Frame f = turn({ 0, 0, 1 }, degrees[2])
                  .then(turn({ 0, 1, 0 }, degrees[1]))
                  .then(turn({ 1, 0, 0 }, degrees[0]));
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            f.m[r][c] *= scale[c];
    f.t = pos;
    return f;
}

Vec Frame::euler() const
{
    const Frame f = turnOnly();
    const double sy = -f.m[2][0];
    if (std::abs(sy) < 0.999999)
        return { deg(std::atan2(f.m[2][1], f.m[2][2])), deg(std::asin(sy)),
            deg(std::atan2(f.m[1][0], f.m[0][0])) };
    return { deg(std::atan2(-f.m[1][2], f.m[1][1])), deg(std::asin(std::clamp(sy, -1.0, 1.0))), 0 };
}

Vec Camera::right() const
{
    const Vec f = forward();
    Vec r = cross(f, { 0, 1, 0 });
    if (length(r) < 1e-6)
        r = cross(f, { 0, 0, f[1] > 0 ? 1.0 : -1.0 });
    r = normalised(r);
    return roll == 0 ? r : Frame::turn(f, roll).dir(r);
}

Vec Camera::up() const { return cross(right(), forward()); }

double Camera::azimuth() const
{
    const Vec d = eye - target;
    return deg(std::atan2(d[0], d[2]));
}

double Camera::elevation() const
{
    return deg(std::asin(std::clamp(normalised(eye - target)[1], -1.0, 1.0)));
}

void Camera::orbit(double az, double el, double dist)
{
    el = std::clamp(el, -89.9, 89.9);
    dist = std::clamp(dist, 0.05, 5000.0);
    eye = target
        + Vec { std::sin(rad(az)) * std::cos(rad(el)), std::sin(rad(el)),
              std::cos(rad(az)) * std::cos(rad(el)) }
            * dist;
}

namespace {

    // The joints a person is posed by.
    bool handled(const QString &human)
    {
        static const char *const wanted[] = { "hips", "chest", "head", "leftUpperArm",
            "rightUpperArm", "leftLowerArm", "rightLowerArm", "leftHand", "rightHand",
            "leftLowerLeg", "rightLowerLeg", "leftFoot", "rightFoot" };
        return std::any_of(std::begin(wanted), std::end(wanted),
            [&](const char *w) { return human == QLatin1String(w); });
    }

} // namespace

void SceneView::set(std::shared_ptr<const Scene3D> space, const QSize &frame,
    const QTransform &toView, const std::optional<Camera> &own)
{
    const bool same = space && m_space && space->revision() == m_space->revision();
    m_space = std::move(space);
    m_frame = frame;
    m_toView = toView;
    m_own = own;
    if (same) {
        if (own)
            m_camera = *own;
        else {
            const QJsonObject c = outline(*m_space).value(QLatin1String("camera")).toObject();
            m_camera = { vecOf(c.value(QLatin1String("eye"))), vecOf(c.value(QLatin1String("target"))),
                c.value(QLatin1String("lens")).toDouble(45), c.value(QLatin1String("ortho")).toDouble(),
                c.value(QLatin1String("roll")).toDouble() };
        }
        return;
    }
    m_items.clear();
    m_joints.clear();
    if (!m_space)
        return;
    const QJsonObject all = outline(*m_space);
    const QJsonObject c = all.value(QLatin1String("camera")).toObject();
    m_camera = own ? *own
                   : Camera { vecOf(c.value(QLatin1String("eye"))), vecOf(c.value(QLatin1String("target"))),
                         c.value(QLatin1String("lens")).toDouble(45),
                         c.value(QLatin1String("ortho")).toDouble(), c.value(QLatin1String("roll")).toDouble() };
    for (const QJsonValue &v : all.value(QLatin1String("objects")).toArray()) {
        const QJsonObject o = v.toObject();
        Item item;
        item.id = o.value(QLatin1String("id")).toInt();
        item.parent = o.value(QLatin1String("parent")).toInt();
        item.name = o.value(QLatin1String("name")).toString();
        item.figure = isFigure(o);
        item.mesh = o.value(QLatin1String("type")).toString() != QLatin1String("group");
        item.visible = o.value(QLatin1String("visible")).toBool();
        item.locked = o.value(QLatin1String("locked")).toBool();
        item.pos = vecOf(o.value(QLatin1String("pos")));
        item.rot = vecOf(o.value(QLatin1String("rot")));
        item.scl = vecOf(o.value(QLatin1String("scl")));
        const QJsonArray box = o.value(QLatin1String("box")).toArray();
        if (!box.isEmpty()) {
            item.boxed = true;
            item.low = vecOf(box.at(0));
            item.high = vecOf(box.at(1));
        }
        m_items.push_back(item);
        if (!item.figure || !item.visible || item.locked)
            continue;
        const QJsonArray list = bones(*m_space, item.id);
        bool person = false;
        for (const QJsonValue &b : list)
            person = person || b.toObject().value(QLatin1String("human")).toString() == QLatin1String("hips");
        for (int i = 0; i < list.size(); ++i) {
            const QJsonObject b = list.at(i).toObject();
            Joint j;
            j.object = item.id;
            j.objectName = item.name;
            j.bone = i;
            j.name = b.value(QLatin1String("name")).toString();
            j.human = b.value(QLatin1String("human")).toString();
            if (person && !handled(j.human))
                continue;
            if (!person && b.value(QLatin1String("parent")).toInt() < 0)
                continue;
            j.head = vecOf(b.value(QLatin1String("head")));
            j.tail = vecOf(b.value(QLatin1String("tail")));
            j.pose = vecOf(b.value(QLatin1String("pose")));
            j.at = j.human == QLatin1String("head") ? (j.head + j.tail) * 0.5 : j.head;
            m_joints.push_back(j);
        }
    }
}

const Item *SceneView::item(int id) const
{
    for (const Item &i : m_items)
        if (i.id == id)
            return &i;
    return nullptr;
}

const Joint *SceneView::joint(int object, const QString &name) const
{
    for (const Joint &j : m_joints)
        if (j.object == object && j.name == name)
            return &j;
    return nullptr;
}

Frame SceneView::world(int id) const
{
    Frame out;
    for (int deep = 0; deep < 64; ++deep) {
        const Item *i = item(id);
        if (!i)
            break;
        out = Frame::trs(i->pos, i->rot, i->scl).then(out);
        id = i->parent;
    }
    return out;
}

WpSpaceView SceneView::engineView() const
{
    WpSpaceView v = frameView(m_frame);
    if (m_own) {
        v.own_camera = 1;
        for (int i = 0; i < 3; ++i) {
            v.eye[i] = m_own->eye[i];
            v.target[i] = m_own->target[i];
        }
        v.lens = m_own->lens;
        v.ortho = m_own->ortho;
        v.roll = m_own->roll;
    }
    return v;
}

std::optional<QPointF> SceneView::project(const Vec &p) const
{
    if (!m_space)
        return std::nullopt;
    const WpSpaceView view = engineView();
    double out[3];
    if (!wp_space_project(m_space->handle(), &view, "", p.data(), out))
        return std::nullopt;
    return m_toView.map(QPointF(out[0], out[1]));
}

void SceneView::ray(const QPointF &at, Vec &from, Vec &dir) const
{
    from = m_camera.eye;
    dir = m_camera.forward();
    if (!m_space)
        return;
    const WpSpaceView view = engineView();
    const QPointF p = m_toView.inverted().map(at);
    wp_space_ray(m_space->handle(), &view, "", p.x(), p.y(), from.data(), dir.data());
}

std::optional<Vec> SceneView::onPlane(const QPointF &at, const Vec &point, const Vec &normal) const
{
    Vec from, dir;
    ray(at, from, dir);
    const double along = dot(dir, normal);
    if (std::abs(along) < 1e-4)
        return std::nullopt;
    const double d = dot(point - from, normal) / along;
    if (d < 0)
        return std::nullopt;
    return from + dir * d;
}

bool SceneView::pick(const QPointF &at, WpHit &hit) const
{
    if (!m_space)
        return false;
    const WpSpaceView view = engineView();
    const QPointF p = m_toView.inverted().map(at);
    return wp_space_pick(m_space->handle(), &view, "", p.x(), p.y(), &hit, nullptr) && hit.object;
}

double SceneView::pixelsPerMetre(const Vec &at) const
{
    const auto a = project(at), b = project(at + m_camera.right() * 0.1);
    if (!a || !b)
        return 100;
    return std::max(1e-3, QLineF(*a, *b).length() * 10);
}

} // namespace wp::space
