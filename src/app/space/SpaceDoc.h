#pragma once

// The 3D scene of a layer as the interface edits it: which layer is meant,
// what stands in it at the current frame, and changes to it that are one undo
// step and, in an animation, keys on the timeline.

#include "core/Layer.h"
#include "core/Scene3D.h"
#include "widerpro_rs.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QStringList>
#include <QTransform>
#include <QVector3D>

#include <array>
#include <memory>

namespace wp {
class Document;
}

namespace wp::space {

using Vec = std::array<double, 3>;

Vec operator+(const Vec &a, const Vec &b);
Vec operator-(const Vec &a, const Vec &b);
Vec operator*(const Vec &a, double k);
double dot(const Vec &a, const Vec &b);
Vec cross(const Vec &a, const Vec &b);
double length(const Vec &a);
Vec normalised(const Vec &a);
Vec vecOf(const QJsonValue &v);
// "x y z" with enough digits for a script.
QString words(const Vec &v);
// "x,y,z" for key=value settings.
QString commas(const Vec &v);
QString quoted(const QString &name);

bool isSpaceLayer(const Layer *layer);
// The 3D layer being worked on: the current layer if it is one, else the
// front-most visible and unlocked one. 0: the scene has none.
Uid activeLayer(const Document &doc);
// As activeLayer, else a hidden one: its camera still says how things lie.
Uid viewLayer(const Document &doc);
// The 3D layer for new objects: the active one, or a new empty one under the
// current drawing layer, so that one can draw over it. Made current.
Uid ensureLayer(Document &doc);
// A new empty 3D layer under the current one, made current.
Uid addSpaceLayer(Document &doc);

// The scene as it stands at `frame`, with the animated values applied. The
// layer's own scene when nothing is animated (never change it in place).
std::shared_ptr<const Scene3D> posed(const Layer &layer, double frame);

QJsonObject outline(const Scene3D &space);
QJsonArray objects(const Scene3D &space);
QJsonObject object(const Scene3D &space, int id);
int currentObject(const Scene3D &space); // 0: none
bool isFigure(const QJsonObject &object);
// Every bone now: name, human, parent, head, tail (world), pose, move.
QJsonArray bones(const Scene3D &space, int object);

// Applies operations to the 3D scene of `layer` as it stands at the current
// frame, as one undo step (equal non-empty mergeKeys merge).
bool edit(Document &doc, Uid layer, const QString &script, const QString &text,
    QString *error = nullptr, const QString &mergeKey = {});
// Puts a changed copy of posed(layer, frame) into the layer. Values that have
// keys, and in an animation every value of a figure that has keys, get a key
// at the frame.
void commit(Document &doc, Uid layer, std::shared_ptr<Scene3D> next, const QString &text,
    const QString &mergeKey = {});

// Keys for the pose and place of the figure (or the place of another object)
// at the current frame. False when there is nothing to key.
bool keyObject(Document &doc, Uid layer, int object);
bool removeKeys(Document &doc, Uid layer, int object);
bool hasKeys(const Layer &layer, const Scene3D &space, int object);

// Keys for the camera (place, what it looks at, lens) at the current frame:
// two of them are a walk through the scene.
bool keyCamera(Document &doc, Uid layer);
// Keys values such as "light/2/az" at the current frame.
bool keyValues(Document &doc, Uid layer, const QStringList &paths);
// Keys that take the camera once round what it looks at, over all frames.
bool turntable(Document &doc, Uid layer);
// The keys of the 3D values of a layer, for the timeline.
QList<int> keyFrames(const Layer &layer);
bool hasKeyAt(const Layer &layer, int frame);
void moveKeys(Document &doc, Uid layer, int from, int to);

// Turns the camera of the scene so that `object` (0: everything) fills the
// picture, keeping the direction unless `azimuth`/`elevation` are given.
// `fill`: how much of the picture the thing takes. `area`: the part of the
// picture (pixels of the frame) it is to stand in; empty: all of it.
QString framingScript(const Scene3D &space, const QSize &frame, int object, const double *azimuth,
    const double *elevation, double fill = 0.86, const QRectF &area = {});
// A view of the camera frame size with the camera of the scene.
WpSpaceView frameView(const QSize &frame);
// From pixels of that view to the stage, for a 3D layer at `frame`.
QTransform pictureToStage(const Document &doc, const Layer &layer, int frame);

} // namespace wp::space
