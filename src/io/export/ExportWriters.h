#pragma once

#include "core/Scene.h"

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
};

QString exportFormatName(ExportFormat f);
QString exportFormatExtension(ExportFormat f); // Without dot
bool exportFormatIsVideo(ExportFormat f);
bool exportFormatSupportsAlpha(ExportFormat f);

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

struct ExportSettings {
    ExportFormat format = ExportFormat::PngSequence;
    int from = 0; // 0-based inclusive
    int to = 0;
    double scale = 1.0; // 1 = 100 %
    bool transparent = false;
    bool gifLoop = true;
    bool gifDither = true;
    SpriteSheetOptions sprite;
    QString path; // Output file (sequences: the base name's file, e.g. dir/name.png)
};

// Called after each frame; return false to cancel.
using ProgressFn = std::function<bool(int done, int total)>;

// Output size for a scene at `scale`; video formats are rounded up to even numbers.
QSize exportSize(const Scene &scene, double scale, bool evenDimensions);

// "dir/name.png" + 3 -> "dir/name_0004.png" (frame is 0-based, numbering is 1-based).
QString sequenceFileName(const QString &basePath, int frame, const QString &extension);
// Strips a trailing extension from a user-supplied path.
QString stripExtension(const QString &path);

// Packs frames into one grid image and describes it in a generic JSON atlas
// (the "JSON hash" layout understood by most game engines and tools).
SpriteSheet buildSpriteSheet(const QVector<QImage> &frames, const QStringList &names, double fps,
    const SpriteSheetOptions &options, const QString &imageFileName);

// ffmpeg lookup: Preferences "export/ffmpegPath", else PATH. Empty when missing.
QString findFfmpeg();
QStringList ffmpegArguments(ExportFormat format, const QSize &size, double fps, const QString &out);
QString ffmpegMissingMessage();

// Runs ffmpeg and feeds it raw RGBA frames.
class FfmpegPipe {
public:
    FfmpegPipe();
    ~FfmpegPipe();
    bool start(const QString &ffmpeg, const QStringList &args);
    bool writeFrame(const QImage &frame);
    bool finish(); // Closes stdin and waits for ffmpeg
    void abort();
    QString error() const { return m_error; }

private:
    std::unique_ptr<QProcess> m_proc;
    QString m_error;
};

// Renders and writes everything described by `s`. Returns false on error
// (message in *error) or cancel (*cancelled set, error empty).
bool exportScene(const Scene &scene, const ExportSettings &s, const ProgressFn &progress,
    QString *error, bool *cancelled = nullptr);

} // namespace wp::io
