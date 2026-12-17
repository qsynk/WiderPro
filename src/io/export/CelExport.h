#pragma once

// Export of the cels (drawings) of each layer as numbered files: A0001.png, A0002.png...
// one file per distinct drawing (or per exposure hold), PNG / TGA / TIFF, with alpha,
// cropped to the camera or to the drawing's own bounds, optionally in a PaintMan-style
// layout (folder per layer, numbered files) with a CSV and an XDTS of the timing.

#include "core/Scene.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace wp::io {

enum class CelFileFormat { Png, Tga, Tiff };
enum class CelNaming {
    ByDrawing, // One file per distinct drawing of a layer, named by its drawing number
    ByExposure, // One file per exposure hold, named by the frame it starts on
};
enum class CelCrop {
    Camera, // The camera frame, as rendered
    DrawingBounds, // The drawing's own bounds (in stage space, at its first exposed frame)
};
enum class CelLayout {
    Flat, // dir/A0001.png
    FolderPerLayer, // dir/A/A0001.png
    PaintMan, // dir/A/0001.tga + dir/A/A.csv per layer, dir/timing.csv and dir/<name>.xdts
};

struct CelExportOptions {
    CelFileFormat format = CelFileFormat::Png;
    CelNaming naming = CelNaming::ByDrawing;
    CelCrop crop = CelCrop::Camera;
    CelLayout layout = CelLayout::FolderPerLayer;
    bool alpha = true; // Transparent background (otherwise the scene background colour)
    bool tgaRle = false;
    bool writeCsv = true; // timing.csv at the top
    bool writeXdts = false;
    int from = 0; // Frame range, 0-based inclusive
    int to = -1; // -1 = to the last frame
    double scale = 1.0;
    int digits = 4; // Zero padding of the numbers
    QVector<Uid> layers; // Empty: every visible drawing layer that is not a draft
};

struct CelPlan {
    Uid layer = 0;
    QString layerName;
    QString drawing; // Drawing name in the scene
    int firstFrame = 0; // 0-based frame the cel is rendered at
    int length = 1; // Frames of the hold that starts at firstFrame
    QString relPath; // Relative to the output folder, '/' separators
};

QString celFormatExtension(CelFileFormat f);
// "A" + "1" -> "A0001"; "A" + "12b" -> "A0012b"; a name without a leading number -> "A_name".
QString celBaseName(const QString &layerName, const QString &drawing, int digits);
// What would be written, without rendering anything.
QVector<CelPlan> planCels(const Scene &scene, const CelExportOptions &options);

using CelProgressFn = std::function<bool(int done, int total)>;

struct CelExportResult {
    QVector<CelPlan> cels;
    QStringList files; // Everything written, relative to the folder
};

// Writes into `dir` (created). Returns false on error (*error) or cancel (*cancelled).
bool exportCels(const Scene &scene, const CelExportOptions &options, const QString &dir,
    const CelProgressFn &progress, CelExportResult *result, QString *error,
    bool *cancelled = nullptr);

} // namespace wp::io
