#pragma once

#include "core/Layer.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"

#include <memory>

namespace wp {
// Keep just enough of the layer tree to evaluate this cel without touching
// the document from a worker. Rig snapshots are immutable across edits.
struct ThumbnailSource {
    std::unique_ptr<Layer> parent;
    Layer layer;
    Drawing drawing;
    PaletteList palettes;

    ThumbnailSource(const Layer &source, const Drawing &cel, const PaletteList &colours)
        : layer(LayerType::Drawing, source.name)
        , drawing(cel)
        , palettes(colours)
    {
        layer.rig = source.rig;
        if (source.parent && source.parent->rig) {
            parent = std::make_unique<Layer>(LayerType::Group, source.parent->name);
            parent->rig = source.parent->rig;
            layer.parent = parent.get();
            layer.transform = source.transform;
            layer.rigidJoint = source.rigidJoint;
        }
        layer.subLayers = source.subLayers;
        layer.artMode = source.artMode;
        layer.monochrome = source.monochrome;
        fillops::detachDrawingPaths(drawing);
    }
};
}
