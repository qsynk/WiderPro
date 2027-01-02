#include "io/export/MovieSound.h"
#include "io/export/QtVideo.h"
#include "VideoEncoding.h"
#include <QElapsedTimer>
#include "io/export/ExportWriters.h"
#include "io/export/NodePasses.h"

#include "app/Preferences.h"
#include "io/exr/ExrWriter.h"
#include "io/export/AnimatedImage.h"
#include "io/export/AtomicFile.h"
#include "io/export/GifEncoder.h"
#include "io/export/TgaWriter.h"
#include "io/export/TiffWriter.h"
#include "io/psd/PsdScene.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSaveFile>
#include <QPainterPath>
#include <QFont>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Export", s);
}

QRect opaqueBounds(const QImage &src)
{
    const QImage img = src.format() == QImage::Format_ARGB32_Premultiplied
        ? src
        : src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int minX = img.width(), minY = img.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(line[x]) == 0)
                continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < 0)
        return QRect(0, 0, 1, 1);
    return QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
}

QImage fitToSize(const QImage &img, const QSize &size, const QColor &bg)
{
    if (img.isNull() || img.size() == size)
        return img;
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    out.fill(bg);
    QPainter p(&out);
    p.drawImage(0, 0, img);
    return out;
}

// Draw only into the rendered output. Use a single fill so overlapping glyphs
// never compound the requested opacity.
void applyWatermark(QImage &image, const Watermark &mark)
{
    if (image.isNull() || mark.text.trimmed().isEmpty() || mark.opacity <= 0)
        return;
    QFont font;
    font.setPixelSize(100);
    font.setBold(true);
    QPainterPath glyphs;
    glyphs.addText(0, 0, font, mark.text.left(128));
    const QRectF bounds = glyphs.boundingRect();
    if (bounds.isEmpty())
        return;
    const double w = image.width(), h = image.height();
    const double scale = std::min(.86 * w / bounds.width(), .08 * h / bounds.height());
    const double margin = .03 * std::min(w, h);
    const double right = w - margin - bounds.width() * scale;
    const double bottom = h - margin - bounds.height() * scale;
    QPointF origin;
    switch (mark.position) {
    case MarkPosition::TopLeft: origin = { margin, margin }; break;
    case MarkPosition::TopRight: origin = { right, margin }; break;
    case MarkPosition::Center: origin = { (right + margin) / 2, (bottom + margin) / 2 }; break;
    case MarkPosition::BottomLeft: origin = { margin, bottom }; break;
    case MarkPosition::BottomRight: origin = { right, bottom }; break;
    }
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(origin);
    painter.scale(scale, scale);
    painter.translate(-bounds.topLeft());
    painter.setOpacity(std::clamp(mark.opacity, 0, 100) / 100.);
    painter.fillPath(glyphs, mark.color);
}

} // namespace

bool exportFormatIsSingle(ExportFormat f)
{
    return f == ExportFormat::SinglePng || f == ExportFormat::SingleJpeg
        || f == ExportFormat::SingleWebp || f == ExportFormat::SingleBmp;
}

QString exportFormatName(ExportFormat f)
{
    switch (f) {
    case ExportFormat::PngSequence:
        return tr("PNG image sequence");
    case ExportFormat::SinglePng:
        return tr("Single frame (PNG)");
    case ExportFormat::SingleJpeg:
        return tr("Single frame (JPEG)");
    case ExportFormat::SingleWebp:
        return tr("Single frame (lossless WebP)");
    case ExportFormat::SingleBmp:
        return tr("Single frame (BMP)");
    case ExportFormat::AnimatedWebp:
        return tr("Animated WebP (lossless)");
    case ExportFormat::Apng:
        return tr("Animated PNG (APNG)");
    case ExportFormat::Gif:
        return tr("Animated GIF");
    case ExportFormat::SpriteSheet:
        return tr("Sprite sheet (PNG + JSON)");
    case ExportFormat::VideoMp4:
        return tr("Video MP4 (H.264)");
    case ExportFormat::VideoMov:
        return tr("Video MOV (ProRes 4444, alpha)");
    case ExportFormat::VideoWebm:
        return tr("Video WebM (VP9)");
    case ExportFormat::PngSequence16:
        return tr("PNG sequence 16-bit");
    case ExportFormat::TiffSequence16:
        return tr("TIFF sequence 16-bit");
    case ExportFormat::ExrSequence:
        return tr("OpenEXR sequence (half float, RGBA)");
    case ExportFormat::PsdSequence:
        return tr("Layered PSD per frame");
    case ExportFormat::TgaSequence:
        return tr("TGA sequence (32-bit, alpha)");
    case ExportFormat::CelSequence:
        return tr("Cels per layer (numbered files)");
    }
    return {};
}

