#pragma once

#include <QMap>
#include <QPointF>
#include <QString>
#include <QTransform>

#include <algorithm>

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

    // Stepped evaluation (G116): the value at frame f is the value at the
    // start of its step of N frames, f - (f - stepStart) % N. 1 = smooth.
    // Steps count from the first key (or frame 0 when there is none).
    int step() const { return m_step; }
    void setStep(int step) { m_step = std::clamp(step, 1, 240); }
    // The frame whose value stands in for `frame` under the current step.
    double steppedFrame(double frame) const;

    double baseValue() const { return m_base; }
    void setBaseValue(double v) { m_base = v; }

    // Recomputes handles of keys that have autoTangents set.
    void updateAutoTangents();

    // Affine change of units for the entire curve, including manual handles.
    void mapValues(double scale, double offset);

private:
    double segmentValue(const Keyframe &a, const Keyframe &b, double frame) const;

    double m_base = 0.0;
    QMap<int, Keyframe> m_keys;
    Interpolation m_defaultInterp = Interpolation::Smooth;
    int m_step = 1;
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
    // Stepped evaluation of every channel (G116): 1 = smooth, 2 = on 2s, ...
    // step() is the largest step of any channel (they match unless set per channel).
    void setStep(int step);
    int step() const;

    void keyAll(int frame);
    void removeKeysAt(int frame);
    void setInterpolationAt(int frame, Interpolation interp);
};

} // namespace wp
