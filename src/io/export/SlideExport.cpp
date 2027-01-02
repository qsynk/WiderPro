#include "io/export/SlideExport.h"
#include "core/Symbols.h"

#include "io/export/ExportWriters.h"
#include "io/export/VideoEncoding.h"
#include "render/Renderer.h"

#include <QDir>
#include <QFileInfo>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace wp::io {

bool slideMoves(const Scene &scene)
{
    if (scene.frameCount < 2)
        return false;
    for (Channel c : { Channel::PosX, Channel::PosY, Channel::ScaleX, Channel::ScaleY, Channel::Rotation })
        if (scene.camera.channel(c).isAnimated())
            return true;
    if (scene.cameraShake.enabled || scene.rig.anyFollow() || !scene.rig.cuts.isEmpty())
        return true;
    for (const Layer *l : scene.layersInOrder()) {
        if (l->type == LayerType::Instance
            && (!l->transform.keyFrames().isEmpty() || !symbols::isStill(scene, l->instance)))
            return true;
    }
    for (const Layer *l : scene.drawingLayers()) {
        if (!l->transform.keyFrames().isEmpty())
            return true;
        QString first;
        for (int f = 0; f < std::min(int(l->exposure.size()), scene.frameCount); ++f) {
            const QString &name = l->exposure[f];
            if (name.isEmpty())
                continue;
            if (first.isEmpty())
                first = name;
            else if (name != first)
                return true;
        }
    }
    return false;
}

int slideFrames(const Scene &scene)
{
    if (!slideMoves(scene))
        return 1;
    return std::clamp(scene.contentEnd() + 1, 2, scene.frameCount);
}

void paintSlide(QPainter &p, const Scene &scene, int frame, bool shapes)
{
    const QRectF paper(0, 0, scene.width, scene.height);
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    p.setClipRect(paper, Qt::IntersectClip);
    p.fillRect(paper, scene.backgroundColor.isValid() ? scene.backgroundColor : QColor(Qt::white));
    Renderer::Options o;
    o.drawBackground = false;
    o.output = true;
    if (shapes && !Renderer::canRenderInBands(scene, o)) {
        // Effects and blend modes only exist as pixels.
        p.drawImage(paper, Renderer::renderFrame(scene, frame));
    } else {
        p.setTransform(scene.cameraMatrixAt(frame).inverted()
                * QTransform::fromTranslate(scene.width / 2.0, scene.height / 2.0),
            true);
        Renderer::drawLayer(p, scene, *scene.root, frame, o);
    }
    p.restore();
}

QImage slideImage(const Scene &scene, int frame, const QSize &into)
{
    const double scale = std::min(double(into.width()) / scene.width, double(into.height()) / scene.height);
    return Renderer::renderFrame(scene, frame, std::max(0.01, scale));
}

bool exportSlidesPdf(const Slides &slides, const QString &path, bool notes, QString *error)
{
    const auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (slides.isEmpty())
        return fail(QObject::tr("There is nothing to export."));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(file.errorString());
    {
        QPdfWriter writer(&file);
        writer.setResolution(72);
        writer.setPageMargins(QMarginsF());
        QPainter p;
        for (int i = 0; i < slides.size(); ++i) {
            const Scene &s = *slides[i];
            const QString text = notes ? s.pageNotes.trimmed() : QString();
            QFont font;
            font.setPixelSize(std::max(10, s.height / 36));
            const double margin = font.pixelSize();
            double below = 0;
            if (!text.isEmpty()) {
                QImage probe(1, 1, QImage::Format_RGB32);
                probe.setDotsPerMeterX(2835); // 72 dpi, as the pages
                probe.setDotsPerMeterY(2835);
                const QFontMetricsF fm(font, &probe);
                below = fm.boundingRect(QRectF(0, 0, s.width - 2 * margin, 100000), Qt::TextWordWrap, text).height()
                    + 2 * margin;
            }
            writer.setPageSize(QPageSize(QSizeF(s.width, s.height + below), QPageSize::Point, QString(), QPageSize::ExactMatch));
            if (i == 0) {
                if (!p.begin(&writer))
                    return fail(QObject::tr("The PDF could not be started."));
            } else {
                writer.newPage();
            }
            paintSlide(p, s, 0, true);
            if (!text.isEmpty()) {
                p.setFont(font);
                p.setPen(Qt::black);
                p.drawText(QRectF(margin, s.height + margin, s.width - 2 * margin, below - margin), Qt::TextWordWrap, text);
            }
        }
    }
    if (!file.commit())
        return fail(file.errorString());
    return true;
}

