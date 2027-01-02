#include "io/import/VideoImport.h"

#include "core/Document.h"
#include "io/export/ExportWriters.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::VideoImport", s);
}

constexpr int kMaxSide = 8192;

QString resolveFfmpeg(const QString &configured)
{
    return configured.isEmpty() ? findFfmpeg() : configured;
}

} // namespace

VideoInfo parseFfmpegInfo(const QString &text)
{
    VideoInfo info;
    static const QRegularExpression durRe(
        QStringLiteral("Duration:\\s*(\\d+):(\\d+):(\\d+(?:\\.\\d+)?)"));
    static const QRegularExpression sizeRe(QStringLiteral(",\\s*(\\d{2,5})x(\\d{2,5})[\\s,\\[]"));
    static const QRegularExpression fpsRe(QStringLiteral(",\\s*(\\d+(?:\\.\\d+)?)\\s*fps"));
    static const QRegularExpression tbrRe(QStringLiteral(",\\s*(\\d+(?:\\.\\d+)?)k?\\s*tbr"));

    if (const auto m = durRe.match(text); m.hasMatch())
        info.duration = m.captured(1).toInt() * 3600.0 + m.captured(2).toInt() * 60.0
            + m.captured(3).toDouble();
    // The first video stream line.
    QString line;
    for (const QString &l : text.split(QLatin1Char('\n'))) {
        if (l.contains(QStringLiteral("Video:"))) {
            line = l;
            break;
        }
    }
    if (line.isEmpty()) {
        info.error = tr("No video stream was found in the file.");
        return info;
    }
    if (const auto m = sizeRe.match(line); m.hasMatch()) {
        info.size = QSize(m.captured(1).toInt(), m.captured(2).toInt());
    }
    // ffmpeg autorotates on decode, so a 90/270 degree display matrix swaps the decoded size.
    {
        static const QRegularExpression rotRe(
            QStringLiteral("rotation of\\s*(-?\\d+(?:\\.\\d+)?)"));
        const int vi = text.indexOf(line);
        const auto m = rotRe.match(text, vi < 0 ? 0 : vi);
        if (m.hasMatch() && !info.size.isEmpty()) {
            const long deg = std::lround(m.captured(1).toDouble());
            if (((deg % 180) + 180) % 180 == 90)
                info.size = QSize(info.size.height(), info.size.width());
        }
    }
    if (const auto m = fpsRe.match(line); m.hasMatch()) {
        info.fps = m.captured(1).toDouble();
    } else if (const auto t = tbrRe.match(line); t.hasMatch()) {
        info.fps = t.captured(1).toDouble();
        if (line.contains(QStringLiteral("k tbr")))
            info.fps *= 1000.0;
    }
    if (info.size.isEmpty() || info.size.width() > 65535 || info.size.height() > 65535
        || info.fps <= 0.0 || info.fps > 1000.0) {
        info.error = tr("The video's size or frame rate could not be read.");
        return info;
    }
    if (info.duration > 0)
        info.frameCount = int(std::min<double>(1e7, std::lround(info.duration * info.fps)));
    info.ok = true;
    return info;
}

VideoInfo probeVideo(const QString &path, const QString &ffmpegPath)
{
    VideoInfo bad;
    const QString ffmpeg = resolveFfmpeg(ffmpegPath);
    if (ffmpeg.isEmpty()) {
        bad.error = ffmpegMissingMessage();
        return bad;
    }
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(ffmpeg, { QStringLiteral("-hide_banner"), QStringLiteral("-i"),
                        QFileInfo(path).absoluteFilePath() });
    if (!p.waitForStarted(10000)) {
        bad.error = tr("Could not start FFmpeg (%1).").arg(ffmpeg);
        return bad;
    }
    if (!p.waitForFinished(30000)) {
        p.kill();
        p.waitForFinished(2000);
        bad.error = tr("FFmpeg did not answer in time.");
        return bad;
    }
    // ffmpeg exits with an error here (no output file); the stream info is still printed.
    VideoInfo info = parseFfmpegInfo(QString::fromLocal8Bit(p.readAll()));
    if (!info.ok && info.error.isEmpty())
        info.error = tr("The file could not be read as a video.");
    return info;
}

