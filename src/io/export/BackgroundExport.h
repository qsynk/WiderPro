#pragma once

// Exports that run on a worker thread, in chunks of frames, from a snapshot of the scene (the
// editor stays usable and the live document is never read by the worker).
//
// Crash and cancel safety: every file is written to "<name>.part" and renamed when complete,
// so only complete files ever exist under their final names. A small sidecar file next to the
// output ("<name>.wpexport") records the frames that are finished; a re-run with the same
// settings skips them (resume). Video is made in two phases so that it can resume too: the
// frames are first rendered (lossless PNG) into "<out>.wpframes/", then encoded by ffmpeg into
// "<out>.part.<ext>", which is renamed at the end. Sidecar and frame cache are removed after
// a successful export and kept after a cancel or an error.

#include "io/export/ExportWriters.h"

#include <QObject>

#include <atomic>
#include <functional>
#include <memory>

class QThread;

namespace wp::io {

struct ExportOutcome {
    bool ok = false;
    bool cancelled = false;
    QString error;
    int framesRendered = 0; // Frames rendered by this run
    int framesSkipped = 0; // Frames reused from an earlier, interrupted run
};

struct ResumeStatus {
    bool available = false; // A sidecar for these exact settings exists
    int done = 0;
    int total = 0;
};

QString exportSidecarPath(const ExportSettings &s);
QString exportFrameCachePath(const ExportSettings &s); // Video only
// Identifies the output a run would produce (settings, scene size/rate, contentKey).
QString exportFingerprint(const Scene &scene, const ExportSettings &s);
ResumeStatus exportResumeStatus(const Scene &scene, const ExportSettings &s);
void clearExportResumeData(const ExportSettings &s);

// Frames the output will consist of ([from, to] clamped to the scene; one for single images).
int exportFrameTotal(const Scene &scene, const ExportSettings &s);

// Runs the whole export on the calling thread. `chunkSize` frames are rendered between
// sidecar updates. `progress(done, total)` is called after every frame; set `cancel` (from
// the callback or another thread) to stop after the current frame.
ExportOutcome runChunkedExport(const Scene &scene, const ExportSettings &s, int chunkSize,
    const std::atomic<bool> &cancel, const std::function<void(int, int)> &progress,
    bool resume = true);

class ExportJob : public QObject {
    Q_OBJECT
public:
    // Takes the snapshot immediately, on the calling (UI) thread.
    ExportJob(const Scene &live, const ExportSettings &settings, bool resume = true,
        QObject *parent = nullptr);
    ~ExportJob() override;

    void start();
    void cancel() { m_cancel = true; }
    bool isRunning() const;
    void wait();
    const ExportOutcome &outcome() const { return m_outcome; }
    const ExportSettings &settings() const { return m_settings; }
    void setChunkSize(int frames) { m_chunk = frames > 0 ? frames : 1; }

signals:
    void progress(int done, int total);
    void finished(bool ok, bool cancelled, const QString &error);

private:
    std::shared_ptr<Scene> m_scene;
    ExportSettings m_settings;
    bool m_resume = true;
    int m_chunk = 8;
    std::atomic<bool> m_cancel { false };
    ExportOutcome m_outcome;
    QThread *m_thread = nullptr;
};

} // namespace wp::io
