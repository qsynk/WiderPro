#pragma once

#include "core/Scene.h"
#include "io/export/CelExport.h"

#include <QImage>
#include <QJsonObject>
#include <QProcess>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

namespace wp::io {

enum class ExportFormat {
    PngSequence,
    SinglePng,
    SingleJpeg,
    Gif,
    SpriteSheet,
    VideoMp4,
    VideoMov,
    VideoWebm,
    // Studio formats (appended: the numeric values are stored in preferences)
    PngSequence16, // 16-bit PNG sequence
    TiffSequence16, // 16-bit TIFF sequence (LZW optional)
    ExrSequence, // OpenEXR half-float RGBA sequence
    PsdSequence, // Layered PSD per frame
    TgaSequence, // 32-bit TGA with alpha, RLE optional
    CelSequence, // Numbered cels per layer (CelExport.h); `path` names the output folder
    Apng,
    AnimatedWebp,
    SingleWebp,
    SingleBmp,
};

bool exportFormatIsSingle(ExportFormat f);
QString exportFormatName(ExportFormat f);
QString exportFormatExtension(ExportFormat f); // Without dot
bool exportFormatIsVideo(ExportFormat f);
bool exportFormatSupportsAlpha(ExportFormat f);
// One file per frame (numbered "name_0001.ext").
bool exportFormatIsSequence(ExportFormat f);

struct SpriteSheetOptions {
    int columns = 0; // 0 = automatic (roughly square)
    int padding = 2; // Pixels between cells
    bool trim = false; // Crop transparent margins of every frame
};

struct SpriteSheet {
    QImage image;
    QJsonObject json;
    bool isValid() const { return !image.isNull(); }
};

enum class MarkPosition { TopLeft, TopRight, Center, BottomLeft, BottomRight };

struct Watermark {
    QString text; // Empty disables the overlay.
    MarkPosition position = MarkPosition::BottomRight;
    int opacity = 50; // Percent
    QColor color = Qt::darkGray;
};

struct ExportSettings {
    ExportFormat format = ExportFormat::PngSequence;
    int from = 0; // 0-based inclusive
    int to = 0;
    double scale = 1.0; // 1 = 100 %
    bool transparent = false;
    bool gifLoop = true; // Shared by GIF, APNG and animated WebP
    bool gifDither = true;
    SpriteSheetOptions sprite;
    bool tiffLzw = true; // TIFF 16-bit: LZW with predictor
    bool exrZip = true; // OpenEXR: ZIP compression (otherwise uncompressed)
    bool psd16 = true; // Layered PSD: 16 bits per channel (otherwise 8)
    bool tgaRle = false; // TGA: run-length encoding
    CelExportOptions cel; // CelSequence
    // Identifies the scene content for resumable background exports (the sidecar is only
    // reused when this and the settings match); empty = settings only.
    QString contentKey;
    QString path; // Output file (sequences: the base name's file, e.g. dir/name.png)
    Watermark watermark;
};

// Called after each frame; return false to cancel.
using ProgressFn = std::function<bool(int done, int total)>;

// Output size for a scene at `scale`; video formats are rounded up to even numbers.
QSize exportSize(const Scene &scene, double scale, bool evenDimensions);

// "dir/name.png" + 3 -> "dir/name_0004.png" (frame is 0-based, numbering is 1-based).
QString sequenceFileName(const QString &basePath, int frame, const QString &extension);
// Strips a trailing extension from a user-supplied path.
QString stripExtension(const QString &path);

// One sprite-sheet cell. `image` is already cropped to the trimmed area, which sits at
// `offset` inside a source frame of `sourceSize`. Keeping only the cropped pixels lets an
// exporter avoid holding every full-size rendered frame in memory.
struct SpriteFrame {
    QImage image;
    QPoint offset;
    QSize sourceSize;
    QString name;
};
// Crops `frame` to its opaque bounds (when `trim`) into a SpriteFrame.
SpriteFrame makeSpriteFrame(const QImage &frame, const QString &name, bool trim);
// Packs prepared cells; each cell's image is released as soon as it has been drawn.
SpriteSheet buildSpriteSheet(QVector<SpriteFrame> frames, double fps,
    const SpriteSheetOptions &options, const QString &imageFileName);

// Packs frames into one grid image and describes it in a generic JSON atlas
// (the "JSON hash" layout understood by most game engines and tools).
SpriteSheet buildSpriteSheet(const QVector<QImage> &frames, const QStringList &names, double fps,
    const SpriteSheetOptions &options, const QString &imageFileName);

// Final image of `frame` as 16-bit RGBA (QImage::Format_RGBA64, straight alpha), same size as
// Renderer::renderFrame. Falls back to an upconverted 8-bit render when the slate is burned in.
QImage renderFrame16(const Scene &scene, int frame, double scale = 1.0, bool transparent = false);

// ffmpeg lookup: Preferences "export/ffmpegPath", else PATH. Empty when missing.
QString findFfmpeg();
QStringList ffmpegArguments(ExportFormat format, const QSize &size, double fps, const QString &out);
QString ffmpegMissingMessage();
// What to say when frames were written because no video could be.
QString picturesInstead(const QString &folder, const QString &why);

// Runs ffmpeg and feeds it raw RGBA frames.
class FfmpegPipe {
public:
    FfmpegPipe();
    ~FfmpegPipe();
    bool start(const QString &ffmpeg, const QStringList &args);
    void setCancellation(const std::function<bool()> &stop) { m_stop = stop; }
    bool writeFrame(const QImage &frame);
    bool finish(); // Closes stdin and waits for ffmpeg
    void abort();
    QString error() const { return m_error; }

private:
    std::function<bool()> m_stop;
    std::unique_ptr<QProcess> m_proc;
    QString m_error;
};

// Rendered frame as exported: transparent when `s.transparent` and the format has alpha, padded
// to the (even, for video) export size.
QImage renderExportFrame(const Scene &scene, const ExportSettings &s, int frame);

// Writes frame `frame` of an image-sequence format (PNG, 16-bit PNG, TIFF, EXR, PSD, TGA) to
// `file` exactly. False with *error on failure.
bool writeSequenceFrame(const Scene &scene, const ExportSettings &s, int frame, const QString &file,
    QString *error);
// The sequence formats writeSequenceFrame() handles.
bool exportFormatIsFrameFile(ExportFormat f);

// Renders and writes everything described by `s`. Returns false on error
// (message in *error) or cancel (*cancelled set, error empty).
bool exportScene(const Scene &scene, const ExportSettings &s, const ProgressFn &progress,
    QString *error, bool *cancelled = nullptr);

} // namespace wp::io
