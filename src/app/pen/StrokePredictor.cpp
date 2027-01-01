#include "app/pen/StrokePredictor.h"

#include <QLineF>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr qint64 kWindowMs = 40; // Older samples say nothing about now
    constexpr double kResting = 0.04; // View pixels per millisecond
} // namespace

void StrokePredictor::begin(int aheadMs)
{
    m_ahead = std::clamp(aheadMs, 0, 16);
    m_samples.clear();
}

void StrokePredictor::add(const QPointF &pos, qint64 timeMs)
{
    if (!m_samples.isEmpty() && timeMs <= m_samples.last().ms) {
        m_samples.last().pos = pos; // Same instant: the newer place counts
        return;
    }
    m_samples.push_back({ pos, timeMs });
    while (m_samples.size() > 2 && (m_samples.size() > 12 || timeMs - m_samples.first().ms > kWindowMs))
        m_samples.removeFirst();
}

QVector<QPointF> StrokePredictor::guess() const
{
    const qsizetype n = m_samples.size();
    if (m_ahead <= 0 || n < 3)
        return {};
    const Sample &last = m_samples.last();
    // Velocity over the newest part of the window and over the part before it.
    qsizetype mid = n - 2;
    while (mid > 1 && last.ms - m_samples[mid].ms < 10)
        --mid;
    qsizetype first = mid - 1;
    while (first > 0 && m_samples[mid].ms - m_samples[first].ms < 10)
        --first;
    const auto velocity = [this](qsizetype from, qsizetype to) {
        const double ms = double(std::max<qint64>(1, m_samples[to].ms - m_samples[from].ms));
        return (m_samples[to].pos - m_samples[from].pos) / ms;
    };
    const QPointF now = velocity(mid, n - 1), before = velocity(first, mid);
    const double speed = std::hypot(now.x(), now.y()), was = std::hypot(before.x(), before.y());
    if (speed < kResting)
        return {};
    // How straight the pen is going: 1 on a line, 0 from a right angle on.
    const double straight = was < kResting
        ? 0.5
        : std::max(0.0, (now.x() * before.x() + now.y() * before.y()) / (speed * was));
    // The turn goes on, a little: the change of direction between the halves.
    const double turn = was < kResting
        ? 0.0
        : std::atan2(before.x() * now.y() - before.y() * now.x(), before.x() * now.x() + before.y() * now.y());
    const double halves = std::max(1.0, (last.ms - m_samples[first].ms) / 2.0);
    const double turnPerMs = std::clamp(turn / halves, -0.03, 0.03);

    QVector<QPointF> out;
    QPointF at = last.pos;
    const int steps = std::max(1, m_ahead / 4);
    const double step = double(m_ahead) / steps;
    double heading = std::atan2(now.y(), now.x()), reach = kReach;
    // A slowing pen goes less far.
    const double pace = speed * straight * std::clamp(was > 0 ? speed / was : 1.0, 0.5, 1.0);
    for (int i = 0; i < steps; ++i) {
        heading += turnPerMs * step;
        const double length = std::min(reach, pace * step);
        if (length < 0.25)
            break;
        reach -= length;
        at += QPointF(std::cos(heading), std::sin(heading)) * length;
        out.push_back(at);
    }
    return out;
}

} // namespace wp