QString exportFormatExtension(ExportFormat f)
{
    switch (f) {
    case ExportFormat::PngSequence:
    case ExportFormat::PngSequence16:
    case ExportFormat::SinglePng:
    case ExportFormat::SpriteSheet:
        return QStringLiteral("png");
    case ExportFormat::TiffSequence16:
        return QStringLiteral("tif");
    case ExportFormat::ExrSequence:
        return QStringLiteral("exr");
    case ExportFormat::PsdSequence:
        return QStringLiteral("psd");
    case ExportFormat::TgaSequence:
        return QStringLiteral("tga");
    case ExportFormat::CelSequence:
        return QStringLiteral("png");
    case ExportFormat::SingleJpeg:
        return QStringLiteral("jpg");
    case ExportFormat::SingleBmp:
        return QStringLiteral("bmp");
    case ExportFormat::SingleWebp:
    case ExportFormat::AnimatedWebp:
        return QStringLiteral("webp");
    case ExportFormat::Apng:
        return QStringLiteral("apng");
    case ExportFormat::Gif:
        return QStringLiteral("gif");
    case ExportFormat::VideoMp4:
        return QStringLiteral("mp4");
    case ExportFormat::VideoMov:
        return QStringLiteral("mov");
    case ExportFormat::VideoWebm:
        return QStringLiteral("webm");
    }
    return {};
}

bool exportFormatIsVideo(ExportFormat f)
{
    return f == ExportFormat::VideoMp4 || f == ExportFormat::VideoMov
        || f == ExportFormat::VideoWebm;
}

bool exportFormatSupportsAlpha(ExportFormat f)
{
    return f == ExportFormat::PngSequence || f == ExportFormat::SinglePng || f == ExportFormat::Gif
        || f == ExportFormat::SingleWebp || f == ExportFormat::AnimatedWebp || f == ExportFormat::Apng
        || f == ExportFormat::SpriteSheet || f == ExportFormat::VideoMov
        || f == ExportFormat::PngSequence16 || f == ExportFormat::TiffSequence16
        || f == ExportFormat::ExrSequence || f == ExportFormat::TgaSequence
        || f == ExportFormat::CelSequence;
}

bool exportFormatIsSequence(ExportFormat f)
{
    return f == ExportFormat::PngSequence || f == ExportFormat::PngSequence16
        || f == ExportFormat::TiffSequence16 || f == ExportFormat::ExrSequence
        || f == ExportFormat::PsdSequence || f == ExportFormat::TgaSequence;
}

bool exportFormatIsFrameFile(ExportFormat f)
{
    return exportFormatIsSequence(f);
}

QImage renderExportFrame(const Scene &scene, const ExportSettings &s, int frame)
{
    const bool alpha = s.transparent && exportFormatSupportsAlpha(s.format);
    const QSize size = exportSize(scene, s.scale, exportFormatIsVideo(s.format));
    QImage img = Renderer::renderFrame(scene, frame, s.scale, alpha);
    img = fitToSize(img, size, alpha ? QColor(Qt::transparent) : scene.backgroundColor);
    applyWatermark(img, s.watermark);
    return img;
}

