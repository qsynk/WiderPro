#pragma once

#include <optional>

namespace wp {

struct LayerEffect;
class Layer;
class Scene;

// How far an effect carries colour from the art it is made of, in the pixels
// it works on. None: its picture depends on all of it (or on where it lies in
// the picture), so a changed part cannot be redrawn alone.
std::optional<double> effectSpill(const LayerEffect &effect, double pixelsPerUnit);

// The same for everything enabled on one layer, added up.
std::optional<double> layerSpill(const Layer &layer, int frame, double pixelsPerUnit);

// ... and on every layer of the scene. `stagePixels` is pixels per stage unit.
std::optional<double> sceneSpill(const Scene &scene, int frame, double stagePixels);

} // namespace wp
