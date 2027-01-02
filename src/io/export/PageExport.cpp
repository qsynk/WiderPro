#include "io/export/PageExport.h"

#include "core/Pages.h"
#include "render/Renderer.h"
#include "core/Symbols.h"
#include "tools/inkpaint/FillOps.h"

#include <QDir>
#include <QFileInfo>
#include <QImageWriter>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace wp::io {

namespace {

    constexpr qint64 kMostOnePictureBytes = 240 * 1024 * 1024;
    constexpr int kMostSide = 32767; // What can be painted on

    Renderer::Options drawingOptions()
    {
        Renderer::Options o;
        o.drawBackground = false;
        o.output = true;
        return o;
    }

    // Every pixel of the row close to the first one.
    bool isQuiet(const QImage &image, int y)
    {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        const int r = qRed(row[0]), g = qGreen(row[0]), b = qBlue(row[0]);
        for (int x = 1; x < image.width(); ++x)
            if (std::abs(qRed(row[x]) - r) > 8 || std::abs(qGreen(row[x]) - g) > 8 || std::abs(qBlue(row[x]) - b) > 8)
                return false;
        return true;
    }

    QString numbered(const QString &path, int n, int count, const QString &suffix)
    {
        const QFileInfo info(path);
        const int digits = std::max(3, int(QString::number(count).size()));
        return info.dir().filePath(QStringLiteral("%1_%2.%3")
                                       .arg(info.completeBaseName())
                                       .arg(n, digits, 10, QLatin1Char('0'))
                                       .arg(suffix));
    }

    QString writeImage(const QImage &image, const QString &path, bool jpeg, int quality)
    {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return file.errorString();
        QImageWriter writer(&file, jpeg ? "jpg" : "png");
        if (jpeg)
            writer.setQuality(std::clamp(quality, 1, 100));
        else
            writer.setQuality(80); // Quick to write, a little larger
        if (!writer.write(image))
            return writer.errorString();
        if (!file.commit())
            return file.errorString();
        return {};
    }

} // namespace

QVector<std::shared_ptr<Scene>> snapshotPages(const Scene &scene, const QVector<int> &which)
{
    const QStringList names = pages::names(scene);
    QVector<std::shared_ptr<Scene>> out;
    for (int i = 0; i < names.size(); ++i)
        if (which.isEmpty() || which.contains(i))
            if (const Scene *page = pages::find(scene, names[i]))
                out << std::shared_ptr<Scene>(page->snapshotOfPage(0));
    return out;
}

StripPicture::StripPicture(QVector<std::shared_ptr<Scene>> pages, double scale)
{
    int widest = 0;
    for (const auto &s : pages)
        widest = std::max(widest, s->width);
    m_width = std::max(1, qRound(widest * scale));
    double y = 0;
    for (const auto &scene : pages) {
        fillops::detachScenePaths(*scene);
        Part part;
        part.scene = scene;
        // Whole rows for every edge, so that no seam shows between two parts.
        const int top = qRound(y * scale), bottom = qRound((y + scene->height) * scale);
        const int w = qRound(scene->width * scale);
        part.paper = QRect((m_width - w) / 2, top, w, bottom - top);
        y += scene->height;
        part.place = scene->cameraMatrixAt(0).inverted() * QTransform::fromScale(scale, scale)
            * QTransform::fromTranslate(part.paper.x() + w / 2.0, top + (bottom - top) / 2.0);
        const QRectF paper = scene->cameraMatrixAt(0).mapRect(scene->cameraRect());
        QRectF art = paper;
        for (const Layer *l : scene->drawingLayers()) {
            if (!l->isEffectivelyVisible())
                continue;
            if (const Drawing *d = l->drawingAt(l->sourceFrame(0)))
                art |= l->worldTransform(0).mapRect(d->bounds());
        }
        for (const Layer *l : scene->layersInOrder()) {
            if (l->type != LayerType::Instance || !l->isEffectivelyVisible())
                continue;
            if (const Scene *sym = symbols::find(*scene, l->instance.symbol))
                art |= l->worldTransform(0).mapRect(symbols::bounds(*scene, *sym));
        }
        const double more = scene->height / 2.0; // Further out is out of place
        art &= paper.adjusted(0, -more, 0, more);
        part.banded = Renderer::canRenderInBands(*scene, drawingOptions());
        if (!part.banded)
            art = paper.adjusted(0, -std::min(more, 200.0), 0, std::min(more, 200.0)); // Glows spread
        part.reach = part.place.mapRect(art).toAlignedRect() | part.paper;
        m_parts << part;
    }
    m_height = std::max(1, qRound(y * scale));
}