bool writeSequenceFrame(const Scene &scene, const ExportSettings &s, int f, const QString &file,
    QString *error)
{
    const bool alpha = s.transparent && exportFormatSupportsAlpha(s.format);
    QString err;
    bool ok = false;
    switch (s.format) {
    case ExportFormat::PsdSequence:
        ok = exportLayeredPsd(scene, f, s.psd16 ? 16 : 8, false, s.scale, file, &err);
        break;
    case ExportFormat::PngSequence16:
    case ExportFormat::TiffSequence16:
    case ExportFormat::ExrSequence: {
        QImage img = renderFrame16(scene, f, s.scale, alpha);
        applyWatermark(img, s.watermark);
        if (img.isNull()) {
            err = tr("Could not render frame %1.").arg(f + 1);
        } else if (s.format == ExportFormat::PngSequence16) {
            if (!alpha)
                img = img.convertToFormat(QImage::Format_RGBX64);
            ok = img.save(file, "PNG");
        } else if (s.format == ExportFormat::TiffSequence16) {
            ok = writeTiff16(img, file, alpha, s.tiffLzw, &err);
        } else {
            ExrOptions eo;
            eo.compression = s.exrZip ? ExrCompression::Zip : ExrCompression::None;
            ok = writeExr(img, file, eo, &err);
        }
        break;
    }
    case ExportFormat::TgaSequence: {
        const QImage img = renderExportFrame(scene, s, f);
        ok = writeTga(img, file, s.tgaRle, true, &err);
        break;
    }
    case ExportFormat::PngSequence:
        ok = renderExportFrame(scene, s, f).save(file, "PNG");
        break;
    default:
        err = tr("Unknown export format.");
        break;
    }
    if (!ok && error)
        *error = err.isEmpty() ? tr("Could not write %1").arg(QDir::toNativeSeparators(file)) : err;
    return ok;
}

QImage renderFrame16(const Scene &scene, int frame, double scale, bool transparent)
{
    if (scene.cut.slateOnRenders) {
        return Renderer::renderFrame(scene, frame, scale, transparent)
            .convertToFormat(QImage::Format_RGBA64);
    }
    const QSize size(std::max(1, int(std::lround(scene.width * scale))),
        std::max(1, int(std::lround(scene.height * scale))));
    QImage img(size, QImage::Format_RGBA64_Premultiplied);
    if (img.isNull())
        return {};
    img.fill(transparent ? QColor(Qt::transparent) : scene.backgroundColor);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setTransform(scene.cameraToOutput(frame, scale));
    Renderer::Options opt;
    opt.drawBackground = false;
    opt.output = true;
    Renderer::drawLayer(p, scene, *scene.root, frame, opt);
    p.end();
    return img.convertToFormat(QImage::Format_RGBA64);
}

QSize exportSize(const Scene &scene, double scale, bool evenDimensions)
{
    int w = std::max(1, int(std::lround(scene.width * scale)));
    int h = std::max(1, int(std::lround(scene.height * scale)));
    if (evenDimensions) {
        w += w & 1;
        h += h & 1;
    }
    return QSize(w, h);
}

QString stripExtension(const QString &path)
{
    const QFileInfo fi(path);
    const QString suffix = fi.suffix();
    if (suffix.isEmpty() || suffix.size() > 5)
        return path;
    return path.left(path.size() - suffix.size() - 1);
}

QString sequenceFileName(const QString &basePath, int frame, const QString &extension)
{
    return QStringLiteral("%1_%2.%3")
        .arg(stripExtension(basePath))
        .arg(frame + 1, 4, 10, QLatin1Char('0'))
        .arg(extension);
}

SpriteFrame makeSpriteFrame(const QImage &frame, const QString &name, bool trim)
{
    SpriteFrame f;
    f.name = name;
    f.sourceSize = frame.size();
    if (trim) {
        const QRect r = opaqueBounds(frame);
        f.offset = r.topLeft();
        f.image = frame.copy(r);
    } else {
        f.image = frame;
    }
    return f;
}

SpriteSheet buildSpriteSheet(const QVector<QImage> &frames, const QStringList &names, double fps,
    const SpriteSheetOptions &options, const QString &imageFileName)
{
    QVector<SpriteFrame> cells;
    cells.reserve(frames.size());
    for (int i = 0; i < frames.size(); ++i)
        cells.push_back(makeSpriteFrame(frames[i],
            i < names.size() ? names[i] : QStringLiteral("frame_%1").arg(i + 1), options.trim));
    return buildSpriteSheet(std::move(cells), fps, options, imageFileName);
}

