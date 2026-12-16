#include "core/FlipSequence.h"

#include <algorithm>

namespace wp {

namespace {
    bool runPasses(const Layer &layer, const QString &name, MarkFilter filter)
    {
        if (name.isEmpty())
            return false;
        const Drawing *d = layer.findDrawing(name);
        return d && drawingPassesMarkFilter(*d, filter);
    }
} // namespace

QVector<int> drawingRunStarts(const Layer &layer, int from, int to, MarkFilter filter)
{
    QVector<int> out;
    from = std::max(0, from);
    to = std::min(to, int(layer.exposure.size()) - 1);
    for (int f = from; f <= to; ++f) {
        const QString &name = layer.exposure[f];
        if (name.isEmpty() || (f > from && layer.exposure[f - 1] == name))
            continue;
        if (runPasses(layer, name, filter))
            out.push_back(f);
    }
    return out;
}

int rollFrame(const Layer &layer, int currentFrame, int offset, MarkFilter filter)
{
    const int n = int(layer.exposure.size());
    if (currentFrame < 0 || currentFrame >= n)
        return -1;
    if (offset == 0)
        return layer.exposure[currentFrame].isEmpty() ? -1 : layer.exposureStart(currentFrame);
    const QString cur = layer.exposure[currentFrame];
    const int dir = offset < 0 ? -1 : 1;
    int remaining = std::abs(offset);
    // Start from the frame just outside the current run.
    int f = dir < 0 ? (cur.isEmpty() ? currentFrame : layer.exposureStart(currentFrame)) - 1
                    : currentFrame + 1;
    if (dir > 0 && !cur.isEmpty())
        while (f < n && layer.exposure[f] == cur)
            ++f;
    QString last = cur;
    for (; f >= 0 && f < n; f += dir) {
        const QString &name = layer.exposure[f];
        if (name.isEmpty() || name == last)
            continue;
        last = name;
        if (!runPasses(layer, name, filter))
            continue;
        if (--remaining == 0)
            return layer.exposureStart(f);
    }
    return -1;
}

QVector<int> flipFrames(const Layer &layer, int currentFrame, const FlipSettings &s)
{
    QVector<int> out;
    if (s.source == FlipSettings::Source::Range) {
        const int from = s.rangeFrom >= 0 ? s.rangeFrom : 0;
        const int to = s.rangeTo >= 0 ? s.rangeTo : int(layer.exposure.size()) - 1;
        return drawingRunStarts(layer, from, to, s.filter);
    }
    QVector<int> before;
    for (int i = 1; i <= std::max(0, s.before); ++i) {
        const int f = rollFrame(layer, currentFrame, -i, s.filter);
        if (f < 0)
            break;
        before.push_back(f);
    }
    std::reverse(before.begin(), before.end());
    out = before;
    const int cur = rollFrame(layer, currentFrame, 0, MarkFilter::All);
    if (cur >= 0)
        out.push_back(cur);
    for (int i = 1; i <= std::max(0, s.after); ++i) {
        const int f = rollFrame(layer, currentFrame, i, s.filter);
        if (f < 0)
            break;
        out.push_back(f);
    }
    return out;
}

int keyDrawingFrame(const Layer &layer, int n)
{
    if (n < 1)
        return -1;
    const QVector<int> keys = drawingRunStarts(layer, 0, int(layer.exposure.size()) - 1,
        MarkFilter::Keys);
    // Distinct drawings only: a drawing exposed in two separate places counts once.
    QStringList seen;
    for (int f : keys) {
        const QString &name = layer.exposure[f];
        if (seen.contains(name))
            continue;
        seen << name;
        if (seen.size() == n)
            return f;
    }
    return -1;
}

int filteredPlaybackFrame(const Layer &layer, int frame, int first, MarkFilter filter)
{
    if (filter == MarkFilter::All || !layer.isDrawingLayer() || frame < 0
        || frame >= layer.exposure.size())
        return frame;
    for (int f = frame; f >= std::max(0, first); --f)
        if (runPasses(layer, layer.exposure[f], filter))
            return layer.exposureStart(f) >= first ? layer.exposureStart(f) : f;
    return frame;
}

} // namespace wp
