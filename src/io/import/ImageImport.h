#pragma once

#include "core/Types.h"

#include <QImage>
#include <QString>
#include <QStringList>

namespace wp {
class Document;
class Layer;
} // namespace wp

namespace wp::io {

struct ImageImportOptions {
    bool fitToCamera = true;
    ArtLayer artLayer = ArtLayer::Colour;
};

// Image formats QImageReader knows, plus SVG: "*.png *.jpg ...".
QStringList supportedImageSuffixes();
QString imageFileFilter();
bool isSupportedImageFile(const QString &path);

// Natural ("img2" before "img10"), case-insensitive ordering.
QStringList naturalSorted(const QStringList &paths);

// Loads a raster image or renders an SVG to fit `svgBounds`. Null on failure.
QImage loadImageFile(const QString &path, const QSize &svgBounds, QString *error = nullptr);

// New drawing layer named after the file, with the image as Bitmap art on
// `options.artLayer`, centred on the camera and exposed for the whole scene.
// One undo step. Returns the new layer or nullptr.
Layer *importImageAsLayer(
    Document *doc, const QString &path, const ImageImportOptions &options, QString *error = nullptr);

// One drawing per file, exposed one per frame from frame 0. With
// `extendScene` the scene grows to fit; otherwise extra files are skipped.
// One undo step.
Layer *importImageSequence(Document *doc, const QStringList &sortedFiles,
    const ImageImportOptions &options, bool extendScene, QString *error = nullptr);

} // namespace wp::io
