#pragma once

// Video import ("Create new from movie"): decodes a video with the external ffmpeg (same
// discovery as export) as raw RGBA over a pipe, scaled to the camera and converted to the
// scene frame rate by nearest frame, and places it on a new bitmap layer. The layer is a
// reference + draft layer by default so it works as a rotoscope guide and stays out of
// exports and fills.

#include "core/Types.h"

#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>

namespace wp {
class Document;
class Layer;
} // namespace wp

namespace wp::io {

struct VideoInfo {
    bool ok = false;
    QSize size;
    double fps = 0;
    double duration = 0; // Seconds; 0 when the container does not say
    int frameCount = 0; // round(duration * fps), 0 when unknown
    QString error;
};

// Reads size, frame rate and duration from `ffmpeg -i` (no ffprobe needed).
VideoInfo probeVideo(const QString &path, const QString &ffmpeg = {});
// Parses the text ffmpeg prints for `-i` (exposed for tests).
VideoInfo parseFfmpegInfo(const QString &text);

struct VideoImportOptions {
    QString ffmpeg; // Empty: findFfmpeg()
    double sceneFps = 24.0; // Frames are taken at this rate, nearest source frame
    QSize target; // Frames are scaled to fit inside (the camera size); empty = source size
    double startSeconds = 0; // Range in the source video
    double endSeconds = 0; // <= 0: to the end
    int step = 1; // Every Nth frame (at the scene rate), each held for N frames
    int placeAtFrame = 0; // First scene frame
    bool extendScene = false; // Grow the scene to fit the video instead of cropping it
    bool markReference = true;
    bool markDraft = true;
    ArtLayer artLayer = ArtLayer::Colour;
    // "New scene from movie": the size, frame rate and length come from the video.
    bool newScene = false;
    // Scene frames available from `placeAtFrame` when the scene may not grow (0 = unlimited).
    int sceneFrameLimit = 0;
    int maxFrames = 100000; // Hard cap on decoded frames
    qint64 maxBytes = qint64(3) << 30; // Cap on the decoded pixel memory
};

struct VideoDecoded {
    VideoInfo info;
    QVector<QImage> frames; // ARGB32 premultiplied, all the same size
    double fps = 24.0; // The rate the frames were taken at
    int step = 1;
    bool cancelled = false;
    QString error;
    bool ok() const { return error.isEmpty() && !cancelled && !frames.isEmpty(); }
};

// Decodes on the calling thread (the worker); `progress(framesSoFar)` returns false to
// cancel. Never touches a Document.
VideoDecoded decodeVideo(const QString &path, const VideoImportOptions &options,
    const std::function<bool(int)> &progress = {});

// Adds the decoded frames as a new layer (one undo step). With `options.newScene` the scene
// is first replaced by one sized from the video (clears the undo history, like New).
// Returns the layer or nullptr.
Layer *applyVideoImport(Document *doc, const QString &path, const VideoDecoded &decoded,
    const VideoImportOptions &options, QString *error = nullptr);

// Blocking convenience: probe, decode, apply.
Layer *importVideoAsLayer(Document *doc, const QString &path, VideoImportOptions options,
    const std::function<bool(int)> &progress = {}, QString *error = nullptr);

// Decodes on a worker thread. The result is applied by the caller on the UI thread, after
// checking that the document did not change meanwhile (see `serial`).
class VideoImportJob : public QObject {
    Q_OBJECT
public:
    VideoImportJob(const QString &path, const VideoImportOptions &options, quint64 docSerial,
        QObject *parent = nullptr);
    ~VideoImportJob() override;
    void start();
    void cancel() { m_cancel = true; }
    bool isRunning() const;
    void wait();
    const VideoDecoded &result() const { return m_result; }
    // Document::editSerial() when the job was created.
    quint64 serial() const { return m_serial; }
    const QString &path() const { return m_path; }
    const VideoImportOptions &options() const { return m_options; }

signals:
    void progress(int frames);
    void finished();

private:
    QString m_path;
    VideoImportOptions m_options;
    quint64 m_serial = 0;
    std::atomic<bool> m_cancel { false };
    VideoDecoded m_result;
    class QThread *m_thread = nullptr;
};

} // namespace wp::io
