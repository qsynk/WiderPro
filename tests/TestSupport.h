#pragma once

#include "core/Document.h"

namespace wptest {

// New drawing layers are bitmap by default. Tests written for the vector
// tools call this right after building their document so every drawing layer
// (and sub-layer) of the scene is vector, as those tests expect.
inline void useVectorArt(wp::Document &doc)
{
    doc.scene().forEachLayer([](wp::Layer *l) {
        if (l->type != wp::LayerType::Drawing)
            return;
        l->artMode.fill(wp::ArtMode::Vector);
        for (wp::SubLayerDef &d : l->subLayers)
            d.mode = wp::ArtMode::Vector;
    });
}

} // namespace wptest
