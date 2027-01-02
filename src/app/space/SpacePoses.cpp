#include "app/space/SpacePoses.h"

#include "app/space/SpaceDoc.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace wp::space {

namespace {

    // Each line is one limb and where it points, in the figure's own axes
    // (x to its left, y up, z to its front), or another pose operation.
    // "L" and "R" stand for left and right; parents come first.
    struct Builtin {
        const char *id, *name, *lines;
    };

    const Builtin kPoses[] = {
        { "stand", QT_TRANSLATE_NOOP("wp::Space", "Standing"),
            "LUpperArm .22 -1 0;RUpperArm -.22 -1 0;LLowerArm .1 -1 .1;RLowerArm -.1 -1 .1;"
            "LHand .06 -1 .1;RHand -.06 -1 .1;hands relax" },
        { "relaxed", QT_TRANSLATE_NOOP("wp::Space", "Relaxed"),
            "hips 0 0 -5;spine .05 1 0;chest .03 1 0;head -.08 1 .02;"
            "LUpperLeg .06 -1 0;LLowerLeg 0 -1 0;LFoot .25 -.4 1;"
            "RUpperLeg -.18 -1 .18;RLowerLeg -.06 -1 -.16;RFoot -.45 -.4 1;"
            "LUpperArm .34 -1 -.05;RUpperArm -.2 -1 .04;LLowerArm -.35 -.8 .25;RLowerArm -.08 -1 .12;hands relax" },
        { "walk", QT_TRANSLATE_NOOP("wp::Space", "Walking"),
            "chest 0 1 .06;"
            "LUpperLeg .02 -1 .42;LLowerLeg 0 -1 .16;LFoot 0 -.1 1;"
            "RUpperLeg -.02 -1 -.3;RLowerLeg 0 -1 -.62;RFoot 0 -.85 .5;"
            "RUpperArm -.18 -1 .4;RLowerArm -.1 -.7 .7;LUpperArm .18 -1 -.4;LLowerArm .12 -1 -.15;hands relax" },
        { "run", QT_TRANSLATE_NOOP("wp::Space", "Running"),
            "spine 0 1 .22;chest 0 1 .3;head 0 1 .1;"
            "LUpperLeg .03 -.35 .94;LLowerLeg .02 -1 .02;LFoot 0 -.3 1;"
            "RUpperLeg -.03 -.82 -.57;RLowerLeg -.02 -.18 -1;RFoot 0 -1 -.2;"
            "RUpperArm -.2 -.72 .66;RLowerArm -.02 .55 .83;LUpperArm .2 -.55 -.8;LLowerArm .12 -.62 .6;hands grip" },
        { "jump", QT_TRANSLATE_NOOP("wp::Space", "Jumping"),
            "chest 0 1 .08;head 0 1 .06;"
            "LUpperLeg .18 -.5 .8;LLowerLeg .02 -.75 -.66;LFoot 0 -.7 .7;"
            "RUpperLeg -.1 -1 -.12;RLowerLeg -.05 -.45 -.9;RFoot 0 -1 -.2;"
            "LUpperArm .55 .83 .05;LLowerArm .25 1 .1;RUpperArm -.75 .45 .15;RLowerArm -.45 .9 .2;hands open;lift .25" },
        { "sit", QT_TRANSLATE_NOOP("wp::Space", "Sitting"),
            "LUpperLeg .1 0 1;RUpperLeg -.1 0 1;LLowerLeg 0 -1 .06;RLowerLeg 0 -1 .06;LFoot .05 -.25 1;RFoot -.05 -.25 1;"
            "LUpperArm .14 -1 .16;RUpperArm -.14 -1 .16;LLowerArm -.14 -.35 1;RLowerArm .14 -.35 1;hands relax" },
        { "floor", QT_TRANSLATE_NOOP("wp::Space", "On the floor"),
            "hips -14 0 0;chest 0 1 .12;head 0 1 .12;"
            "LUpperLeg .22 .5 .86;LLowerLeg -.04 -.9 .45;LFoot .1 -.2 1;"
            "RUpperLeg -.3 .06 .95;RLowerLeg .9 -.12 .4;RFoot .6 -.4 .7;"
            "LUpperArm .42 -.9 -.35;LLowerArm .15 -1 -.25;LHand .6 -.3 -.7;"
            "RUpperArm -.18 -.75 .5;RLowerArm .2 -.25 .9;hands relax" },
        { "kneel", QT_TRANSLATE_NOOP("wp::Space", "Kneeling"),
            "chest 0 1 .06;"
            "LUpperLeg .1 .02 1;LLowerLeg .02 -1 0;LFoot 0 -.25 1;"
            "RUpperLeg -.06 -1 -.06;RLowerLeg 0 -.04 -1;RFoot 0 -.5 -.85;"
            "LUpperArm .18 -.85 .45;LLowerArm -.2 -.4 .9;RUpperArm -.2 -1 0;RLowerArm -.08 -1 .12;hands relax" },
        { "reach", QT_TRANSLATE_NOOP("wp::Space", "Reaching up"),
            "spine -.04 1 0;chest -.08 1 0;neck 0 1 -.1;head -.06 1 -.3;"
            "RUpperArm -.14 1 .12;RLowerArm -.04 1 .14;RHand 0 1 .16;"
            "LUpperArm .34 -1 -.1;LLowerArm .16 -1 .05;"
            "RUpperLeg -.05 -1 0;LUpperLeg .16 -1 -.06;LLowerLeg .05 -1 -.16;hands open" },
        { "wave", QT_TRANSLATE_NOOP("wp::Space", "Waving"),
            "head .14 1 .03;"
            "RUpperArm -1 .05 .12;RLowerArm -.22 1 .1;RHand -.05 1 .1;"
            "LUpperArm .22 -1 0;LLowerArm .1 -1 .12;hand L relax;hand R open" },
        { "point", QT_TRANSLATE_NOOP("wp::Space", "Pointing"),
            "chest 0 1 .04;"
            "RUpperArm -.28 .08 1;RLowerArm -.08 .04 1;RHand -.04 0 1;"
            "LUpperArm .42 -.9 -.1;LLowerArm -.62 -.5 .3;LUpperLeg .14 -1 .05;RUpperLeg -.14 -1 .02;"
            "hand L relax;hand R point" },
        { "guard", QT_TRANSLATE_NOOP("wp::Space", "Fighting"),
            "spine 0 1 .1;chest 0 1 .14;head 0 1 .05;"
            "LUpperLeg .2 -.86 .46;LLowerLeg .02 -1 -.12;LFoot .1 -.35 1;"
            "RUpperLeg -.34 -.9 -.26;RLowerLeg -.06 -.88 -.46;RFoot -.65 -.4 .65;"
            "LUpperArm .3 -.62 .72;LLowerArm -.28 .72 .62;RUpperArm -.42 -.82 .36;RLowerArm .42 .72 .55;hands fist" },
        { "punch", QT_TRANSLATE_NOOP("wp::Space", "Punching"),
            "spine .06 1 .16;chest .14 1 .22;head 0 1 .08;"
            "LUpperLeg .2 -.72 .66;LLowerLeg .02 -1 -.04;LFoot .1 -.3 1;"
            "RUpperLeg -.28 -.84 -.46;RLowerLeg -.04 -.76 -.65;RFoot -.5 -.55 .65;"
            "RUpperArm .06 -.02 1;RLowerArm .06 .02 1;RHand .02 0 1;"
            "LUpperArm .4 -.9 .05;LLowerArm -.3 .85 .45;hands fist" },
        { "lie", QT_TRANSLATE_NOOP("wp::Space", "Lying"),
            "hips -90 0 0;LUpperLeg .1 0 1;RUpperLeg -.08 .22 1;RLowerLeg -.02 -.28 1;"
            "LUpperArm .38 0 1;LLowerArm .12 0 1;RUpperArm -.5 0 .85;RLowerArm .35 .1 .9;head .05 .12 -1;hands relax" },
        { "tpose", QT_TRANSLATE_NOOP("wp::Space", "Arms out"), "hands open" },
    };

