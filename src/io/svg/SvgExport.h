#pragma once
#include <QString>

#include <functional>
namespace wp {
class Scene;
namespace io {
    // Transparent camera frame. Exports visible vector cels only, without raster
    // compositing, masks, effects or blend modes. Pressure brushes become outlines.
    // Return an empty string on success. Progress returns false to cancel.
    QString exportSvg(const Scene &, int frame, const QString &path,
        const std::function<bool(int, int)> &progress = { });
}
}