SpriteSheet buildSpriteSheet(QVector<SpriteFrame> frames, double fps,
    const SpriteSheetOptions &options, const QString &imageFileName)
{
    SpriteSheet out;
    const int n = int(frames.size());
    if (n == 0)
        return out;
    const int pad = std::max(0, options.padding);
    const QSize source = frames[0].sourceSize;

    QSize cell(1, 1);
    for (int i = 0; i < n; ++i) {
        cell.setWidth(std::max(cell.width(), frames[i].image.width()));
        cell.setHeight(std::max(cell.height(), frames[i].image.height()));
    }
    int cols = options.columns > 0 ? options.columns
                                   : int(std::ceil(std::sqrt(double(n))));
    cols = std::clamp(cols, 1, n);
    const int rows = (n + cols - 1) / cols;
    const QSize sheet(pad + cols * (cell.width() + pad), pad + rows * (cell.height() + pad));

    out.image = QImage(sheet, QImage::Format_ARGB32_Premultiplied);
    if (out.image.isNull())
        return out;
    out.image.fill(Qt::transparent);
    QPainter p(&out.image);
    p.setCompositionMode(QPainter::CompositionMode_Source);

    QJsonObject framesObj;
    QJsonArray order;
    for (int i = 0; i < n; ++i) {
        const int col = i % cols, row = i / cols;
        const QPoint pos(pad + col * (cell.width() + pad), pad + row * (cell.height() + pad));
        const SpriteFrame &fr = frames[i];
        p.drawImage(pos, fr.image);
        const QString name = fr.name.isEmpty() ? QStringLiteral("frame_%1").arg(i + 1) : fr.name;
        const QSize sz = fr.image.size();
        const bool trimmed = sz != fr.sourceSize;
        framesObj.insert(name,
            QJsonObject {
                { "frame",
                    QJsonObject { { "x", pos.x() }, { "y", pos.y() }, { "w", sz.width() },
                        { "h", sz.height() } } },
                { "rotated", false },
                { "trimmed", trimmed },
                { "spriteSourceSize",
                    QJsonObject { { "x", fr.offset.x() }, { "y", fr.offset.y() },
                        { "w", sz.width() }, { "h", sz.height() } } },
                { "sourceSize",
                    QJsonObject { { "w", fr.sourceSize.width() }, { "h", fr.sourceSize.height() } } },
            });
        order.append(name);
        frames[i].image = QImage(); // Release as we go
    }
    p.end();

    out.json = QJsonObject {
        { "frames", framesObj },
        { "meta",
            QJsonObject {
                { "app", "WiderPro" },
                { "image", imageFileName },
                { "format", "RGBA8888" },
                { "size", QJsonObject { { "w", sheet.width() }, { "h", sheet.height() } } },
                { "frameSize", QJsonObject { { "w", source.width() }, { "h", source.height() } } },
                { "scale", "1" },
                { "fps", fps },
                { "frameCount", n },
                { "columns", cols },
                { "rows", rows },
                { "padding", pad },
                { "trimmed", options.trim },
                { "frameOrder", order },
            } },
    };
    return out;
}