    QString &folder()
    {
        static QString f;
        return f;
    }

    QString poseFolder()
    {
        if (!folder().isEmpty())
            return folder();
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/poses3d");
    }

    QString expanded(const Builtin &pose, int object)
    {
        QStringList out { QStringLiteral("pose %1 reset").arg(object) };
        double lift = 0;
        for (const QString &entry : QString::fromLatin1(pose.lines).split(QLatin1Char(';'))) {
            QStringList w = entry.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (w.isEmpty())
                continue;
            const QString first = w.takeFirst();
            if (first == QLatin1String("hands")) {
                for (const char *side : { "L", "R" })
                    out << QStringLiteral("hand %1 %2 %3").arg(object).arg(QLatin1String(side), w.value(0));
            } else if (first == QLatin1String("hand")) {
                out << QStringLiteral("hand %1 %2").arg(object).arg(w.join(QLatin1Char(' ')));
            } else if (first == QLatin1String("lift")) {
                lift = w.value(0).toDouble();
            } else if (first == QLatin1String("hips")) {
                out << QStringLiteral("pose %1 hips %2").arg(object).arg(w.join(QLatin1Char(' ')));
            } else {
                QString bone = first;
                if (bone.startsWith(QLatin1Char('L')))
                    bone = QStringLiteral("left") + bone.mid(1);
                else if (bone.startsWith(QLatin1Char('R')))
                    bone = QStringLiteral("right") + bone.mid(1);
                out << QStringLiteral("pose %1 point %2 %3").arg(object).arg(bone, w.join(QLatin1Char(' ')));
            }
        }
        out << QStringLiteral("obj ground %1").arg(object);
        if (lift > 0)
            out << QStringLiteral("pose %1 move hips 0 %2 0").arg(object).arg(lift);
        return out.join(QLatin1Char('\n'));
    }

