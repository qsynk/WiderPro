#include "core/Animation.h"

#include <QCoreApplication>
#include <QSet>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

    double cubic(double p0, double p1, double p2, double p3, double t)
    {
        const double u = 1.0 - t;
        return u * u * u * p0 + 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t * p3;
    }

} // namespace

const Keyframe *AnimatedValue::key(int frame) const
{
    auto it = m_keys.constFind(frame);
    return it == m_keys.cend() ? nullptr : &it.value();
}

int AnimatedValue::previousKeyFrame(int frame) const
{
    auto it = m_keys.lowerBound(frame);
    if (it == m_keys.cbegin())
        return -1;
    --it;
    return it.key();
}

int AnimatedValue::nextKeyFrame(int frame) const
{
    auto it = m_keys.upperBound(frame);
    return it == m_keys.cend() ? -1 : it.key();
}

double AnimatedValue::segmentValue(const Keyframe &a, const Keyframe &b, double frame) const
{
    const double span = double(b.frame - a.frame);
    if (span <= 0)
        return b.value;
    switch (a.interp) {
    case Interpolation::Constant:
        return a.value;
    case Interpolation::Linear:
        return a.value + (b.value - a.value) * ((frame - a.frame) / span);
    case Interpolation::Smooth:
        break;
    }

    // Cubic Bezier in (time, value). Clamp handle times inside the segment so
    // time stays monotonic, then solve t for the requested frame.
    const double x0 = a.frame;
    const double x3 = b.frame;
    const double x1 = std::clamp(x0 + a.outHandle.x(), x0, x3);
    const double x2 = std::clamp(x3 + b.inHandle.x(), x0, x3);
    const double y0 = a.value, y1 = a.value + a.outHandle.y();
    const double y2 = b.value + b.inHandle.y(), y3 = b.value;

    double lo = 0.0, hi = 1.0, t = (frame - x0) / span;
    for (int i = 0; i < 40; ++i) {
        const double x = cubic(x0, x1, x2, x3, t);
        if (std::abs(x - frame) < 1e-6)
            break;
        if (x < frame)
            lo = t;
        else
            hi = t;
        t = 0.5 * (lo + hi);
    }
    return cubic(y0, y1, y2, y3, t);
}

double AnimatedValue::steppedFrame(double frame) const
{
    if (m_step <= 1 || m_keys.isEmpty())
        return frame;
    const int origin = m_keys.firstKey();
    if (frame <= origin)
        return frame;
    const int f = int(std::floor(frame));
    return double(f - (f - origin) % m_step);
}

double AnimatedValue::valueAt(double frame) const
{
    if (m_keys.isEmpty())
        return m_base;
    if (frame < m_keys.last().frame)
        frame = steppedFrame(frame); // At and after the last key the value is final
    const Keyframe &first = m_keys.first();
    if (frame <= first.frame)
        return first.value;
    const Keyframe &last = m_keys.last();
    if (frame >= last.frame)
        return last.value;

    auto it = m_keys.upperBound(int(std::floor(frame)));
    // `it` is the first key strictly after floor(frame); its predecessor starts the segment.
    const auto prevIt = std::prev(it);
    const Keyframe &b = it.value();
    const Keyframe &a = prevIt.value();
    return segmentValue(a, b, frame);
}

bool AnimatedValue::setValue(int frame, double value, bool createKey)
{
    if (!isAnimated() && !createKey) {
        m_base = value;
        return true;
    }
    if (createKey || hasKey(frame)) {
        setKey(frame, value);
        return true;
    }
    return false;
}

void AnimatedValue::mapValues(double scale, double offset)
{
    if (scale == 1 && offset == 0)
        return;
    m_base = m_base * scale + offset;
    for (Keyframe &key : m_keys) {
        key.value = key.value * scale + offset;
        key.inHandle.ry() *= scale;
        key.outHandle.ry() *= scale;
    }
}

void AnimatedValue::setKey(int frame, double value)
{
    auto it = m_keys.find(frame);
    if (it != m_keys.end()) {
        it->value = value;
    } else {
        Keyframe k;
        k.frame = frame;
        k.value = value;
        // Inherit the interpolation of the segment we split.
        const int prev = previousKeyFrame(frame);
        k.interp = prev >= 0 ? m_keys[prev].interp : m_defaultInterp;
        m_keys.insert(frame, k);
    }
    updateAutoTangents();
}

void AnimatedValue::setKey(const Keyframe &key)
{
    m_keys.insert(key.frame, key);
    updateAutoTangents();
}

void AnimatedValue::removeKey(int frame)
{
    if (m_keys.size() == 1 && m_keys.contains(frame))
        m_base = m_keys.first().value; // keep the pose when the last key goes
    m_keys.remove(frame);
    updateAutoTangents();
}

void AnimatedValue::moveKey(int from, int to)
{
    if (from == to || !m_keys.contains(from))
        return;
    Keyframe k = m_keys.take(from);
    k.frame = to;
    m_keys.insert(to, k);
    updateAutoTangents();
}