QString findFfmpeg()
{
    const QString configured = Preferences::instance()->value(QStringLiteral("export/ffmpegPath")).toString();
    if (!configured.isEmpty() && QFileInfo(configured).isFile())
        return configured;
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

QString ffmpegMissingMessage()
{
    return tr("Video export needs FFmpeg, which was not found.\n\n"
              "Install it (for example from ffmpeg.org, or with winget, Homebrew or your package "
              "manager) so that \"ffmpeg\" is on the PATH, or set the full path to the executable "
              "in Preferences (key \"export/ffmpegPath\").");
}

QString picturesInstead(const QString &folder, const QString &why)
{
    return tr("This computer could not write a video (%1). The frames were written as pictures to %2. "
              "Install FFmpeg to get a video file.")
        .arg(why, QDir::toNativeSeparators(folder));
}

QStringList ffmpegArguments(ExportFormat format, const QSize &size, double fps, const QString &out)
{
    QStringList a { "-y", "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt",
        "rgba", "-s", QStringLiteral("%1x%2").arg(size.width()).arg(size.height()), "-r",
        QString::number(fps, 'f', 4), "-i", "-" };
    switch (format) {
    case ExportFormat::VideoMp4:
        a << "-c:v" << "libx264" << "-pix_fmt" << "yuv420p" << "-crf" << "18" << "-preset"
          << "medium" << "-movflags" << "+faststart";
        break;
    case ExportFormat::VideoMov:
        a << "-c:v" << "prores_ks" << "-profile:v" << "4444" << "-pix_fmt" << "yuva444p10le"
          << "-vendor" << "apl0";
        break;
    case ExportFormat::VideoWebm:
        a << "-c:v" << "libvpx-vp9" << "-pix_fmt" << "yuv420p" << "-b:v" << "0" << "-crf" << "30";
        break;
    default:
        break;
    }
    a << out;
    return a;
}

FfmpegPipe::FfmpegPipe() = default;

FfmpegPipe::~FfmpegPipe()
{
    abort();
}

bool FfmpegPipe::start(const QString &ffmpeg, const QStringList &args)
{
    m_proc = std::make_unique<QProcess>();
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    m_proc->start(ffmpeg, args);
    if (!m_proc->waitForStarted(10000)) {
        m_error = tr("Could not start FFmpeg (%1).").arg(ffmpeg);
        m_proc.reset();
        return false;
    }
    return true;
}

bool FfmpegPipe::writeFrame(const QImage &frame)
{
    if (!m_proc)
        return false;
    const QImage rgba = frame.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) {
        m_error = tr("Could not convert the video frame.");
        return false;
    }
    const qsizetype rowBytes = qsizetype(rgba.width()) * 4;
    for (int y = 0; y < rgba.height(); ++y) {
        const char *line = reinterpret_cast<const char *>(rgba.constScanLine(y));
        qsizetype off = 0;
        while (off < rowBytes) {
            const qint64 w = m_proc->write(line + off, rowBytes - off);
            if (w < 0 || m_proc->state() != QProcess::Running) {
                m_error = QString::fromLocal8Bit(m_proc->readAll()).trimmed();
                if (m_error.isEmpty())
                    m_error = tr("FFmpeg stopped unexpectedly.");
                return false;
            }
            off += qsizetype(w);
        }
        QElapsedTimer timer;
        timer.start();
        while (m_proc->bytesToWrite() > (1 << 22)) {
            if ((m_stop && m_stop()) || timer.elapsed() > 30000
                || m_proc->state() != QProcess::Running) {
                m_error = tr("FFmpeg stopped responding.");
                return false;
            }
            if (m_proc->waitForBytesWritten(50))
                timer.restart();
        }
        m_proc->readAll(); // Keep the output pipe drained
    }
    return true;
}

bool FfmpegPipe::finish()
{
    if (!m_proc)
        return false;
    m_proc->closeWriteChannel();
    QElapsedTimer timer;
    timer.start();
    while (m_proc->state() != QProcess::NotRunning && !m_proc->waitForFinished(50)) {
        if ((m_stop && m_stop()) || timer.elapsed() > 120000) {
            m_proc->kill();
            m_error = tr("FFmpeg did not finish in time.");
            return false;
        }
    }
    const QString log = QString::fromLocal8Bit(m_proc->readAll()).trimmed();
    if (m_proc->exitStatus() != QProcess::NormalExit || m_proc->exitCode() != 0) {
        m_error = log.isEmpty() ? tr("FFmpeg reported an error.") : log;
        return false;
    }
    return true;
}

void FfmpegPipe::abort()
{
    if (m_proc && m_proc->state() != QProcess::NotRunning) {
        m_proc->kill();
        m_proc->waitForFinished(2000);
    }
    m_proc.reset();
}