StripPicture::~StripPicture() = default;

QImage StripPicture::whole(const Part &part, int index) const
{
    const std::lock_guard lock(m_mutex);
    if (m_keptIndex != index) {
        m_kept = {};
        QImage image(part.reach.width(), part.reach.height(), QImage::Format_ARGB32_Premultiplied);
        if (image.isNull())
            return image;
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.setTransform(part.place * QTransform::fromTranslate(-part.reach.x(), -part.reach.y()));
        Renderer::drawLayer(p, *part.scene, *part.scene->root, 0, drawingOptions());
        p.end();
        m_kept = image;
        m_keptIndex = index;
    }
    return m_kept;
}

void StripPicture::draw(QImage &target, int top) const
{
    target.fill(Qt::white);
    const QRect band(0, top, m_width, target.height());
    QPainter p(&target);
    for (const Part &part : m_parts)
        if (part.paper.intersects(band)) {
            const QColor paper = part.scene->backgroundColor;
            if (paper.isValid())
                p.fillRect(part.paper.translated(0, -top), paper);
        }
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    for (int i = 0; i < m_parts.size(); ++i) {
        const Part &part = m_parts[i];
        if (!part.reach.intersects(band))
            continue;
        if (part.banded) {
            p.setTransform(part.place * QTransform::fromTranslate(0, -top));
            Renderer::drawLayer(p, *part.scene, *part.scene->root, 0, drawingOptions());
        } else {
            p.resetTransform();
            p.drawImage(part.reach.x(), part.reach.y() - top, whole(part, i));
        }
    }
}

QImage StripPicture::band(int top, int height) const
{
    QImage image(m_width, std::max(1, height), QImage::Format_RGB32);
    if (!image.isNull())
        draw(image, top);
    return image;
}

bool canBeOnePicture(int width, int height)
{
    return width <= kMostSide && height <= kMostSide && qint64(width) * height * 4 <= kMostOnePictureBytes;
}

QVector<int> stripCuts(const StripPicture &strip, int slice, bool quiet, int tolerance,
    const std::function<bool()> &stop)
{
    QVector<int> cuts { 0 };
    if (slice <= 0)
        return cuts;
    tolerance = std::clamp(tolerance, 0, slice / 2);
    int y = 0;
    while (strip.height() - y > slice && !(stop && stop())) {
        int cut = y + slice;
        if (quiet && tolerance > 0) {
            // The rows above the wanted cut, from it upwards: a picture is
            // never taller than asked.
            const int first = cut - tolerance;
            const QImage rows = strip.band(first, tolerance + 1);
            for (int r = rows.height() - 1; r >= 0; --r) {
                if (!isQuiet(rows, r))
                    continue;
                int run = 1;
                while (r - run >= 0 && run < 16 && isQuiet(rows, r - run))
                    ++run;
                if (run >= 3) {
                    cut = first + r - std::min(run / 2, 8);
                    break;
                }
                r -= run - 1;
            }
        }
        cuts << cut;
        y = cut;
    }
    return cuts;
}

