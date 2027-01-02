#include "core/rig/Rig.h"

#include "core/Commands.h"
#include "core/Document.h"

#include <QLineF>
#include <QMutex>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <utility>

namespace wp {
namespace {
    constexpr double rad = std::numbers::pi / 180.;
    bool finitePoint(QPointF p)
    {
        return std::abs(p.x()) < 1.e7 && std::abs(p.y()) < 1.e7;
    }
    void keyValue(AnimatedValue &v, int f, double value)
    {
        if (f > 0 && !v.isAnimated())
            v.setKey(0, v.baseValue());
        v.setKey(f, value);
    }
}
double Joint::angle(int f) const
{
    return std::clamp(keys.channel(Channel::Rotation).valueAt(f), low, high);
}
void Joint::key(int f, double degrees, double scale)
{
    keyValue(keys.channel(Channel::Rotation), f, std::clamp(degrees, low, high));
    auto &v = keys.channel(Channel::ScaleX);
    if (scale != 1. || v.isAnimated())
        keyValue(v, f, scale);
}
bool Rig::valid() const
{
    if (joints.isEmpty() || joints.size() > 512 || pins.size() > 1024 || paint.size() > 100000
        || poses.size() > 1024)
        return false;
    for (int i = 0; i < joints.size(); ++i) {
        const auto &j = joints[i];
        if (!finitePoint(j.a) || !finitePoint(j.b) || QLineF(j.a, j.b).length() < .01
            || j.parent < -1 || j.parent >= i || j.copy < -1 || j.copy >= i || j.look < -1
            || j.look >= i
            || !(j.radius >= .01 && j.radius <= 100000 && j.low >= -180 && j.high <= 180
                && j.low <= j.high)
            || !(j.spring.stiffness >= 0 && j.spring.stiffness <= 10000 && j.spring.damping >= 0
                && j.spring.damping <= 1 && std::abs(j.spring.wind) <= 1e6
                && std::abs(j.spring.gravity) <= 1e6))
            return false;
        for (const auto &v : j.keys.channels) {
            if (!(std::abs(v.baseValue()) <= 1e6))
                return false;
            for (const auto &k : v.keys())
                if (k.frame < 0 || k.frame > 100000 || !(std::abs(k.value) <= 1e6)
                    || !finitePoint(k.inHandle) || !finitePoint(k.outHandle))
                    return false;
        }
    }
    for (auto p : pins)
        if (!finitePoint(rig::point(p.goal)) || p.end < 0 || p.end >= joints.size() || p.links < 1
            || p.links > 512 || (p.bend != 1 && p.bend != -1) || (p.stretch != 0 && p.stretch != 1)
            || p.first < 0 || p.first > p.last || p.last > 100000)
            return false;
    for (const auto &s : paint)
        if (!finitePoint(s.at) || !(s.radius > 0 && s.radius <= 100000) || s.joint < -1
            || s.joint >= joints.size())
            return false;
    for (const auto &v : poses) {
        if (v.size() != joints.size())
            return false;
        for (double d : v)
            if (!(std::abs(d) <= 180))
                return false;
    }
    return true;
}
RigFrame Rig::solve(int f, const WpPin *pull) const
{
    RigFrame state;
    auto &bones = state.bones;
    for (const auto &j : joints) {
        const double turn
            = j.copy >= 0 && j.copy < bones.size() ? bones[j.copy].turn : j.angle(f) * rad;
        bones.append(WpBone { rig::point(j.a), rig::point(j.b), j.parent,
            qRound(std::clamp(j.keys.channel(Channel::PosZ).valueAt(f), -1e6, 1e6)), j.radius,
            j.low * rad, j.high * rad, turn,
            std::clamp(j.keys.channel(Channel::ScaleX).valueAt(f), .01, 100.) });
    }
    const int n = int(bones.size());
    state.poses.resize(n);
    auto solve = [&](const WpPin *pin) {
        return wp_rig_pose(bones.data(), n, pin, f, state.poses.data());
    };
    if (!solve(nullptr))
        return { };
    for (int i = 0; i < n; ++i) {
        int target = joints[i].look;
        if (target >= 0 && target < i) {
            WpPin look { state.poses[target].b, i, 1, 1, 0, f, f };
            if (!solve(&look))
                return { };
        }
    }
    for (const auto &pin : pins)
        if (f >= pin.first && f <= pin.last && !solve(&pin))
            return { };
    if (pull && !solve(pull))
        return { };
    return state;
}
struct RigCache {
    QMutex mutex;
    int last = -1;
    RigFrame current, previous;
    QMap<int, RigFrame> recent;
};
void Rig::resetCache()
{
    cache = std::make_shared<RigCache>();
}
RigFrame Rig::at(int f) const
{
    if (f <= 0 || !cache
        || std::none_of(joints.cbegin(), joints.cend(), [](const Joint &j) { return j.swing; }))
        return solve(f);
    if (f > 100000)
        return { };
    auto &c = *cache;
    QMutexLocker lock(&c.mutex);
    if (c.recent.contains(f))
        return c.recent.value(f);
    if (c.last < 0 || f < c.last) {
        c.current = c.previous = solve(0);
        c.last = 0;
    }
    while (c.last < f) {
        RigFrame next = solve(c.last + 1);
        if (next.bones.size() != joints.size() || c.current.bones.size() != joints.size())
            return { };
        for (int i = 0; i < joints.size(); ++i) {
            if (!joints[i].swing)
                continue;
            auto &b = next.bones[i];
            double angle;
            if (!wp_rig_step(&b, next.poses[i], c.previous.poses[i].b, c.current.poses[i].b,
                    joints[i].spring, 1. / 24., &angle))
                return { };
            b.turn = angle;
            if (!wp_rig_pose(
                    next.bones.data(), int(joints.size()), nullptr, c.last + 1, next.poses.data()))
                return { };
        }
        for (const auto &pin : pins)
            if (c.last + 1 >= pin.first && c.last + 1 <= pin.last
                && !wp_rig_pose(
                    next.bones.data(), int(joints.size()), &pin, c.last + 1, next.poses.data()))
                return { };
        c.previous = std::move(c.current);
        c.current = std::move(next);
        ++c.last;
        if (c.recent.size() >= 96)
            c.recent.erase(c.recent.begin());
        c.recent.insert(c.last, c.current);
    }
    return c.current;
}
bool Rig::pull(int f, WpPin pin)
{
    auto s = solve(f, &pin);
    if (s.bones.isEmpty())
        return false;
    if (pin.end < 0 || pin.end >= joints.size() || pin.links < 1)
        return false;
    int k = pin.end;
    for (int i = 0; i < pin.links && k >= 0; ++i) {
        auto &j = joints[k];
        j.key(f, s.bones[k].turn / rad, s.bones[k].scale);
        k = j.parent;
    }
    resetCache();
    return true;
}
QVector<double> Rig::angles(int f) const
{
    QVector<double> a;
    for (const auto &j : joints)
        a << j.angle(f);
    return a;
}
void Rig::apply(int f, const QVector<double> &a, const QVector<double> &b, double mix, bool mirror)
{
    if (a.size() != joints.size() || b.size() != a.size())
        return;
    for (int i = 0; i < a.size(); ++i)
        joints[i].key(f, (mirror ? -1. : 1.) * std::lerp(a[i], b[i], mix));
    resetCache();
}
QList<int> Rig::frames() const
{
    QSet<int> result;
    for (const auto &j : joints)
        for (int f : j.keys.keyFrames())
            result.insert(f);
    auto list = result.values();
    std::sort(list.begin(), list.end());
    return list;
}
void Document::setRig(Uid uid, const Rig &r, const QString &text, const QString &mergeKey)
{
    auto *l = layer(uid);
    if (!l || l->isEffectivelyLocked() || (!l->isDrawingLayer() && !l->isContainer())
        || (!r.joints.isEmpty() && !r.valid()))
        return;
    auto after = std::make_shared<Rig>(r);
    after->resetCache();
    const auto key = mergeKey.isEmpty() ? QString() : QString::number(uid) + "/" + mergeKey;
    m_undo->push(new SnapshotCommand<std::shared_ptr<const Rig>>(
        text, l->rig, r.joints.isEmpty() ? nullptr : after,
        [this, uid](const auto &value) {
            if (auto *target = layer(uid)) {
                target->rig = value;
                notifyLayerChanged(uid);
            }
        },
        CmdLayerProps, key));
}
void Document::attachJoint(Uid uid, int joint)
{
    auto *l = layer(uid);
    if (!l || l->isEffectivelyLocked() || !l->parent || !l->parent->rig || joint < -1
        || joint >= l->parent->rig->joints.size() || l->rigidJoint == joint)
        return;
    m_undo->push(new SnapshotCommand<int>(
        tr("Attach to Joint"), l->rigidJoint, joint, [this, uid](int value) {
            if (auto *target = layer(uid)) {
                target->rigidJoint = value;
                notifyLayerChanged(uid);
            }
        }));
}
namespace rig {
    QTransform attachment(const Layer &l, int frame)
    {
        if (l.rigidJoint < 0 || !l.parent || !l.parent->rig || !l.parent->rig->enabled)
            return { };
        auto s = l.parent->rig->at(frame);
        if (l.rigidJoint >= s.poses.size())
            return { };
        const auto &p = s.poses[l.rigidJoint];
        const auto &b = s.bones[l.rigidJoint];
        QTransform t;
        t.translate(p.a.x, p.a.y);
        t.rotateRadians(p.turn);
        t.translate(-b.a.x, -b.a.y);
        return t;
    }
    QVector<int> order(const Layer &parent, int frame)
    {
        if (!parent.rig || !parent.rig->enabled)
            return { };
        const auto s = parent.rig->at(frame);
        QVector<int> result(int(parent.children.size()));
        std::iota(result.begin(), result.end(), 0);
        auto z = [&](int i) {
            int k = parent.children[size_t(i)]->rigidJoint;
            return k >= 0 && k < s.bones.size() ? s.bones[k].order : 0;
        };
        std::stable_sort(result.begin(), result.end(), [&](int i, int j) { return z(i) > z(j); });
        return result;
    }
    QList<int> keys(const Layer &l)
    {
        auto list = l.transform.keyFrames();
        if (l.rig) {
            list += l.rig->frames();
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        }
        return list;
    }
    bool hasKey(const Layer &l, int f)
    {
        return l.transform.hasKeyAt(f)
            || (l.rig
                && std::any_of(l.rig->joints.cbegin(), l.rig->joints.cend(),
                    [f](const Joint &j) { return j.keys.hasKeyAt(f); }));
    }
    void moveKeys(Document &doc, const Layer &l, int from, int to)
    {
        auto move = [=](LayerTransform &t) {
            for (auto &v : t.channels)
                if (v.hasKey(from)) {
                    v.removeKey(to);
                    v.moveKey(from, to);
                }
        };
        const auto text = Document::tr("Move Keyframe");
        doc.beginMacro(text);
        if (l.transform.hasKeyAt(from))
            doc.modifyTransform(l.uid, text, move);
        if (l.rig && l.rig->frames().contains(from)) {
            Rig r = *l.rig;
            for (auto &j : r.joints)
                move(j.keys);
            doc.setRig(l.uid, r, text);
        }
        doc.endMacro();
    }
}
}
