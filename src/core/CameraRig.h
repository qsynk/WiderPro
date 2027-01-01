#pragma once

#include "core/Animation.h"
#include "core/Types.h"

#include <QJsonObject>
#include <QMap>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QTransform>
#include <QVector>

#include <functional>
#include <mutex>
#include <optional>

// What the scene camera can do beyond its keys: following something, more than
// one camera in a cut, layers at a distance, and ready-made moves.

namespace wp {

class Scene;
class Layer;
struct Drawing;
struct CameraShake;
struct CameraState;

// The camera goes after a target. The keys of the camera keep deciding zoom and
// rotation; where it looks comes from the target.
struct CameraFollow {
    enum class Target { None, Layer, Points };
    Target target = Target::None;
    bool enabled = true;
    Uid layer = 0; // The layer, group or peg that is followed, or tracked in
    QMap<int, QPointF> points; // Clicked or tracked places, stage coordinates
    QSizeF box { 160, 160 }; // What "Track" compares, stage units
    double closeness = 70; // Percent: 100 sticks to the target, 0 drifts after it
    double deadZone = 0; // Percent of the frame in which the target moves freely
    int lookAhead = 0; // Frames the camera runs ahead
    bool horizontal = true;
    bool vertical = true;
    int from = 0;
    int to = -1; // -1: to the end
    int blendIn = 0; // Frames over which it takes hold
    int blendOut = 0;
    QRectF border; // The frame stays inside it; empty: anywhere
    double borderDepth = 0; // How far away the picture with that border is
    QPointF offset; // Where in the frame the target sits, from its centre

    bool active() const
    {
        return enabled
            && (target == Target::Layer ? layer != 0
                                        : target == Target::Points && !points.isEmpty());
    }
    bool operator==(const CameraFollow &) const = default;
};

// A further camera of the same cut (camera A is Scene::camera).
struct CameraSetup {
    LayerTransform move;
    CameraFollow follow;
};

// The followed path is worked out once and kept until something changes.
struct CameraCache {
    std::mutex mutex;
    QVector<QVector<QPointF>> paths; // One per camera, by frame from `from`; empty: not yet
    CameraCache() = default;
    CameraCache(const CameraCache &) { } // A copy of the scene works out its own
    CameraCache &operator=(const CameraCache &)
    {
        const std::lock_guard lock(mutex);
        paths.clear();
        return *this;
    }
};

struct CameraRig {
    CameraFollow follow; // Of camera A
    QVector<CameraSetup> others; // Cameras B, C, ...
    QMap<int, int> cuts; // From this frame on, the camera with this number (0 = A)
    mutable CameraCache cache;

    int cameraCount() const { return 1 + int(others.size()); }
    int cameraAt(double frame) const;
    const CameraFollow &followOf(int camera) const;
    CameraFollow &followOf(int camera);
    bool anyFollow() const;
    bool isDefault() const;
    // Something the camera may look at changed.
    void touch()
    {
        const std::lock_guard lock(cache.mutex);
        cache.paths.clear();
    }

    QJsonObject toJson() const; // Empty when there is nothing to keep
    void fromJson(const QJsonObject &o);
};

enum class CameraMove {
    PushIn,
    PullOut,
    PanLeft,
    PanRight,
    TruckIn,
    WhipPan,
    ZoomBurst,
    ArcRoll,
    FocusTo,
    ShakeSmall,
    ShakeStrong,
    Handheld,
};
enum class CameraEase { Smooth, Linear, EaseIn, EaseOut };

namespace camera {

    constexpr double kFocalDistance = 1000; // A layer at this depth moves half as much
    constexpr double kNearest = -600;
    constexpr double kFarthest = 100000;

    QString name(int camera); // "Camera A"
    // The timeline was stretched: switches and followed frames go along.
    void mapFrames(CameraRig &rig, const std::function<int(int)> &map);
    // The picture was scaled by `factor` and its art moved by `by`.
    void mapStage(CameraRig &rig, double factor, const QPointF &by);
    QString moveId(CameraMove move); // "push-in"
    std::optional<CameraMove> moveFromId(const QString &id);

    // The matrix of one camera (camera -> stage) with follow, shake and border.
    QTransform pose(const Scene &scene, int camera, double frame, bool shaken = true);
    // How much of the follow is in effect at this frame, 0..1.
    double followWeight(const CameraFollow &follow, int frameCount, double frame);
    // Where the followed thing is at `frame`, stage coordinates without depth.
    std::optional<QPointF> targetAt(const Scene &scene, const CameraFollow &follow, int frame);
    // The box around what is painted in a drawing.
    QRectF inkBounds(const Drawing &drawing);
    // The same of a layer and everything in it at `frame`, in stage coordinates
    // before depth is applied.
    QRectF layerBounds(const Layer &layer, int frame);

    // Depth: maps where a layer would lie to where this camera shows it.
    double depthOf(const Layer &layer, double frame);
    bool hasDepth(const Scene &scene);
    QTransform parallax(const Scene &scene, double frame, double depth);

    // Everything the cameras see over the cut, for a layer at `depth`.
    QRectF seenArea(const Scene &scene, double depth);
    // The lowest visible layer whose art is as large as the frame.
    const Layer *background(const Scene &scene, int frame);
    // True when the frame looks past the edge of that layer.
    bool edgeSeen(const Scene &scene, int frame);

    // Starts the move from where the camera is at `from`. `focus` is what
    // FocusTo ends on.
    void applyMove(CameraState &state, int camera, CameraMove move, int from, int to,
        CameraEase ease, const QSizeF &frame, const QRectF &focus = {});
    // Turns the follow of a camera into keys; the picture stays the same.
    void bake(const Scene &scene, CameraState &state, int camera);

} // namespace camera
} // namespace wp