StripResult exportStrip(const QVector<std::shared_ptr<Scene>> &pages, const StripSettings &settings,
    const std::atomic<bool> &cancel, const StripProgress &progress)
{
    StripResult result;
    if (pages.isEmpty() || settings.path.isEmpty()) {
        result.error = QObject::tr("There is nothing to export.");
        return result;
    }
    const StripPicture strip(pages, settings.scale);
    const bool pdf = settings.format == StripSettings::Format::Pdf;
    const bool jpeg = settings.format == StripSettings::Format::Jpeg;
    const auto stopped = [&cancel] { return cancel.load(); };
    const QString suffix = jpeg ? QStringLiteral("jpg") : pdf ? QStringLiteral("pdf") : QStringLiteral("png");

    if (settings.sliceHeight <= 0 && !pdf) {
        if (!canBeOnePicture(strip.width(), strip.height())) {
            result.error = QObject::tr("The strip is %1 px long, too long for one picture. Choose a height for the pictures.")
                               .arg(strip.height());
            return result;
        }
        QImage image(strip.width(), strip.height(), QImage::Format_RGB32);
        if (image.isNull()) {
            result.error = QObject::tr("There is not enough memory for one picture.");
            return result;
        }
        constexpr int step = 1024;
        const int steps = (strip.height() + step - 1) / step;
        for (int i = 0; i < steps && !stopped(); ++i) {
            const int top = i * step;
            QImage rows(image.scanLine(top), image.width(), std::min(step, image.height() - top),
                image.bytesPerLine(), image.format());
            strip.draw(rows, top);
            if (progress)
                progress(i + 1, steps + 1);
        }
        if (stopped()) {
            result.cancelled = true;
            return result;
        }
        result.error = writeImage(image, settings.path, jpeg, settings.quality);
        if (result.error.isEmpty()) {
            result.files << settings.path;
            result.ok = true;
        }
        if (progress)
            progress(steps + 1, steps + 1);
        return result;
    }

    const int slice = settings.sliceHeight > 0 ? settings.sliceHeight : 1280;
    result.cuts = stripCuts(strip, slice, settings.quietCuts, settings.tolerance, stopped);
    const int count = int(result.cuts.size());
    const auto heightOf = [&](int i) {
        return (i + 1 < count ? result.cuts[i + 1] : strip.height()) - result.cuts[i];
    };

    if (pdf) {
        QSaveFile file(settings.path);
        if (!file.open(QIODevice::WriteOnly)) {
            result.error = file.errorString();
            return result;
        }
        {
            QPdfWriter writer(&file);
            writer.setResolution(72); // One point, one pixel
            writer.setPageMargins(QMarginsF());
            writer.setPageSize(QPageSize(QSizeF(strip.width(), heightOf(0)), QPageSize::Point, QString(), QPageSize::ExactMatch));
            QPainter p(&writer);
            for (int i = 0; i < count && !stopped(); ++i) {
                if (i) {
                    writer.setPageSize(QPageSize(QSizeF(strip.width(), heightOf(i)), QPageSize::Point, QString(), QPageSize::ExactMatch));
                    writer.newPage();
                }
                p.drawImage(0, 0, strip.band(result.cuts[i], heightOf(i)));
                if (progress)
                    progress(i + 1, count);
            }
        }
        if (stopped()) {
            result.cancelled = true;
            file.cancelWriting();
        } else if (!file.commit()) {
            result.error = file.errorString();
        } else {
            result.files << settings.path;
            result.ok = true;
        }
        return result;
    }

    // Pictures are drawn and written side by side.
    QThreadPool pool;
    pool.setMaxThreadCount(settings.threads > 0 ? settings.threads : std::clamp(QThread::idealThreadCount() - 1, 1, 3));
    std::atomic<int> done { 0 };
    std::mutex mutex;
    QVector<int> which(count);
    for (int i = 0; i < count; ++i) {
        which[i] = i;
        result.files << numbered(settings.path, i + 1, count, suffix);
    }
    QtConcurrent::blockingMap(&pool, which, [&](int i) {
        {
            const std::lock_guard lock(mutex);
            if (stopped() || !result.error.isEmpty())
                return;
        }
        const QImage image = strip.band(result.cuts[i], heightOf(i));
        const QString why = image.isNull() ? QObject::tr("There is not enough memory.")
                                           : writeImage(image, result.files[i], jpeg, settings.quality);
        const std::lock_guard lock(mutex);
        if (!why.isEmpty())
            result.error = why;
        else if (progress)
            progress(++done, count);
    });
    result.cancelled = stopped();
    result.ok = !result.cancelled && result.error.isEmpty();
    return result;
}

} // namespace wp::io
