#include "agent/RigAgent.h"

#include "core/Document.h"
#include "core/rig/Rig.h"

#include <cmath>

namespace wp::agent {
bool isRigOperation(const QString &s)
{
    return s == "rig+" || s == "bone" || s == "pose" || s == "pin";
}
QString rigHelp()
{
    return QStringLiteral(
        "rig+ NAME X1 Y1 X2 Y2 adds a root on the current layer or folder. "
        "bone NAME PARENT X Y extends a chain. pose NAME DEGREES keys a turn. "
        "pose NAME at X Y pulls two links. pin NAME X Y FIRST LAST holds a tip. "
        "Coordinates use the page grid, frames start at 1. wp_get rig lists joints.");
}
QString describeRig(const Document &doc)
{
    const auto *l = doc.currentLayer();
    if (!l || !l->rig)
        return QStringLiteral("No rig");
    QStringList lines;
    const auto &r = *l->rig;
    for (int i = 0; i < r.joints.size(); ++i) {
        const auto &j = r.joints[i];
        lines << QStringLiteral("%1 %2 parent=%3 turn=%4 keys=%5")
                     .arg(i + 1)
                     .arg(j.name)
                     .arg(j.parent + 1)
                     .arg(j.angle(doc.currentFrame()))
                     .arg(j.keys.keyFrames().size());
    }
    for (auto p : r.pins)
        lines << QStringLiteral("pin %1 %2..%3").arg(p.end + 1).arg(p.first + 1).arg(p.last + 1);
    return lines.join('\n');
}
Reply rigOperation(Document &doc, const QString &line, int frame, double grid)
{
    auto *l = doc.currentLayer();
    if (!l || l->isEffectivelyLocked() || (!l->isDrawingLayer() && !l->isContainer()))
        return { QObject::tr("Choose an unlocked drawing layer or folder."), true };
    auto w = line.simplified().split(' ');
    auto fail = []() { return Reply { rigHelp(), true }; };
    if (w.size() < 3 || !(grid > 0) || frame < 0 || frame >= doc.scene().frameCount)
        return fail();
    const auto verb = w[0];
    const auto name = w[1];
    Rig r = l->rig ? *l->rig : Rig { };
    auto find = [&](const QString &token) {
        for (int i = 0; i < r.joints.size(); ++i)
            if (r.joints[i].name == token)
                return i;
        bool ok = false;
        int index = token.toInt(&ok);
        return ok && index > 0 && index <= r.joints.size() ? index - 1 : -1;
    };
    bool good = true;
    auto number = [&](int i) {
        bool ok = false;
        double n = w.value(i).toDouble(&ok);
        if (!ok || !(std::abs(n) <= 1.e6))
            good = false;
        return n;
    };
    const auto &scene = doc.scene();
    auto output = (l->worldTransform(frame) * scene.cameraToOutput(frame)).inverted(&good);
    auto local = [&](int i) {
        return output.map(
            QPointF(number(i) * scene.width / grid, number(i + 1) * scene.height / grid));
    };
    int k = find(name);
    if ((verb == "rig+" && w.size() == 6) || (verb == "bone" && w.size() == 5)) {
        if (k >= 0 || name.size() > 80)
            return fail();
        Joint j;
        j.name = name;
        if (verb == "rig+") {
            j.a = local(2);
            j.b = local(4);
        } else {
            j.parent = find(w[2]);
            if (j.parent < 0)
                return fail();
            j.a = r.joints[j.parent].b;
            j.b = local(3);
        }
        r.joints << j;
        for (auto &angles : r.poses)
            angles << 0.;
    } else if (k >= 0 && verb == "pose" && w.size() == 3) {
        double angle = number(2);
        if (std::abs(angle) > 180)
            return fail();
        r.joints[k].key(frame, angle);
    } else if (k >= 0 && verb == "pose" && w.size() == 5 && w[2] == "at") {
        if (!r.pull(frame, { rig::point(local(3)), k, 2, -1, 0, frame, frame }))
            return fail();
    } else if (k >= 0 && verb == "pin" && w.size() == 6) {
        const auto a = number(4), b = number(5);
        if (!good || a < 1 || a > b || b > scene.frameCount || std::floor(a) != a
            || std::floor(b) != b)
            return fail();
        r.pins << WpPin { rig::point(local(2)), k, 2, -1, 0, int(a) - 1, int(b) - 1 };
    } else
        return fail();
    if (!good || !r.valid())
        return fail();
    doc.setRig(l->uid, r, QObject::tr("Edit Rig"));
    return { QStringLiteral("ok") };
}
}
