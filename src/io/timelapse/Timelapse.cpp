#include "Timelapse.h"

#include "io/export/AnimatedImage.h"
#include "io/export/GifEncoder.h"
#include "render/Renderer.h"

#include <QBuffer>
#include <QPainter>
#include <QSaveFile>

#include <algorithm>

namespace wp::io {
Timelapse::Timelapse(Document &doc)
    : QObject(&doc)
    , m_doc(doc)
{
    connect(&m_timer, &QTimer::timeout, this, &Timelapse::sample);
    connect(&doc, &Document::documentReset, this, &Timelapse::discard);
    connect(&doc, &Document::sceneChanged, this, [this] {
        if (recording())
            m_pending = true;
    });
}
bool Timelapse::start(int intervalMs, qint64 byteLimit, int frameLimit)
{
    if (recording() || intervalMs < 250 || intervalMs > 60000 || byteLimit < 1
        || byteLimit > maxBytes || frameLimit < 1 || frameLimit > maxFrames)
        return false;
    m_error.clear();
    m_limit = byteLimit;
    m_max = frameLimit;
    if (m_frames.count() >= m_max || m_frames.bytes() >= m_limit) {
        stop(tr("Recording limit reached. Export or discard this take."));
        return false;
    }
    m_pending = true;
    m_timer.start(intervalMs);
    sample();
    if (recording())
        emit changed();
    return recording();
}
void Timelapse::stop(const QString &message)
{
    m_timer.stop();
    m_pending = false;
    m_error = message;
    emit changed();
}
void Timelapse::pause()
{
    if (!recording())
        return;
    sample();
    if (recording())
        stop({ });
}
void Timelapse::discard()
{
    m_frames = { };
    m_last = { };
    stop({ });
}
void Timelapse::sample()
{
    if (!recording() || !m_pending)
        return;
    m_pending = false;
    auto &scene = m_doc.scene();
    if (scene.width < 1 || scene.height < 1) {
        stop(tr("Invalid scene size."));
        return;
    }
    // The document and renderer are read on the owning thread. No screen
    // capture, overlays, cursor, tool names, or external application windows.
    double scale = std::min(1., 960. / std::max(scene.width, scene.height));
    auto image = Renderer::renderFrame(scene, m_doc.currentFrame(), scale, false);
    if (image.isNull()) {
        stop(tr("Could not render a timelapse frame."));
        return;
    }
    if (!m_frames.count())
        m_frames.m_size = image.size();
    if (image.size() != m_frames.size()) {
        QImage fitted(m_frames.size(), QImage::Format_ARGB32_Premultiplied);
        if (fitted.isNull()) {
            stop(tr("Could not resize the timelapse frame."));
            return;
        }
        fitted.fill(Qt::black);
        QPainter p(&fitted);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        QRect rect(QPoint(), image.size().scaled(fitted.size(), Qt::KeepAspectRatio));
        rect.moveCenter(fitted.rect().center());
        p.drawImage(rect, image);
        p.end();
        image = std::move(fitted);
    }
    if (image == m_last)
        return;
    QBuffer png;
    if (!png.open(QIODevice::WriteOnly) || !image.save(&png, "PNG", 85)) {
        stop(tr("Could not encode a PNG frame. Check Qt PNG support."));
        return;
    }
    if (png.size() > m_limit - m_frames.bytes()) {
        stop(tr("Storage limit reached. Earlier frames are still available."));
        return;
    }
    m_last = std::move(image);
    m_frames.m_png.append(png.data());
    m_frames.m_bytes += png.size();
    if (m_frames.count() >= m_max || m_frames.bytes() == m_limit)
        stop(tr("Recording limit reached. Export or discard this take."));
    else
        emit changed();
}
QString TimelapseFrames::write(const QString &path, Format format, int fps,
    const std::function<bool(int, int)> &progress) const
{
    if (!count() || fps < 1 || fps > 50 || path.isEmpty())
        return QObject::tr("Choose a file, a recorded take and a speed of 1–50 fps.");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return file.errorString();
    const bool gif = format == Format::Gif;
    GifEncoder::Options options;
    options.loop = true;
    options.globalPalette = false;
    GifEncoder gifWriter(&file, m_size, fps, options);
    AnimatedImage apng(file, false, m_size, fps, count(), true);
    for (int i = 0; i < count(); ++i) {
        const auto image = QImage::fromData(m_png[i], "PNG");
        if (image.isNull() || !(gif ? gifWriter.addFrame(image) : apng.add(image)))
            return QObject::tr("Cannot encode timelapse frame %1.").arg(i + 1);
        if (progress && !progress(i + 1, count()))
            return QObject::tr("Timelapse export cancelled.");
    }
    if (!(gif ? gifWriter.finish() : apng.finish()) || !file.commit())
        return QObject::tr("Could not finish writing the timelapse.");
    return { };
}
}
