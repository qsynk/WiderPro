#include "agent/replay/ReplayVideo.h"

#include "agent/replay/Steps.h"
#include "core/Scene.h"
#include "io/export/ExportWriters.h"
#include "io/export/QtVideo.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp::agent {
namespace {
    QString said(const char *text)
    {
        return QCoreApplication::translate("wp::Video", text);
    }

    // The pictures of the video. Asked for in order it goes through the
    // recording once.
    class Frames {
    public:
        Frames(const Store &store, const VideoOptions &options, const QVector<StepInfo> &steps,
            const Playtime &time, QSize size, int drawn)
            : m_store(store)
            , m_options(options)
            , m_steps(steps)
            , m_time(time)
            , m_size(size)
            , m_drawn(drawn)
            , m_replay([&store](const QByteArray &id) { return store.picture(id); })
        {
        }
        QImage operator()(int i)
        {
            const int count = int(m_steps.size());
            const int step = i + 1 >= m_drawn
                ? count
                : m_time.stepAt(double(m_time.length()) * i / std::max(1, m_drawn - 1));
            if (step == m_shown)
                return m_picture;
            if (step < m_at) { // Asked again from the start
                m_replay = Replay([this](const QByteArray &id) { return m_store.picture(id); });
                m_at = 0;
                m_pen = false;
            }
            bool changed = m_picture.isNull();
            int penStep = 0;
            for (int n = m_at + 1; n <= step; ++n) {
                const StepInfo &info = m_steps.at(n - 1);
                if (info.penSamples)
                    penStep = n;
                if (info.changes || info.checkpoint) {
                    // A step that cannot be read is left out.
                    changed = m_replay.applyChange(m_store.read(n)) || changed;
                }
            }
            m_at = m_shown = step;
            if (penStep && m_options.pen) {
                const auto points = Journal::decode(m_store.read(penStep).pen);
                if (!points.isEmpty()) {
                    m_penAt = points.last().stagePos;
                    m_pen = changed = true;
                }
            }
            if (!changed)
                return m_picture;
            QImage canvas(m_size, QImage::Format_ARGB32_Premultiplied);
            canvas.fill(QColor(0x20, 0x21, 0x24));
            const int at = m_steps.at(step - 1).frame;
            if (auto scene = m_replay.number() ? m_replay.scene(at) : nullptr) {
                const int frame = std::clamp(at, 0, std::max(0, scene->frameCount - 1));
                const double scale = std::min(double(m_size.width()) / scene->width,
                    double(m_size.height()) / scene->height);
                const QImage picture = Renderer::renderFrame(*scene, frame, scale);
                if (!picture.isNull()) {
                    QPainter p(&canvas);
                    p.setRenderHint(QPainter::Antialiasing);
                    const QPoint corner((m_size.width() - picture.width()) / 2,
                        (m_size.height() - picture.height()) / 2);
                    p.fillRect(QRect(corner, picture.size()), Qt::white);
                    p.drawImage(corner, picture);
                    if (m_pen && step < count) {
                        const QPointF pen = corner + scene->cameraToOutput(frame, scale).map(m_penAt);
                        const double r = std::max(6.0, m_size.height() / 140.0);
                        p.setPen(QPen(Qt::white, r / 2));
                        p.drawEllipse(pen, r, r);
                        p.setPen(QPen(Qt::black, r / 5));
                        p.drawEllipse(pen, r, r);
                    }
                }
            }
            m_picture = canvas;
            return m_picture;
        }

    private:
        const Store &m_store;
        const VideoOptions &m_options;
        const QVector<StepInfo> &m_steps;
        const Playtime &m_time;
        QSize m_size;
        int m_drawn;
        Replay m_replay;
        QImage m_picture;
        QPointF m_penAt;
        bool m_pen = false;
        int m_at = 0, m_shown = 0;
    };
}

