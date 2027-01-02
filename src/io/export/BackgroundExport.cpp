#include "io/export/NodePasses.h"
#include "io/export/MovieSound.h"
#include "io/export/QtVideo.h"
#include "VideoEncoding.h"
#include "io/export/BackgroundExport.h"

#include "io/export/AtomicFile.h"
#include "tools/inkpaint/FillOps.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QSaveFile>
#include <QThread>

#include <algorithm>
#include <set>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::BackgroundExport", s);
}

// Formats whose frames are independent files that can be skipped on resume.
bool isFrameFileFormat(ExportFormat f)
{
    return exportFormatIsFrameFile(f);
}

QString frameCacheFile(const QString &cacheDir, int frame)
{
    return QDir(cacheDir).filePath(QStringLiteral("f%1.png").arg(frame, 6, 10, QLatin1Char('0')));
}

QJsonArray toRanges(const std::set<int> &done)
{
    QJsonArray out;
    int start = -1, prev = -2;
    for (int f : done) {
        if (f == prev + 1) {
            prev = f;
            continue;
        }
        if (start >= 0)
            out.append(QJsonArray { start, prev });
        start = prev = f;
    }
    if (start >= 0)
        out.append(QJsonArray { start, prev });
    return out;
}

std::set<int> readSidecar(const QString &path, const QString &fingerprint)
{
    std::set<int> done;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return done;
    const QJsonObject o = QJsonDocument::fromJson(f.read(4 << 20)).object();
    if (o.value(QStringLiteral("fingerprint")).toString() != fingerprint)
        return done;
    const QJsonArray ranges = o.value(QStringLiteral("done")).toArray();
    qint64 count = 0;
    for (const QJsonValue &v : ranges) {
        const QJsonArray r = v.toArray();
        if (r.size() != 2)
            continue;
        const int a = r[0].toInt(-1), b = r[1].toInt(-2);
        if (a < 0 || b < a || b - a > 1000000)
            continue;
        for (int i = a; i <= b && count < 1000000; ++i, ++count)
            done.insert(i);
    }
    return done;
}

bool writeSidecar(const QString &path, const QString &fingerprint, int from, int to,
    const std::set<int> &done)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QJsonObject o {
        { "version", 1 },
        { "app", "WiderPro" },
        { "fingerprint", fingerprint },
        { "from", from },
        { "to", to },
        { "done", toRanges(done) },
    };
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    return f.commit();
}

// Leftovers of an interrupted run: only files that carry this output's name.
void removeStaleParts(const QString &dir, const QString &namePrefix)
{
    const QDir d(dir);
    const QStringList filters { namePrefix + QStringLiteral("*.part"),
        namePrefix + QStringLiteral("*.part.*") };
    for (const QString &n : d.entryList(filters, QDir::Files))
        QFile::remove(d.filePath(n));
}

bool savePng(const QImage &img, const QString &path)
{
    return writeFileAtomic(path, [&](const QString &tmp) {
        QImageWriter w(tmp, "PNG");
        w.setQuality(90); // Light compression: this is a scratch cache
        return w.write(img);
    });
}

} // namespace

QString exportSidecarPath(const ExportSettings &s)
{
    if (exportFormatIsSequence(s.format))
        return stripExtension(s.path) + QStringLiteral(".wpexport");
    return s.path + QStringLiteral(".wpexport");
}

QString exportFrameCachePath(const ExportSettings &s)
{
    return s.path + QStringLiteral(".wpframes");
}

int exportFrameTotal(const Scene &scene, const ExportSettings &s)
{
    const int maxFrame = std::max(0, scene.frameCount - 1);
    const int first = std::clamp(s.from, 0, maxFrame);
    if (exportFormatIsSingle(s.format))
        return 1;
    return std::clamp(s.to, first, maxFrame) - first + 1;
}

QString exportFingerprint(const Scene &scene, const ExportSettings &s)
{
    const int maxFrame = std::max(0, scene.frameCount - 1);
    const int first = std::clamp(s.from, 0, maxFrame);
    const int last = exportFormatIsSingle(s.format) ? first : std::clamp(s.to, first, maxFrame);
    QStringList parts {
        QString::number(int(s.format)),
        QString::number(s.scale, 'f', 6),
        QString::number(s.transparent),
        QString::number(s.tiffLzw),
        QString::number(s.exrZip),
        QString::number(s.psd16),
        QString::number(s.tgaRle),
        QString::number(scene.width),
        QString::number(scene.height),
        QString::number(scene.fps, 'f', 4),
        QString::number(first),
        QString::number(last),
        QDir::cleanPath(QFileInfo(s.path).absoluteFilePath()),
        s.contentKey,
    };
    if (!s.watermark.text.trimmed().isEmpty() && s.watermark.opacity > 0) {
        parts << QString::number(int(s.watermark.position)) << QString::number(s.watermark.opacity)
              << s.watermark.color.name() << s.watermark.text;
    }
    return QString::fromLatin1(
        QCryptographicHash::hash(parts.join(QLatin1Char('|')).toUtf8(), QCryptographicHash::Sha1)
            .toHex());
}