    QString fileOf(const QString &id)
    {
        return poseFolder() + QLatin1Char('/') + id.mid(4) + QStringLiteral(".json");
    }

} // namespace

void setPoseFolder(const QString &f) { folder() = f; }

QVector<Pose> poses()
{
    QVector<Pose> out;
    for (const Builtin &p : kPoses)
        out.push_back({ QString::fromLatin1(p.id), QCoreApplication::translate("wp::Space", p.name) });
    const QDir dir(poseFolder());
    for (const QFileInfo &file : dir.entryInfoList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name))
        out.push_back({ QStringLiteral("own:") + file.completeBaseName(), file.completeBaseName(), true });
    return out;
}

QString poseScript(const Scene3D &space, int object, const QString &id)
{
    for (const Builtin &p : kPoses)
        if (id == QLatin1String(p.id))
            return expanded(p, object);
    if (!id.startsWith(QLatin1String("own:")))
        return {};
    QFile file(fileOf(id));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
    QStringList out { QStringLiteral("pose %1 reset").arg(object) };
    // Only the bones this figure has.
    for (const QJsonValue &v : bones(space, object)) {
        const QJsonObject b = v.toObject();
        const QString human = b.value(QLatin1String("human")).toString();
        const QString key = human.isEmpty() ? b.value(QLatin1String("name")).toString() : human;
        const QJsonObject pose = kept.value(key).toObject();
        if (pose.isEmpty())
            continue;
        const QString name = quoted(b.value(QLatin1String("name")).toString());
        if (pose.contains(QLatin1String("turn")))
            out << QStringLiteral("pose %1 %2 %3").arg(object).arg(name, words(vecOf(pose.value(QLatin1String("turn")))));
        if (pose.contains(QLatin1String("move")))
            out << QStringLiteral("pose %1 move %2 %3").arg(object).arg(name, words(vecOf(pose.value(QLatin1String("move")))));
    }
    out << QStringLiteral("obj ground %1").arg(object);
    return out.join(QLatin1Char('\n'));
}

bool savePose(const Scene3D &space, int object, const QString &name)
{
    QString safe = name.simplified().left(60);
    for (const char c : { '/', '\\', ':', '*', '?', '"', '<', '>', '|', '.' })
        safe.remove(QLatin1Char(c));
    if (safe.isEmpty())
        return false;
    QJsonObject kept;
    for (const QJsonValue &v : bones(space, object)) {
        const QJsonObject b = v.toObject();
        const QString human = b.value(QLatin1String("human")).toString();
        QJsonObject pose;
        if (length(vecOf(b.value(QLatin1String("pose")))) > 1e-4)
            pose.insert(QStringLiteral("turn"), b.value(QLatin1String("pose")));
        if (length(vecOf(b.value(QLatin1String("move")))) > 1e-5)
            pose.insert(QStringLiteral("move"), b.value(QLatin1String("move")));
        if (!pose.isEmpty())
            kept.insert(human.isEmpty() ? b.value(QLatin1String("name")).toString() : human, pose);
    }
    QDir().mkpath(poseFolder());
    QFile file(poseFolder() + QLatin1Char('/') + safe + QStringLiteral(".json"));
    return file.open(QIODevice::WriteOnly)
        && file.write(QJsonDocument(kept).toJson(QJsonDocument::Compact)) > 0;
}

bool removePose(const QString &id)
{
    return id.startsWith(QLatin1String("own:")) && QFile::remove(fileOf(id));
}

} // namespace wp::space
