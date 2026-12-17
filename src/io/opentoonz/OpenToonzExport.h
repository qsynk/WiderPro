#pragma once
#include <QString>

#include <functional>
namespace wp {
class Scene;
namespace io {
    // Writes a new directory containing scene.tnz and camera-sized PNG levels.
    // Groups, transforms and opacity are baked. Column visibility remains editable.
    // No audio, vector editability, adjustment layers or inter-layer compositing.
    QString exportOpenToonz(const Scene &, const QString &directory,
        const std::function<bool(int, int)> &progress = { });
}
}
