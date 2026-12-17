#pragma once
#include "core/Layer.h"

#include <QStringList>

#include <atomic>
#include <memory>
#include <vector>

namespace wp {
class Document;
namespace io {
    // Read without touching the live document. Only package-local raster assets
    // are decoded. Cross-document sources and vector layers are reported, not
    // followed. Local paint clones become independent layers. No group cropping.
    struct OcaImport {
        QSize size;
        double fps = 0;
        int duration = 0;
        QColor background;
        QStringList warnings;
        std::vector<std::unique_ptr<Layer>> layers; // Bottom to top
    };
    QString readOca(
        const QString &manifest, OcaImport &result, const std::atomic_bool *cancel = nullptr);
    // Changes scene settings and adds layers in a single undo step. Existing
    // exposures are never shortened when retainLength is true.
    bool applyOca(Document &doc, OcaImport &&result, bool retainLength = true);
}
}
