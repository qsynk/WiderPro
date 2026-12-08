#pragma once

#include "core/Animation.h"
#include "core/Guide.h"
#include "core/Layer.h"
#include "core/Palette.h"
#include "core/Timesheet.h"

#include <QColor>
#include <QRectF>
#include <QVector>

#include <functional>
#include <memory>

namespace wp {

// The whole animation: settings, palettes, layer tree, camera and guides.
// Scene coordinates: pixels at 100% camera zoom, origin at the camera centre,
// +x right, +y down.
class Scene {
public:
    Scene();
    ~Scene();
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;

    QString name;
    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    int frameCount = 48;
    QColor backgroundColor = Qt::white;

    PaletteList palettes;
    std::unique_ptr<Layer> root; // Invisible root group; its children are the top-level layers
    // Camera: PosX/PosY pan, ScaleX zoom (ScaleY mirrors it), Rotation roll.
    LayerTransform camera;
    QVector<Guide> guides;
    Timesheet timesheet;
    CutInfo cut;

    QRectF cameraRect() const { return QRectF(-width / 2.0, -height / 2.0, width, height); }
    // Maps stage coordinates to output image pixels at `frame` (0,0 = top-left of the frame).
    QTransform cameraToOutput(double frame, double outputScale = 1.0) const;

    Layer *findLayer(Uid uid) const;
    // Depth-first, front to back, as shown in the timeline. Skips children of
    // collapsed containers when visibleRowsOnly is set.
    QVector<Layer *> layersInOrder(bool visibleRowsOnly = false) const;
    QVector<Layer *> drawingLayers() const;
    void forEachLayer(const std::function<void(Layer *)> &fn) const;

    void setFrameCount(int count);
    QString uniqueLayerName(const QString &base) const;

    // A new scene with one drawing layer and the default palette.
    static std::unique_ptr<Scene> createDefault();
};

} // namespace wp
