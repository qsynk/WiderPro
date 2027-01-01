#pragma once

#include "core/Layer.h"
#include "core/ViewOptions.h"

#include <QSet>

#include <algorithm>

namespace wp::onionskin {

struct SkinTarget {
    Uid layerUid = 0;
    int frame = 0; // Timeline frame where this skin appears
    int sourceFrame = 0; // Layer::sourceFrame(frame)
    int distance = 1; // 1 = nearest
    bool before = true; // Previous vs next
    QString drawingName;
    double opacity = 1.;
    QPointF shift; // Stage offset of a skin taken off the pegs
};

// Shared by the renderer and the untinted colour picker. Nearest first.
inline QVector<SkinTarget> visibleSkins(const Layer &layer, int frame, const OnionSkinSettings &s)
{
    QVector<SkinTarget> skins;
    if (!s.enabled || !layer.isDrawingLayer() || !layer.isEffectivelyVisible()
        || layer.selectionStore)
        return skins;

    const int count = int(layer.exposure.size());
    if (frame < 0 || frame >= count || count < 2)
        return skins;
    const QString currentName = layer.drawingNameAt(layer.sourceFrame(frame));

    for (int dir : { -1, 1 }) {
        const int wanted = dir < 0 ? s.previous : s.next;
        if (wanted <= 0)
            continue;
        int found = 0;
        QString last = currentName;
        // Search at most one turn, even on a loop made entirely of holds.
        int f = frame;
        for (int step = 1; step < count && found < wanted; ++step) {
            f += dir;
            if (f < 0 || f >= count) {
                if (!s.cycle)
                    break;
                f = dir < 0 ? count - 1 : 0;
            }
            const int src = layer.sourceFrame(f);
            const QString name = layer.drawingNameAt(src);
            if (s.byDrawings) {
                if (name.isEmpty() || name == last || (s.cycle && name == currentName))
                    continue;
                last = name;
            }
            const Drawing *d = layer.findDrawing(name);
            if (!d) {
                if (!s.byDrawings)
                    ++found;
                continue;
            }
            if (!drawingPassesMarkFilter(*d, s.markFilter))
                continue;
            ++found;
            const QVector<double> &perOffset = dir < 0 ? s.previousOpacities : s.nextOpacities;
            double op = 0.0;
            if (found - 1 < perOffset.size()) {
                op = std::clamp(perOffset[found - 1], 0.0, 1.0);
            } else {
                const double fade = 1.0 - s.falloff * double(found - 1) / double(wanted);
                op = std::clamp(s.opacity * fade, 0.05, 1.0);
            }
            if (op <= 0.0)
                continue;
            skins.push_back({ layer.uid, f, src, found, dir < 0, name, op, s.shift(dir < 0, found) });
        }
    }

    // Nearest first; prefer previous skin over next skin at equal distance.
    std::stable_sort(skins.begin(), skins.end(), [](const SkinTarget &a, const SkinTarget &b) {
        if (a.distance != b.distance)
            return a.distance < b.distance;
        return a.before && !b.before;
    });
    if (s.cycle) {
        // Short loops may be reached from both ends. Composite each frame once.
        QSet<QString> drawings;
        QSet<int> frames;
        skins.removeIf([&](const SkinTarget &skin) {
            if (s.byDrawings) {
                if (drawings.contains(skin.drawingName))
                    return true;
                drawings.insert(skin.drawingName);
            } else {
                if (frames.contains(skin.frame))
                    return true;
                frames.insert(skin.frame);
            }
            return false;
        });
    }
    return skins;
}

} // namespace wp::onionskin
