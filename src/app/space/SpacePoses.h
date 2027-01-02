#pragma once

// Ready poses for the mannequin and other people, made here as directions of
// the limbs, and poses of one's own kept for every project.

#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {
class Scene3D;
}

namespace wp::space {

struct Pose {
    QString id;
    QString name;
    bool own = false;
};

// The built-in ones, then one's own.
QVector<Pose> poses();
// The operations that put figure `object` of `space` into the pose. The figure
// is left standing on the floor. Empty for an unknown pose.
QString poseScript(const Scene3D &space, int object, const QString &id);
// Keeps the figure's pose under `name` for all projects. False when it cannot
// be written.
bool savePose(const Scene3D &space, int object, const QString &name);
bool removePose(const QString &id);
// Where own poses are kept; tests give a folder of their own.
void setPoseFolder(const QString &folder);

} // namespace wp::space