void AnimatedValue::clearKeys()
{
    if (!m_keys.isEmpty())
        m_base = m_keys.first().value;
    m_keys.clear();
}

void AnimatedValue::setInterpolation(int frame, Interpolation interp)
{
    auto it = m_keys.find(frame);
    if (it != m_keys.end()) {
        it->interp = interp;
        updateAutoTangents();
    }
}

void AnimatedValue::updateAutoTangents()
{
    if (m_keys.isEmpty())
        return;
    QList<int> frames = m_keys.keys();
    for (int i = 0; i < frames.size(); ++i) {
        Keyframe &k = m_keys[frames[i]];
        if (!k.autoTangents)
            continue;
        const Keyframe *prev = i > 0 ? &m_keys[frames[i - 1]] : nullptr;
        const Keyframe *next = i + 1 < frames.size() ? &m_keys[frames[i + 1]] : nullptr;

        double slope = 0.0; // value per frame
        if (prev && next) {
            const bool extreme = (k.value >= prev->value && k.value >= next->value)
                || (k.value <= prev->value && k.value <= next->value);
            if (!extreme)
                slope = (next->value - prev->value) / double(next->frame - prev->frame);
        }
        // Handles reach a third of the way to the neighbours (classic ease in/out).
        const double inLen = prev ? (k.frame - prev->frame) / 3.0 : 0.0;
        const double outLen = next ? (next->frame - k.frame) / 3.0 : 0.0;
        k.inHandle = QPointF(-inLen, -slope * inLen);
        k.outHandle = QPointF(outLen, slope * outLen);
    }
}

QString channelName(Channel c)
{
    static const char *names[] = {
        QT_TRANSLATE_NOOP("wp", "Position X"),
        QT_TRANSLATE_NOOP("wp", "Position Y"),
        QT_TRANSLATE_NOOP("wp", "Position Z"),
        QT_TRANSLATE_NOOP("wp", "Rotation"),
        QT_TRANSLATE_NOOP("wp", "Scale X"),
        QT_TRANSLATE_NOOP("wp", "Scale Y"),
        QT_TRANSLATE_NOOP("wp", "Skew"),
        QT_TRANSLATE_NOOP("wp", "Pivot X"),
        QT_TRANSLATE_NOOP("wp", "Pivot Y"),
        QT_TRANSLATE_NOOP("wp", "Opacity"),
    };
    const int i = int(c);
    if (i < 0 || i >= kChannelCount)
        return {};
    return QCoreApplication::translate("wp", names[i]);
}

QTransform LayerTransform::matrixAt(double frame) const
{
    const double px = channel(Channel::PivotX).valueAt(frame);
    const double py = channel(Channel::PivotY).valueAt(frame);
    QTransform t;
    t.translate(channel(Channel::PosX).valueAt(frame), channel(Channel::PosY).valueAt(frame));
    t.translate(px, py);
    t.rotate(channel(Channel::Rotation).valueAt(frame));
    const double skew = channel(Channel::Skew).valueAt(frame);
    if (!qFuzzyIsNull(skew))
        t.shear(std::tan(qDegreesToRadians(std::clamp(skew, -85.0, 85.0))), 0);
    t.scale(channel(Channel::ScaleX).valueAt(frame), channel(Channel::ScaleY).valueAt(frame));
    t.translate(-px, -py);
    return t;
}

double LayerTransform::opacityAt(double frame) const
{
    return std::clamp(channel(Channel::Opacity).valueAt(frame) / 100.0, 0.0, 1.0);
}

bool LayerTransform::hasKeyAt(int frame) const
{
    for (const AnimatedValue &v : channels)
        if (v.hasKey(frame))
            return true;
    return false;
}

bool LayerTransform::isAnimated() const
{
    for (const AnimatedValue &v : channels)
        if (v.isAnimated())
            return true;
    return false;
}

QList<int> LayerTransform::keyFrames() const
{
    QSet<int> set;
    for (const AnimatedValue &v : channels)
        for (auto it = v.keys().cbegin(); it != v.keys().cend(); ++it)
            set.insert(it.key());
    QList<int> list(set.begin(), set.end());
    std::sort(list.begin(), list.end());
    return list;
}

void LayerTransform::keyAll(int frame)
{
    for (AnimatedValue &v : channels)
        v.setKey(frame, v.valueAt(frame));
}

void LayerTransform::removeKeysAt(int frame)
{
    for (AnimatedValue &v : channels)
        v.removeKey(frame);
}

void LayerTransform::setInterpolationAt(int frame, Interpolation interp)
{
    for (AnimatedValue &v : channels)
        v.setInterpolation(frame, interp);
}

void LayerTransform::setStep(int step)
{
    for (AnimatedValue &v : channels)
        v.setStep(step);
}

int LayerTransform::step() const
{
    int s = 1;
    for (const AnimatedValue &v : channels)
        s = std::max(s, v.step());
    return s;
}

} // namespace wp
