#include "core/Layer.h"
#include "core/rig/Rig.h"
#include "io/ProjectIO.h"

#include <QJsonArray>

#include <algorithm>
#include <limits>

namespace wp::rig {
QJsonObject toJson(const Rig &r)
{
    QJsonArray joints, pins, paint;
    QJsonObject poses;
    for (const auto &j : r.joints) {
        joints.append(QJsonObject { { "name", j.name }, { "parent", j.parent },
            { "line", QJsonArray { j.a.x(), j.a.y(), j.b.x(), j.b.y() } }, { "radius", j.radius },
            { "limits", QJsonArray { j.low, j.high } }, { "keys", io::transformToJson(j.keys) },
            { "copy", j.copy }, { "look", j.look }, { "swing", j.swing },
            { "spring",
                QJsonArray {
                    j.spring.stiffness, j.spring.damping, j.spring.gravity, j.spring.wind } } });
    }
    for (const auto &p : r.pins)
        pins.append(
            QJsonArray { p.goal.x, p.goal.y, p.end, p.links, p.bend, p.stretch, p.first, p.last });
    for (const auto &s : r.paint)
        paint.append(QJsonArray { s.at.x(), s.at.y(), s.radius, s.joint });
    for (auto it = r.poses.cbegin(); it != r.poses.cend(); ++it) {
        QJsonArray a;
        for (double v : it.value())
            a.append(v);
        poses.insert(it.key(), a);
    }
    return { { "enabled", r.enabled }, { "joints", joints }, { "pins", pins }, { "paint", paint },
        { "poses", poses } };
}
std::shared_ptr<const Rig> fromJson(const QJsonObject &o)
{
    auto invalid = []() { return std::make_shared<Rig>(); };
    const double bad = std::numeric_limits<double>::quiet_NaN();
    auto r = std::make_shared<Rig>();
    r->enabled = o.value("enabled").toBool(true);
    const auto joints = o.value("joints").toArray();
    const auto poses = o.value("poses").toObject();
    if ((o.contains("pins") && !o.value("pins").isArray())
        || (o.contains("paint") && !o.value("paint").isArray())
        || (o.contains("poses") && !o.value("poses").isObject())
        || (o.contains("enabled") && !o.value("enabled").isBool()))
        return invalid();
    if (joints.isEmpty() || joints.size() > 512 || o.value("pins").toArray().size() > 1024
        || o.value("paint").toArray().size() > 100000 || poses.size() > 1024)
        return invalid();
    for (const auto &v : joints) {
        auto b = v.toObject();
        auto line = b.value("line").toArray();
        auto limits = b.value("limits").toArray();
        auto spring = b.value("spring").toArray();
        if (line.size() != 4 || limits.size() != 2 || spring.size() != 4
            || !b.value("keys").isObject())
            return invalid();
        Joint j;
        j.name = b.value("name").toString().left(256);
        j.parent = b.value("parent").toInt(-2);
        j.a = { line[0].toDouble(bad), line[1].toDouble(bad) };
        j.b = { line[2].toDouble(bad), line[3].toDouble(bad) };
        j.low = limits[0].toDouble(bad);
        j.high = limits[1].toDouble(bad);
        j.radius = b.value("radius").toDouble(bad);
        j.copy = b.value("copy").toInt(-1);
        j.look = b.value("look").toInt(-1);
        j.swing = b.value("swing").toBool();
        j.spring = { spring[0].toDouble(bad), spring[1].toDouble(bad), spring[2].toDouble(bad),
            spring[3].toDouble(bad) };
        j.keys = io::transformFromJson(b.value("keys").toObject());
        r->joints.append(j);
    }
    for (const auto &v : o.value("pins").toArray()) {
        const auto a = v.toArray();
        if (a.size() != 8)
            return invalid();
        r->pins.append(WpPin { { a[0].toDouble(bad), a[1].toDouble(bad) }, a[2].toInt(-1),
            a[3].toInt(), a[4].toInt(), a[5].toInt(-1), a[6].toInt(-1), a[7].toInt(-1) });
    }
    for (const auto &v : o.value("paint").toArray()) {
        const auto a = v.toArray();
        if (a.size() != 4)
            return invalid();
        r->paint.append(PaintWeight {
            { a[0].toDouble(bad), a[1].toDouble(bad) }, a[2].toDouble(), a[3].toInt(-2) });
    }
    for (auto it = poses.begin(); it != poses.end(); ++it) {
        if (it.value().toArray().size() != joints.size())
            return invalid();
        auto &angles = r->poses[it.key()];
        for (auto angle : it.value().toArray())
            angles << angle.toDouble(bad);
    }
    if (!r->valid())
        return invalid();
    r->resetCache();
    return r;
}
bool validTree(const Layer &l)
{
    if (l.rigidJoint < -1 || l.rigidJoint >= 512 || (l.rig && !l.rig->valid()))
        return false;
    return std::all_of(
        l.children.begin(), l.children.end(), [](const auto &child) { return validTree(*child); });
}
}
