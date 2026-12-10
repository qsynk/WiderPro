#pragma once

// Maps Photoshop documents to and from WiderPro scenes.

#include "core/Layer.h"
#include "io/psd/PsdFile.h"

#include <QString>
#include <QStringList>

namespace wp {
class Document;
class Scene;
} // namespace wp

namespace wp::io {

enum class PsdImportMode {
    Layers, // Every PSD layer becomes a drawing layer; groups become Group layers
    AnimationCels, // Top-level groups A, B, C... are cels; their child layers are drawings 1, 2, 3...
    Flatten, // One layer with the flattened image
};

struct PsdImportOptions {
    PsdImportMode mode = PsdImportMode::Layers;
    bool resizeScene = true; // Make the scene as large as the PSD canvas (otherwise fit inside it)
    bool extendScene = true; // Animation cels: lengthen the scene to expose every drawing
    ArtLayer artLayer = ArtLayer::Colour; // Art layer that receives the bitmaps
};

struct PsdImportReport {
    int layers = 0; // Drawing layers created
    int groups = 0; // Group layers created
    int drawings = 0; // Drawings created
    QStringList warnings;
};

BlendMode blendModeFromPsdKey(const QByteArray &key);
QByteArray psdKeyFromBlendMode(BlendMode mode);

// Imports into the document as one undo step. `baseName` names the flattened layer.
bool importPsdDocument(Document *doc, const psd::PsdDocument &psd, const QString &baseName,
    const PsdImportOptions &options, PsdImportReport *report = nullptr, QString *error = nullptr);
bool importPsdFile(Document *doc, const QString &path, const PsdImportOptions &options,
    PsdImportReport *report = nullptr, QString *error = nullptr);

// One PSD layer per drawing layer (group folders are kept), rendered through the camera.
psd::PsdDocument buildLayeredFrame(const Scene &scene, int frame, int depth, double scale = 1.0);
bool exportLayeredPsd(const Scene &scene, int frame, int depth, bool large, double scale,
    const QString &path, QString *error = nullptr);

} // namespace wp::io