VideoDecoded decodeVideo(
    const QString &path, const VideoImportOptions &o, const std::function<bool(int)> &progress)
{
    VideoDecoded out;
    const QString ffmpeg = resolveFfmpeg(o.ffmpeg);
    if (ffmpeg.isEmpty()) {
        out.error = ffmpegMissingMessage();
        return out;
    }
    out.info = probeVideo(path, ffmpeg);
    if (!out.info.ok) {
        out.error = out.info.error;
        return out;
    }
    const VideoInfo &info = out.info;
    double fps = o.sceneFps;
    QSize target = o.target;
    if (o.newScene) {
        fps = std::round(info.fps * 1000.0) / 1000.0;
        if (std::abs(fps - std::round(fps)) < 0.01)
            fps = std::round(fps);
        target = info.size;
    }
    if (fps <= 0.0 || fps > 1000.0)
        fps = 24.0;
    const int step = std::max(1, o.step);
    out.fps = fps;
    out.step = step;

    // Size: fit inside the target, keeping the aspect ratio.
    QSize size = info.size;
    if (!target.isEmpty()) {
        const double k = std::min(double(target.width()) / info.size.width(),
            double(target.height()) / info.size.height());
        size = QSize(std::max(1, int(std::lround(info.size.width() * k))),
            std::max(1, int(std::lround(info.size.height() * k))));
    }
    size.setWidth(std::clamp(size.width(), 1, kMaxSide));
    size.setHeight(std::clamp(size.height(), 1, kMaxSide));
    const qint64 frameBytes = qint64(size.width()) * size.height() * 4;

    // How many frames to keep.
    qint64 limit = std::max(1, o.maxFrames);
    limit = std::min(limit, std::max<qint64>(1, o.maxBytes / frameBytes));
    if (!o.newScene && !o.extendScene && o.sceneFrameLimit > 0)
        limit = std::min<qint64>(limit, (o.sceneFrameLimit + step - 1) / step);

    // Estimated total, for the overflow check below.
    double span = info.duration > 0 ? info.duration - std::max(0.0, o.startSeconds) : 0;
    if (o.endSeconds > o.startSeconds && info.duration > 0)
        span = std::min(span, o.endSeconds - std::max(0.0, o.startSeconds));
    else if (o.endSeconds > o.startSeconds)
        span = o.endSeconds - std::max(0.0, o.startSeconds);
    const qint64 estimate = span > 0 ? qint64(std::ceil(span * fps / step)) : 0;
    if (estimate > limit && (o.newScene || o.extendScene)) {
        out.error = tr("The video range is too long to import (%1 frames; the limit is %2). "
                       "Choose a shorter range or every Nth frame.")
                        .arg(estimate)
                        .arg(limit);
        return out;
    }

    QStringList args { QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"),
        QStringLiteral("error"), QStringLiteral("-nostdin") };
    if (o.startSeconds > 0)
        args << QStringLiteral("-ss") << QString::number(o.startSeconds, 'f', 3);
    if (o.endSeconds > o.startSeconds)
        args << QStringLiteral("-t")
             << QString::number(o.endSeconds - std::max(0.0, o.startSeconds), 'f', 3);
    args << QStringLiteral("-i") << QFileInfo(path).absoluteFilePath() << QStringLiteral("-an")
         << QStringLiteral("-sn") << QStringLiteral("-vf")
         << QStringLiteral("fps=%1,scale=%2:%3:flags=bicubic,setsar=1")
                .arg(fps, 0, 'f', 6)
                .arg(size.width())
                .arg(size.height())
         << QStringLiteral("-frames:v") << QString::number(limit * step) << QStringLiteral("-f")
         << QStringLiteral("rawvideo") << QStringLiteral("-pix_fmt") << QStringLiteral("rgba")
         << QStringLiteral("-");

    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(ffmpeg, args);
    if (!proc.waitForStarted(10000)) {
        out.error = tr("Could not start FFmpeg (%1).").arg(ffmpeg);
        return out;
    }

    QByteArray buf;
    qint64 sourceIndex = 0;
    QString errText;
    auto consume = [&]() {
        qint64 off = 0;
        while (buf.size() - off >= frameBytes && out.frames.size() < limit) {
            if (sourceIndex % step == 0) {
                const QImage view(reinterpret_cast<const uchar *>(buf.constData() + off),
                    size.width(), size.height(), size.width() * 4, QImage::Format_RGBA8888);
                out.frames.push_back(view.convertToFormat(QImage::Format_ARGB32_Premultiplied));
            }
            ++sourceIndex;
            off += frameBytes;
        }
        if (buf.size() - off >= frameBytes) // Over the limit: drop the rest
            off = buf.size();
        buf.remove(0, qsizetype(off));
    };
    bool stop = false;
    while (!stop) {
        const bool ready = proc.waitForReadyRead(100);
        buf += proc.readAllStandardOutput();
        errText += QString::fromLocal8Bit(proc.readAllStandardError());
        consume();
        if (progress && !progress(int(out.frames.size()))) {
            out.cancelled = true;
            stop = true;
        }
        if (out.frames.size() >= limit && buf.isEmpty() && proc.state() == QProcess::Running) {
            // Enough frames; ffmpeg stops by itself through -frames:v, but do not wait for it.
            stop = true;
        }
        if (!ready && proc.state() == QProcess::NotRunning)
            break;
    }
    if (out.cancelled || stop) {
        if (proc.state() != QProcess::NotRunning) {
            proc.kill();
            proc.waitForFinished(3000);
        }
    } else {
        proc.waitForFinished(30000);
    }
    if (!out.cancelled) {
        buf += proc.readAllStandardOutput();
        errText += QString::fromLocal8Bit(proc.readAllStandardError());
        consume();
    }
    if (out.cancelled) {
        out.frames.clear();
        return out;
    }
    if (out.frames.isEmpty()) {
        out.error = errText.trimmed().isEmpty() ? tr("The video contains no frames in that range.")
                                                : errText.trimmed();
    }
    return out;
}