VideoResult exportReplayVideo(const Store &store, const VideoOptions &options, const io::Progress &progress)
{
    VideoResult result;
    const auto fail = [&result](const QString &why) {
        result.error = why;
        return result;
    };
    const auto steps = store.index();
    if (steps.isEmpty())
        return fail(said("The recording cannot be opened or holds no steps."));
    if (!QFileInfo(QFileInfo(options.path).absolutePath()).isDir())
        return fail(said("There is no folder %1")
                .arg(QDir::toNativeSeparators(QFileInfo(options.path).absolutePath())));
    const Playtime time(steps, true);

    QSize size(1920, 1080);
    if (options.size == VideoOptions::Size::Vertical) {
        size = { 1080, 1920 };
    } else if (options.size == VideoOptions::Size::Project) {
        Replay first([&store](const QByteArray &id) { return store.picture(id); });
        if (!store.seek(first, 1))
            return fail(said("The first step of the recording cannot be read."));
        const auto scene = first.scene(0);
        if (!scene)
            return fail(said("The first step of the recording cannot be read."));
        size = { std::min(4096, scene->width), std::min(4096, scene->height) };
        // Video needs even sides.
        size = { size.width() + size.width() % 2, size.height() + size.height() % 2 };
    }
    const double seconds = options.seconds > 0 ? options.seconds : time.length() / 1000.0;
    const int drawn = int(std::clamp(std::round(seconds * options.fps), 2.0, 200000.0));
    const int total = drawn + int(std::round(options.hold * options.fps));
    result.frames = total;
    Frames frames(store, options, steps, time, size, drawn);
    const auto image = [&frames](int i) { return frames(i); };
    const auto sent = [&](int n) { return !progress || progress(double(n) / total); };
    bool stopped = false;
    const auto stop = [&] { return stopped; };
    const auto counted = [&](int n) {
        stopped = !sent(n);
        return !stopped;
    };
    const auto take = [&](const io::Encoding &e) {
        result.ok = e.ok;
        result.cancelled = e.cancelled || stopped;
        result.error = e.error;
        if (e.ok)
            result.written = options.path;
    };

    const QString ffmpeg = io::findFfmpeg();
    if (options.lossless) {
        if (ffmpeg.isEmpty())
            return fail(said("Lossless video needs FFmpeg, which was not found. Choose MP4."));
        io::FfmpegPipe pipe;
        pipe.setCancellation(stop);
        bool ok = pipe.start(ffmpeg,
            { "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgba", "-s",
                QStringLiteral("%1x%2").arg(size.width()).arg(size.height()), "-r",
                QString::number(options.fps), "-i", "pipe:0", "-c:v", "ffv1", options.path });
        for (int i = 0; ok && i < total; ++i) {
            ok = pipe.writeFrame(image(i)) && counted(i + 1);
        }
        ok = ok && pipe.finish();
        if (!ok) {
            pipe.abort();
            QFile::remove(options.path);
            result.cancelled = stopped;
            return stopped ? result : fail(said("FFmpeg failed: %1").arg(pipe.error()));
        }
        result.ok = true;
        result.written = options.path;
        return result;
    }
    if (!ffmpeg.isEmpty()) {
        take(io::encodeMp4(ffmpeg, options.path, size, options.fps, total, {}, image, counted, stop));
        if (result.ok || result.cancelled)
            return result;
    }
    take(io::encodeWithQt(options.path, size, options.fps, total, image, counted, stop));
    if (result.ok || result.cancelled)
        return result;
    const QString why = result.error;
    const auto pictures = io::writePictures(
        QFileInfo(options.path).absolutePath() + "/" + QFileInfo(options.path).completeBaseName() + " frames",
        total, image, counted, stop);
    take(pictures);
    if (pictures.ok) {
        result.pictures = true;
        result.written = pictures.encoder;
        result.error = io::picturesInstead(pictures.encoder, why);
    }
    return result;
}

} // namespace wp::agent
