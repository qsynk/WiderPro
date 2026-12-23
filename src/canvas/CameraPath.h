#pragma once

#include <QVector>

class QPainter;

namespace wp {
class CanvasView;
class Scene;
// Frames whose field rectangle the camera path draws: a sample of the frames
// where the camera moves, always with the first and last move and some keys.
QVector<int> cameraFieldFrames(const Scene &scene);
void paintCameraPath(CanvasView &view, QPainter &p);
} // namespace wp