Layer *applyVideoImport(Document *doc, const QString &path, const VideoDecoded &decoded,
    const VideoImportOptions &o, QString *error)
{
    if (!doc)
        return nullptr;
    if (!decoded.ok()) {
        if (error)
            *error = decoded.error;
        return nullptr;
    }
    const int n = int(decoded.frames.size());
    const int step = std::max(1, decoded.step);
    const QSize fsize = decoded.frames.first().size();

    if (o.newScene) {
        auto scene = Scene::createDefault();
        scene->width = std::clamp(fsize.width(), 16, kMaxSide);
        scene->height = std::clamp(fsize.height(), 16, kMaxSide);
        scene->fps = decoded.fps;
        scene->setFrameCount(std::max(1, n * step));
        doc->resetScene(std::move(scene));
    }
    const int place = o.newScene ? 0 : std::max(0, o.placeAtFrame);
    const int needed = place + n * step;
    const bool grow = o.newScene || o.extendScene;

    const QString base = QFileInfo(path).completeBaseName();
    auto layer = std::make_unique<Layer>(LayerType::Drawing,
        doc->scene().uniqueLayerName(base.isEmpty() ? tr("Video") : base));
    layer->artMode[size_t(int(o.artLayer))] = ArtMode::Bitmap;
    layer->reference = o.markReference;
    layer->draft = o.markDraft;

    Uid parent = 0;
    int index = 0;
    if (Layer *cur = doc->currentLayer(); cur && cur->parent) {
        parent = cur->parent->uid;
        index = cur->indexInParent();
    } else {
        parent = doc->rootLayer()->uid;
    }

    const QString text = tr("Import Video");
    doc->beginMacro(text);
    if (grow && needed > doc->scene().frameCount) {
        const Scene &sc = doc->scene();
        doc->setSceneSettings(sc.width, sc.height, sc.fps, needed, sc.backgroundColor);
    }
    layer->exposure.resize(doc->scene().frameCount);
    Layer *l = doc->insertLayer(std::move(layer), parent, index, text);
    if (l) {
        QVector<QString> exposure(doc->scene().frameCount);
        for (int i = 0; i < n; ++i) {
            const int first = place + i * step;
            if (first >= exposure.size())
                break;
            const QString name = QString::number(i + 1);
            Drawing d;
            d.name = name;
            BitmapCanvas &bc = d.layer(o.artLayer).bitmap;
            bc.setImage(decoded.frames[i]);
            bc.scale = 1.0;
            bc.origin = QPointF(-fsize.width() / 2.0, -fsize.height() / 2.0);
            doc->setDrawing(l->uid, d, text);
            for (int k = 0; k < step && first + k < exposure.size(); ++k)
                exposure[first + k] = name;
        }
        doc->setExposure(l->uid, exposure, text);
        doc->setCurrentArtLayer(o.artLayer);
    }
    doc->endMacro();
    return l;
}

Layer *importVideoAsLayer(Document *doc, const QString &path, VideoImportOptions options,
    const std::function<bool(int)> &progress, QString *error)
{
    if (!doc)
        return nullptr;
    if (!options.newScene) {
        const Scene &sc = doc->scene();
        if (options.target.isEmpty())
            options.target = QSize(sc.width, sc.height);
        options.sceneFps = sc.fps;
        options.sceneFrameLimit = std::max(0, sc.frameCount - std::max(0, options.placeAtFrame));
    }
    const VideoDecoded d = decodeVideo(path, options, progress);
    if (!d.ok()) {
        if (error && !d.cancelled)
            *error = d.error;
        return nullptr;
    }
    return applyVideoImport(doc, path, d, options, error);
}

VideoImportJob::VideoImportJob(
    const QString &path, const VideoImportOptions &options, quint64 docSerial, QObject *parent)
    : QObject(parent)
    , m_path(path)
    , m_options(options)
    , m_serial(docSerial)
{
}

VideoImportJob::~VideoImportJob()
{
    m_cancel = true;
    wait();
}

bool VideoImportJob::isRunning() const
{
    return m_thread && m_thread->isRunning();
}

void VideoImportJob::wait()
{
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

void VideoImportJob::start()
{
    if (m_thread)
        return;
    m_thread = QThread::create([this]() {
        int last = -1;
        m_result = decodeVideo(m_path, m_options, [this, &last](int n) {
            if (n != last) {
                last = n;
                QMetaObject::invokeMethod(
                    this, [this, n]() { emit progress(n); }, Qt::QueuedConnection);
            }
            return !m_cancel.load();
        });
    });
    connect(m_thread, &QThread::finished, this, &VideoImportJob::finished);
    m_thread->start();
}

} // namespace wp::io
