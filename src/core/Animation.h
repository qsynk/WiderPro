#pragma once

#include <QMap>
#include <QPointF>
#include <QString>
#include <QTransform>

namespace wp {

enum class Interpolation {
    Smooth, // Motion keyframe: Bezier curve with ease handles
    Linear, // Motion keyframe: straight line
    Constant, // Stop-motion keyframe: hold until the next key
};

struct Keyframe {
    int frame = 0; // 0-based
    double value = 0.0;
    // Interpolation of the segment that STARTS at this key.
    Interpolation interp = Interpolation::Smooth;
    // Bezier handles for Smooth segments, relative to the key: x in frames
    // (out: >= 0, in: <= 0), y in value units. When autoTangents is true they
    // are recomputed from the neighbouring keys (Catmull-Rom style, flat at
    // extremes) whenever keys change.
    QPointF inHandle;
    QPointF outHandle;
    bool autoTangents = true;
};

// A double-valued property that may be animated with keyframes.
class AnimatedValue {
public:
    explicit AnimatedValue(double baseValue = 0.0)
        : m_base(baseValue)
    {
    }

    double valueAt(double frame) const;
    bool isAnimated() const { return !m_keys.isEmpty(); }

    const QMap<int, Keyframe> &keys() const { return m_keys; }
    bool hasKey(int frame) const { return m_keys.contains(frame); }
    const Keyframe *key(int frame) const;
    int previousKeyFrame(int frame) const; // -1 when none
    int nextKeyFrame(int frame) const; // -1 when none

    // Not animated: sets the base value. Animated: sets/creates a key at
    // `frame` when createKey is true or a key already exists there; otherwise
    // offsets nothing and returns false.
    bool setValue(int frame, double value, bool createKey);
    void setKey(int frame, double value);
    void setKey(const Keyframe &key);
    void removeKey(int frame);
    void moveKey(int from, int to);
    void clearKeys();
    void setInterpolation(int frame, Interpolation interp);
    void setDefaultInterpolation(Interpolation interp) { m_defaultInterp = interp; }

    double baseValue() const { return m_base; }
    void setBaseValue(double v) { m_base = v; }

    // Recomputes handles of keys that have autoTangents set.
    void updateAutoTangents();

private:
    double segmentValue(const Keyframe &a, const Keyframe &b, double frame) const;

    double m_base = 0.0;
    QMap<int, Keyframe> m_keys;
    Interpolation m_defaultInterp = Interpolation::Smooth;
};

enum class Channel : int {
    PosX = 0,
    PosY,
    PosZ,
    Rotation, // degrees, clockwise
    ScaleX,
    ScaleY,
    Skew, // degrees
    PivotX,
    PivotY,
    Opacity, // 0..100
    Count,
};
constexpr int kChannelCount = int(Channel::Count);
QString channelName(Channel c);

// Animated 2D transform of a layer (relative to its parent).
struct LayerTransform {
    AnimatedValue channels[kChannelCount] = {
        AnimatedValue(0),
        AnimatedValue(0),
        AnimatedValue(0),
        AnimatedValue(0),
        AnimatedValue(1),
        AnimatedValue(1),
        AnimatedValue(0),
        AnimatedValue(0),
        AnimatedValue(0),
        AnimatedValue(100),
    };

    AnimatedValue &channel(Channel c) { return channels[int(c)]; }
    const AnimatedValue &channel(Channel c) const { return channels[int(c)]; }

    // Local matrix at `frame` (maps child coordinates to parent coordinates):
    // translate(pos) * translate(pivot) * rotate * skew * scale * translate(-pivot)
    QTransform matrixAt(double frame) const;
    double opacityAt(double frame) const; // 0..1
    bool hasKeyAt(int frame) const; // Any channel
    bool isAnimated() const;
    QList<int> keyFrames() const; // Union of all channel keys, sorted

    // Sets/creates keys on all transform channels at `frame` from their current values.
    void keyAll(int frame);
    void removeKeysAt(int frame);
    void setInterpolationAt(int frame, Interpolation interp);
};

} // namespace wp