bool exportSlidePictures(const Slides &slides, const QString &path, QStringList *files, QString *error)
{
    const QFileInfo info(path);
    const int digits = std::max(3, int(QString::number(slides.size()).size()));
    for (int i = 0; i < slides.size(); ++i) {
        const QString name = info.dir().filePath(
            QStringLiteral("%1_%2.png").arg(info.completeBaseName()).arg(i + 1, digits, 10, QLatin1Char('0')));
        if (!Renderer::renderFrame(*slides[i], 0).save(name, "PNG")) {
            if (error)
                *error = QObject::tr("Could not write %1.").arg(name);
            return false;
        }
        if (files)
            *files << name;
    }
    return !slides.isEmpty();
}

SlideReel::SlideReel(Slides slides, double seconds, double fps)
    : m_slides(std::move(slides))
    , m_fps(std::clamp(fps, 1.0, 60.0))
{
    for (const auto &s : std::as_const(m_slides)) {
        const double own = s->pageSeconds > 0 ? s->pageSeconds : seconds;
        int frames = std::max(1, qRound(own * m_fps));
        // A moving slide is seen at least once through.
        const int moving = slideFrames(*s);
        if (moving > 1)
            frames = std::max(frames, qRound(moving * m_fps / std::max(1.0, s->fps)));
        m_starts << m_total;
        m_total += frames;
    }
    if (!m_slides.isEmpty())
        m_size = QSize((m_slides[0]->width + 1) & ~1, (m_slides[0]->height + 1) & ~1);
}

int SlideReel::slideAt(int frame) const
{
    const auto next = std::upper_bound(m_starts.cbegin(), m_starts.cend(), frame);
    return std::max(0, int(next - m_starts.cbegin()) - 1);
}

QImage SlideReel::frame(int index)
{
    const int i = slideAt(index);
    const Scene &s = *m_slides[i];
    const int moving = slideFrames(s);
    if (moving == 1 && m_keptSlide == i)
        return m_kept;
    const int at = moving == 1 ? 0 : int((index - m_starts[i]) * s.fps / m_fps) % moving;
    const QImage slide = slideImage(s, at, m_size);
    QImage out(m_size, QImage::Format_RGB32);
    out.fill(Qt::black);
    QPainter p(&out);
    p.drawImage((m_size.width() - slide.width()) / 2, (m_size.height() - slide.height()) / 2, slide);
    p.end();
    m_kept = out;
    m_keptSlide = moving == 1 ? i : -1;
    return out;
}

bool exportSlidesVideo(const Slides &slides, const QString &path, double seconds, double fps,
    const std::atomic<bool> &cancel, const std::function<void(int, int)> &progress, QString *error)
{
    const QString ffmpeg = findFfmpeg();
    if (ffmpeg.isEmpty() || slides.isEmpty()) {
        if (error)
            *error = slides.isEmpty() ? QObject::tr("There is nothing to export.") : ffmpegMissingMessage();
        return false;
    }
    SlideReel reel(slides, seconds, fps);
    const Encoding result = encodeMp4(
        ffmpeg, path, reel.size(), fps, reel.frameCount(), VideoChoice::load(),
        [&reel](int i) { return reel.frame(i); },
        [&](int i) {
            if (progress)
                progress(i, reel.frameCount());
            return !cancel.load();
        },
        [&cancel] { return cancel.load(); });
    if (!result.ok && error)
        *error = result.error;
    return result.ok;
}

} // namespace wp::io