ResumeStatus exportResumeStatus(const Scene &scene, const ExportSettings &s)
{
    ResumeStatus r;
    if (s.path.isEmpty() || !(isFrameFileFormat(s.format) || exportFormatIsVideo(s.format)))
        return r;
    const std::set<int> done = readSidecar(exportSidecarPath(s), exportFingerprint(scene, s));
    r.available = !done.empty();
    r.done = int(done.size());
    r.total = exportFrameTotal(scene, s);
    return r;
}

void clearExportResumeData(const ExportSettings &s)
{
    QFile::remove(exportSidecarPath(s));
    if (exportFormatIsVideo(s.format))
        QDir(exportFrameCachePath(s)).removeRecursively();
}

ExportOutcome runChunkedExport(const Scene &scene, const ExportSettings &s, int chunkSize,
    const std::atomic<bool> &cancel, const std::function<void(int, int)> &progress, bool resume)
{
    ExportOutcome out;
    auto fail = [&](const QString &msg) {
        out.ok = false;
        out.error = msg;
        return out;
    };
    chunkSize = std::max(1, chunkSize);

    const bool video = exportFormatIsVideo(s.format);
    const bool frameFiles = isFrameFileFormat(s.format);
    if (s.path.isEmpty())
        return fail(tr("Choose an output file first."));
    if (!QDir().mkpath(QFileInfo(s.path).absolutePath()))
        return fail(tr("Could not create the output folder."));

    // Formats that are one piece (GIF, sprite sheet, single image, cels): a background run
    // without resume.
    if (!video && !frameFiles) {
        bool cancelled = false;
        QString error;
        int lastDone = 0;
        const bool ok = exportScene(
            scene, s,
            [&](int done, int total) {
                lastDone = done;
                if (progress)
                    progress(done, total);
                return !cancel.load();
            },
            &error, &cancelled);
        out.ok = ok;
        out.cancelled = cancelled;
        out.error = error;
        out.framesRendered = lastDone;
        return out;
    }

    const int maxFrame = std::max(0, scene.frameCount - 1);
    const int first = std::clamp(s.from, 0, maxFrame);
    const int last = std::clamp(s.to, first, maxFrame);
    const int total = last - first + 1;
    const QString ext = exportFormatExtension(s.format);
    const QString sidecar = exportSidecarPath(s);
    const QString fingerprint = exportFingerprint(scene, s);
    const QString cacheDir = exportFrameCachePath(s);

    QString ffmpeg;
    if (video) {
        ffmpeg = findFfmpeg();
        // MP4 does not need FFmpeg: Qt writes it, or pictures are left.
        if (ffmpeg.isEmpty() && s.format != ExportFormat::VideoMp4)
            return fail(ffmpegMissingMessage());
    }

    std::set<int> done;
    if (resume)
        done = readSidecar(sidecar, fingerprint);
    else
        clearExportResumeData(s);
    removeStaleParts(QFileInfo(s.path).absolutePath(),
        QFileInfo(stripExtension(s.path)).fileName());
    if (video) {
        if (!QDir().mkpath(cacheDir))
            return fail(tr("Could not create the frame cache folder."));
        removeStaleParts(cacheDir, QStringLiteral("f"));
    }
    // A finished frame must still have its file.
    for (auto it = done.begin(); it != done.end();) {
        const QString file = video ? frameCacheFile(cacheDir, *it)
                                   : sequenceFileName(s.path, *it, ext);
        if (*it < first || *it > last || !QFileInfo::exists(file))
            it = done.erase(it);
        else
            ++it;
    }
    out.framesSkipped = int(done.size());

    const int passes = video ? 2 : 1;
    auto report = [&](int doneFrames, int pass) {
        if (progress)
            progress(doneFrames + pass * total, total * passes);
    };
    report(int(done.size()), 0);

    int sinceFlush = 0;
    auto flush = [&]() {
        writeSidecar(sidecar, fingerprint, first, last, done);
        sinceFlush = 0;
    };
    flush();

    // Phase 1: render the missing frames, chunk by chunk.
    for (int f = first; f <= last; ++f) {
        if (done.count(f))
            continue;
        if (cancel.load()) {
            flush();
            out.cancelled = true;
            return out;
        }
        QString err;
        bool ok;
        if (video) {
            ok = savePng(renderExportFrame(scene, s, f), frameCacheFile(cacheDir, f));
            if (!ok)
                err = tr("Could not write a frame of the video cache.");
        } else {
            const QString file = sequenceFileName(s.path, f, ext);
            ok = writeFileAtomic(file,
                [&](const QString &tmp) { return writeSequenceFrame(scene, s, f, tmp, &err); })
                && writeNodePasses(scene, s, f, file, &err);
            if (!ok && err.isEmpty())
                err = tr("Could not write %1").arg(QDir::toNativeSeparators(file));
        }
        if (!ok) {
            flush();
            return fail(err);
        }
        done.insert(f);
        ++out.framesRendered;
        if (++sinceFlush >= chunkSize)
            flush();
        report(int(done.size()), 0);
    }
    flush();

    if (!video) {
        QFile::remove(sidecar);
        out.ok = true;
        return out;
    }

    // Phase 2: encode the cached frames.
    const QSize size = exportSize(scene, s.scale, true);
    if (s.format == ExportFormat::VideoMp4 && ffmpeg.isEmpty()) {
        const auto frame = [&](int i) { return QImageReader(frameCacheFile(cacheDir, first + i)).read(); };
        const auto sent = [&](int n) {
            report(n, 1);
            return !cancel.load();
        };
        const auto stop = [&] { return cancel.load(); };
        const auto result = encodeWithQt(s.path, size, scene.fps, last - first + 1, frame, sent, stop, scene.sound, first);
        if (result.cancelled) {
            out.cancelled = true;
            return out;
        }
        if (!result.ok) {
            const auto pictures
                = writePictures(stripExtension(s.path) + " frames", last - first + 1, frame, sent, stop);
            out.cancelled = pictures.cancelled;
            if (pictures.cancelled)
                return out;
            return fail(pictures.ok ? picturesInstead(pictures.encoder, result.error) : pictures.error);
        }
        QFile::remove(sidecar);
        QDir(cacheDir).removeRecursively();
        out.ok = true;
        return out;
    }
    MovieSound mix;
    const auto soundError = mix.prepare(scene, first, last, [&] { return cancel.load(); });
    if (cancel.load()) {
        out.cancelled = true;
        return out;
    }
    if (!soundError.isEmpty())
        return fail(soundError);
    if (s.format == ExportFormat::VideoMp4) {
        const auto result = encodeMp4(ffmpeg, s.path, size, scene.fps, last - first + 1,
            VideoChoice::load(),
            [&](int i) { return QImageReader(frameCacheFile(cacheDir, first + i)).read(); },
            [&](int n) { report(n, 1); return !cancel.load(); },
            [&] { return cancel.load(); }, mix.path());
        if (result.cancelled) {
            out.cancelled = true;
            return out;
        }
        if (!result.ok)
            return fail(result.error);
        QFile::remove(sidecar);
        QDir(cacheDir).removeRecursively();
        out.ok = true;
        return out;
    }
    const QFileInfo outInfo(s.path);
    const QString tmpOut = outInfo.absolutePath() + QLatin1Char('/') + outInfo.completeBaseName()
        + QStringLiteral(".part.") + ext;
    QFile::remove(tmpOut);
    FfmpegPipe pipe;
    if (!pipe.start(ffmpeg, MovieSound::attach(ffmpegArguments(s.format, size, scene.fps, tmpOut),
            mix.path(), s.format == ExportFormat::VideoMov ? "pcm_s16le" : "libopus")))
        return fail(pipe.error());
    for (int f = first; f <= last; ++f) {
        if (cancel.load()) {
            pipe.abort();
            QFile::remove(tmpOut);
            out.cancelled = true;
            return out;
        }
        QImageReader rd(frameCacheFile(cacheDir, f));
        const QImage img = rd.read();
        if (img.isNull() || !pipe.writeFrame(img)) {
            const QString msg = img.isNull() ? tr("A cached frame could not be read.") : pipe.error();
            pipe.abort();
            QFile::remove(tmpOut);
            return fail(msg);
        }
        report(f - first + 1, 1);
    }
    if (!pipe.finish()) {
        const QString msg = pipe.error();
        QFile::remove(tmpOut);
        return fail(msg);
    }
    QFile::remove(s.path);
    if (!QFile::rename(tmpOut, s.path)) {
        QFile::remove(tmpOut);
        return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(s.path)));
    }
    QFile::remove(sidecar);
    QDir(cacheDir).removeRecursively();
    out.ok = true;
    return out;
}

ExportJob::ExportJob(const Scene &live, const ExportSettings &settings, bool resume, QObject *parent)
    : QObject(parent)
    , m_scene(fillops::snapshotScene(live))
    , m_settings(settings)
    , m_resume(resume)
{
}

ExportJob::~ExportJob()
{
    m_cancel = true;
    wait();
}

bool ExportJob::isRunning() const
{
    return m_thread && m_thread->isRunning();
}

void ExportJob::wait()
{
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

void ExportJob::start()
{
    if (m_thread)
        return;
    m_thread = QThread::create([this]() {
        m_outcome = runChunkedExport(*m_scene, m_settings, m_chunk, m_cancel,
            [this](int done, int total) {
                QMetaObject::invokeMethod(
                    this, [this, done, total]() { emit progress(done, total); },
                    Qt::QueuedConnection);
            },
            m_resume);
    });
    // Delivered after the thread function returned: the outcome is final.
    connect(m_thread, &QThread::finished, this, [this]() {
        emit finished(m_outcome.ok, m_outcome.cancelled, m_outcome.error);
    });
    m_thread->start();
}

} // namespace wp::io