bool exportScene(const Scene &scene, const ExportSettings &s, const ProgressFn &progress,
    QString *error, bool *cancelled)
{
    if (error)
        error->clear();
    auto fail = [&](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };
    if (cancelled)
        *cancelled = false;
    if (s.path.isEmpty())
        return fail(tr("Choose an output file first."));

    const bool single = exportFormatIsSingle(s.format);
    if (s.format == ExportFormat::SingleWebp || s.format == ExportFormat::SingleBmp) {
        const int limit = s.format == ExportFormat::SingleWebp ? 16383 : 32768;
        if (!std::isfinite(s.scale) || s.scale <= 0 || scene.width < 1 || scene.height < 1
            || scene.width * s.scale > limit || scene.height * s.scale > limit
            || scene.width * s.scale * scene.height * s.scale > 64000000)
            return fail(tr("Check the image dimensions (up to 64 MP)."));
        if (s.format == ExportFormat::SingleWebp && !animatedWebpAvailable())
            return fail(tr("WebP requires libwebp."));
    }
    const int first = std::clamp(s.from, 0, std::max(0, scene.frameCount - 1));
    const int last = single ? first : std::clamp(s.to, first, std::max(0, scene.frameCount - 1));
    const int total = last - first + 1;
    const bool video = exportFormatIsVideo(s.format);
    const bool alpha = s.transparent && exportFormatSupportsAlpha(s.format);
    if (s.format == ExportFormat::Apng || s.format == ExportFormat::AnimatedWebp) {
        const bool webp = s.format == ExportFormat::AnimatedWebp;
        const int limit = webp ? 16383 : 32768;
        if (!std::isfinite(scene.fps) || scene.fps < 1 || scene.fps > 1000
            || !std::isfinite(s.scale) || s.scale <= 0 || scene.frameCount < 1
            || scene.width < 1 || scene.height < 1 || scene.width * s.scale > limit
            || scene.height * s.scale > limit
            || scene.width * s.scale * scene.height * s.scale > 64000000)
            return fail(tr("Check the animation size (up to 64 MP) and frame rate (1–1000 fps)."));
        if (webp && !animatedWebpAvailable())
            return fail(tr("Animated WebP requires libwebp. Install the library or choose APNG."));
    }
    const QSize size = exportSize(scene, s.scale, video);
    const QString ext = exportFormatExtension(s.format);

    if (!QDir().mkpath(QFileInfo(s.path).absolutePath()))
        return fail(tr("Could not create the output folder."));

    auto render = [&](int frame) { return renderExportFrame(scene, s, frame); };
    auto report = [&](int done) {
        if (progress && !progress(done, total)) {
            if (cancelled)
                *cancelled = true;
            return false;
        }
        return true;
    };

    switch (s.format) {
    case ExportFormat::CelSequence: {
        CelExportOptions co = s.cel;
        co.from = first;
        co.to = last;
        co.scale = s.scale;
        co.alpha = s.transparent;
        // `path` names the output folder (a trailing file extension is ignored).
        const bool ok = exportCels(scene, co, stripExtension(s.path), progress, nullptr, error, cancelled);
        return ok;
    }
    case ExportFormat::PngSequence16:
    case ExportFormat::TiffSequence16:
    case ExportFormat::ExrSequence:
    case ExportFormat::PsdSequence:
    case ExportFormat::TgaSequence:
    case ExportFormat::PngSequence:
        for (int f = first; f <= last; ++f) {
            const QString file = sequenceFileName(s.path, f, ext);
            QString err;
            const bool ok = writeFileAtomic(file,
                [&](const QString &tmp) { return writeSequenceFrame(scene, s, f, tmp, &err); })
                && writeNodePasses(scene, s, f, file, &err);
            if (!ok)
                return fail(err.isEmpty()
                        ? tr("Could not write %1").arg(QDir::toNativeSeparators(file))
                        : err);
            if (!report(f - first + 1))
                return false;
        }
        return true;
    case ExportFormat::SinglePng:
    case ExportFormat::SingleJpeg:
    case ExportFormat::SingleWebp:
    case ExportFormat::SingleBmp: {
        QSaveFile file(s.path);
        if (!file.open(QIODevice::WriteOnly))
            return fail(file.errorString());
        QImage img = render(first);
        if (!exportFormatSupportsAlpha(s.format))
            img = img.convertToFormat(QImage::Format_RGB32);
        const bool ok = s.format == ExportFormat::SingleWebp
            ? writeStillWebp(file, img)
            : img.save(&file, ext.toLatin1().constData(), s.format == ExportFormat::SingleJpeg ? 95 : -1);
        if (!ok)
            return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(s.path)));
        if (!report(1))
            return false;
        return file.commit() || fail(file.errorString());
    }
    case ExportFormat::Apng:
    case ExportFormat::AnimatedWebp: {
        QSaveFile file(s.path);
        if (!file.open(QIODevice::WriteOnly))
            return fail(file.errorString());
        AnimatedImage encoder(file, s.format == ExportFormat::AnimatedWebp, size,
            scene.fps, total, s.gifLoop);
        for (int f = first; f <= last; ++f) {
            const auto image = render(f);
            if (image.isNull() || !encoder.add(image))
                return fail(tr("Could not encode the animation frame. Check codec and file limits."));
            if (!report(f - first + 1))
                return false;
        }
        if (!encoder.finish() || !file.commit())
            return fail(tr("Could not finish writing the animation."));
        return true;
    }
    case ExportFormat::Gif: {
        QSaveFile file(s.path);
        if (!file.open(QIODevice::WriteOnly))
            return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(s.path)));
        GifEncoder::Options o;
        o.loop = s.gifLoop;
        o.dither = s.gifDither;
        o.transparent = alpha;
        // One shared palette flickers less; keep it while the frames fit comfortably in memory.
        o.globalPalette = qint64(size.width()) * size.height() * 4 * total < (qint64(400) << 20);
        GifEncoder enc(&file, size, scene.fps, o);
        for (int f = first; f <= last; ++f) {
            if (!enc.addFrame(render(f)))
                return fail(enc.error().isEmpty() ? tr("GIF encoding failed.") : enc.error());
            if (!report(f - first + 1)) {
                file.cancelWriting();
                return false;
            }
        }
        if (!enc.finish() || !file.commit())
            return fail(enc.error().isEmpty() ? tr("Could not write the GIF file.") : enc.error());
        return true;
    }
    case ExportFormat::SpriteSheet: {
        QVector<SpriteFrame> frames; // Cropped cells only: full frames are not kept
        const QString base = QFileInfo(stripExtension(s.path)).fileName();
        for (int f = first; f <= last; ++f) {
            frames.push_back(makeSpriteFrame(render(f),
                QStringLiteral("%1_%2").arg(base).arg(f + 1, 4, 10, QLatin1Char('0')),
                s.sprite.trim));
            if (!report(f - first + 1))
                return false;
        }
        const QString png = stripExtension(s.path) + QStringLiteral(".png");
        const QString jsonPath = stripExtension(s.path) + QStringLiteral(".json");
        const SpriteSheet sheet = buildSpriteSheet(
            std::move(frames), scene.fps, s.sprite, QFileInfo(png).fileName());
        if (!sheet.isValid() || !sheet.image.save(png, "PNG"))
            return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(png)));
        QSaveFile jf(jsonPath);
        if (!jf.open(QIODevice::WriteOnly)
            || jf.write(QJsonDocument(sheet.json).toJson(QJsonDocument::Indented)) < 0
            || !jf.commit())
            return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(jsonPath)));
        return true;
    }
    case ExportFormat::VideoMp4:
    case ExportFormat::VideoMov:
    case ExportFormat::VideoWebm: {
        const QString ffmpeg = findFfmpeg();
        if (ffmpeg.isEmpty() && s.format == ExportFormat::VideoMp4) {
            // What Qt and the system bring; where that fails too, pictures.
            const auto frame = [&](int i) { return render(first + i); };
            auto result = encodeWithQt(s.path, size, scene.fps, total, frame, report, {}, scene.sound, first);
            if (result.cancelled)
                return false;
            if (result.ok)
                return true;
            const auto pictures = writePictures(stripExtension(s.path) + " frames", total, frame, report);
            if (pictures.cancelled)
                return false;
            return fail(pictures.ok ? picturesInstead(pictures.encoder, result.error) : pictures.error);
        }
        if (ffmpeg.isEmpty())
            return fail(ffmpegMissingMessage());
        MovieSound mix;
        const auto soundError = mix.prepare(scene, first, last);
        if (!soundError.isEmpty())
            return fail(soundError);
        if (s.format == ExportFormat::VideoMp4) {
            auto result = encodeMp4(ffmpeg, s.path, size, scene.fps, total, VideoChoice::load(),
                [&](int i) { return render(first + i); }, report, {}, mix.path());
            if (result.cancelled)
                return false;
            return result.ok || fail(result.error);
        }
        FfmpegPipe pipe;
        if (!pipe.start(ffmpeg, MovieSound::attach(ffmpegArguments(s.format, size, scene.fps, s.path),
                mix.path(), s.format == ExportFormat::VideoMov ? "pcm_s16le" : "libopus")))
            return fail(pipe.error());
        for (int f = first; f <= last; ++f) {
            if (!pipe.writeFrame(render(f))) {
                const QString msg = pipe.error();
                pipe.abort();
                return fail(msg);
            }
            if (!report(f - first + 1)) {
                pipe.abort();
                QFile::remove(s.path);
                return false;
            }
        }
        if (!pipe.finish())
            return fail(pipe.error());
        return true;
    }
    }
    return fail(tr("Unknown export format."));
}

} // namespace wp::io
