#pragma once

// Helpers that keep wall-clock assertions meaningful under parallel ctest.
//
// Absolute limits are scaled by a calibration loop (how slow is this machine
// right now?) so a loaded CI box does not fail them, while a real regression
// (typically 5x or more) still does. WIDERPRO_PERF_STRICT=1 turns the scaling
// off and keeps the plain absolute limits, for quiet dedicated machines.

#include <QElapsedTimer>
#include <QtGlobal>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace wptest {

inline bool perfStrict()
{
    return qEnvironmentVariableIntValue("WIDERPRO_PERF_STRICT") == 1;
}

// Best (smallest) nanoseconds of n runs of fn.
template <class F>
qint64 bestNs(int n, F &&fn)
{
    qint64 best = std::numeric_limits<qint64>::max();
    for (int i = 0; i < n; ++i) {
        QElapsedTimer t;
        t.start();
        fn();
        best = std::min<qint64>(best, t.nsecsElapsed());
    }
    return best;
}

// How much slower than an idle machine is this one right now? >= 1, capped.
// The reference workload takes roughly 20 ms on an idle desktop core.
inline double perfScale()
{
    static const double scale = [] {
        if (perfStrict())
            return 1.0;
        const qint64 ns = bestNs(5, [] {
            volatile std::uint64_t x = 1;
            for (int i = 0; i < 20000000; ++i)
                x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        });
        return std::clamp(double(ns) / 20e6, 1.0, 25.0);
    }();
    return scale;
}

// An absolute limit in ms, scaled to the current machine speed.
inline double perfLimitMs(double ms)
{
    return ms * perfScale();
}

// For "A must be at least k times cheaper than B" checks: the factor k is
// relaxed to two thirds (never below 1) unless strict, because both sides are noisy.
inline bool cheaperBy(double a, double b, double k)
{
    return perfStrict() ? a * k <= b : a * std::max(1.0, k * 2 / 3) <= b;
}

} // namespace wptest
