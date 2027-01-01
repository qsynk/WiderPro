#include "tools/camera/CameraEdit.h"

#include <algorithm>

namespace wp::cameraedit {

namespace {
    void shift(AnimatedValue &v, int frame, double by, bool autoKey)
    {
        if (autoKey)
            v.setKey(frame, v.valueAt(frame) + by);
        else
            v.mapValues(1, by);
    }
}

void move(CameraState &state, const Scene &scene, int camera, int frame, const QPointF &by,
    bool autoKey)
{
    CameraFollow &follow = state.rig.followOf(camera);
    const bool followed = camera::followWeight(follow, scene.frameCount, frame) > 0;
    // The axis that is followed takes the drag as composition, the other as keys.
    if (followed && follow.horizontal)
        follow.offset.rx() -= by.x();
    else
        shift(state.transform(camera).channel(Channel::PosX), frame, by.x(), autoKey);
    if (followed && follow.vertical)
        follow.offset.ry() -= by.y();
    else
        shift(state.transform(camera).channel(Channel::PosY), frame, by.y(), autoKey);
}

void resize(CameraState &state, int camera, int frame, double factor, bool autoKey)
{
    LayerTransform &t = state.transform(camera);
    const double now = t.channel(Channel::ScaleX).valueAt(frame);
    const double next = std::clamp(now * factor, 0.02, 50.0);
    factor = now != 0 ? next / now : 1;
    for (const Channel c : { Channel::ScaleX, Channel::ScaleY }) {
        AnimatedValue &v = t.channel(c);
        if (autoKey)
            v.setKey(frame, v.valueAt(frame) * factor);
        else
            v.mapValues(factor, 0);
    }
}

void turn(CameraState &state, int camera, int frame, double degrees, bool autoKey)
{
    shift(state.transform(camera).channel(Channel::Rotation), frame, degrees, autoKey);
}

} // namespace wp::cameraedit
