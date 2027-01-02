#include "ScanCells.h"

#include "core/Document.h"

#include <QtEndian>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace wp::scan {
namespace {
    constexpr qint64 maxPixels = 64000000;
    bool validSettings(const Plan &plan)
    {
        return plan.limit >= 1 && plan.limit <= 100 && (plan.feeder || plan.limit == 1)
            && plan.hold >= 1 && plan.hold <= 100 && plan.start >= 0;
    }
    // Decode uncompressed Windows DIBs directly. The native handle is borrowed and
    // released by the driver adapter, so no QImage may reference it after return.
    QImage decode(const unsigned char *data, std::size_t length, qint64 &remaining,
        const std::atomic_bool &cancel)
    {
        if (!data || length < 40)
            return { };
        const auto header = qFromLittleEndian<quint32>(data);
        if ((header != 40 && header != 108 && header != 124) || length < header)
            return { };
        const auto w = qFromLittleEndian<qint32>(data + 4);
        const auto h = qFromLittleEndian<qint32>(data + 8);
        const auto bits = qFromLittleEndian<quint16>(data + 14);
        if (w <= 0 || w > 16384 || !h || h < -16384 || h > 16384
            || qFromLittleEndian<quint16>(data + 12) != 1
            || qFromLittleEndian<quint32>(data + 16) != 0
            || (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32))
            return { };
        const int rows = std::abs(h);
        remaining -= qint64(w) * rows;
        if (remaining < 0)
            return { };
        auto palette = qFromLittleEndian<quint32>(data + 32);
        if (!palette && bits <= 8)
            palette = 1u << bits;
        if (palette > 256 || (bits <= 8 && palette > (1u << bits)))
            return { };
        const unsigned offset = header + 4 * palette;
        const int stride = ((w * bits + 31) / 32) * 4;
        if (length < offset + std::size_t(stride) * rows)
            return { };
        QImage out(w, rows, QImage::Format_ARGB32_Premultiplied);
        if (out.isNull())
            return { };
        for (int y = 0; y < rows; ++y) {
            if (cancel.load())
                return { };
            const auto *line = data + offset + (h < 0 ? y : rows - y - 1) * stride;
            auto *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
            for (int x = 0; x < w; ++x) {
                const unsigned char *bgr;
                if (bits <= 8) {
                    const unsigned index
                        = (line[x * bits / 8] >> (8 - bits - (x * bits % 8))) & ((1u << bits) - 1);
                    if (index >= palette)
                        return { };
                    bgr = data + header + 4 * index;
                } else
                    bgr = line + x * (bits / 8);
                dst[x] = qRgb(bgr[2], bgr[1], bgr[0]);
            }
        }
        return out;
    }
    bool white(const QImage &image, const std::atomic_bool &cancel)
    {
        for (int y = 0; y < image.height(); ++y) {
            if (cancel.load())
                return false;
            auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x)
                if (std::min({ qRed(line[x]), qGreen(line[x]), qBlue(line[x]) }) < 250)
                    return false;
        }
        return true;
    }
    Batch aborted()
    {
        Batch b;
        b.cancelled = true;
        return b;
    }
    Batch failed(const QString &message)
    {
        Batch b;
        b.error = message;
        return b;
    }
}
QString describe(Result result)
{
    QString s;
    switch (result.status) {
    case Status::Ok:
        return { };
    case Status::Unavailable:
        return QObject::tr("Install the matching Windows TWAIN DSM and scanner driver. TWAIN "
                           "scanning is only available on Windows.");
    case Status::Cancelled:
        return QObject::tr("Scan cancelled.");
    case Status::Manager:
        s = QObject::tr("Could not open the TWAIN manager or list scanners.");
        break;
    case Status::Source:
        s = QObject::tr(
            "Cannot open the selected scanner. Check the connection and select it again.");
        break;
    case Status::Feeder:
        s = QObject::tr("Cannot enable the document feeder.");
        break;
    case Status::Timeout:
        s = QObject::tr("Timed out waiting for the scanner.");
        break;
    case Status::Rejected:
        s = QObject::tr("The scanner returned an invalid batch.");
        break;
    case Status::Transfer:
        if (result.condition == 20)
            return QObject::tr("Paper jam. Clear the feeder and scan the remaining pages.");
        if (result.condition == 29)
            return QObject::tr("No paper detected.");
        s = QObject::tr("The scanner could not transfer a page.");
        break;
    }
    return result.condition ? s + QObject::tr(" TWAIN condition %1.").arg(result.condition) : s;
}
Plan target(const Document &doc)
{
    Plan plan;
    plan.layer = doc.currentLayerUid();
    plan.revision = doc.editSerial();
    const auto &cells = doc.cellSelection();
    plan.start = !cells.isEmpty() && cells.layers.size() == 1 && cells.layers.first() == plan.layer
        ? cells.from
        : doc.currentFrame();
    return plan;
}
QString validate(const Document &doc, const Plan &plan)
{
    if (plan.revision != doc.editSerial() || plan.layer != doc.currentLayerUid())
        return QObject::tr("The document or target layer changed. Start the scan again.");
    QString why;
    if (!doc.canEditCurrentLayer(&why))
        return why;
    const auto *layer = doc.currentLayer();
    if (doc.editingMask() || doc.currentSubLayer() || layer->lockAlpha || layer->selectionStore
        || !layer->fileSource.isEmpty() || layer->artMode[int(ArtLayer::Line)] != ArtMode::Bitmap)
        return QObject::tr("Choose an unlocked drawing layer with bitmap Line art, outside mask "
                           "and sub-layer editing.");
    if (!validSettings(plan)
        || qint64(plan.start) + plan.limit * plan.hold > doc.scene().frameCount)
        return QObject::tr("The requested cells must fit inside the existing timeline.");
    for (int i = plan.start; i < plan.start + plan.limit * plan.hold; ++i)
        if (!layer->exposure.value(i).isEmpty())
            return QObject::tr(
                "Frame %1 already has artwork or a held drawing. Choose empty cells.")
                .arg(i + 1);
    return { };
}
Batch acquire(Scanner &scanner, const std::string &id, const Plan &plan,
    const std::atomic_bool &cancel, const std::function<void(int)> &progress)
{
    if (cancel.load())
        return aborted();
    if (id.empty() || !validSettings(plan))
        return failed(QObject::tr("Select a scanner and valid page count."));
    Batch batch;
    qint64 budget = maxPixels;
    int leftOut = 0;
    QString problem;
    bool overLimit = false;
    auto receive = [&](const unsigned char *data, std::size_t length) {
        if (cancel.load() || overLimit || !problem.isEmpty())
            return false;
        if (batch.received + leftOut >= plan.limit) {
            overLimit = true;
            return false;
        }
        // Once a page does not fit, only count the rest, so the order has no holes.
        auto page = leftOut ? QImage() : decode(data, length, budget, cancel);
        if (leftOut || budget < 0)
            ++leftOut;
        else if (page.isNull()) {
            problem = QObject::tr("Unsupported or damaged page.");
            return false;
        } else {
            batch.pages.append(std::move(page));
            ++batch.received;
        }
        if (progress)
            progress(batch.received + leftOut);
        return !cancel.load();
    };
    auto result = scanner.scan(id, plan.feeder, plan.limit, receive, cancel);
    if (cancel.load() || result.status == Status::Cancelled)
        return aborted();
    if (overLimit)
        return failed(describe({ Status::Rejected }));
    if (problem.isEmpty() && result.status != Status::Ok)
        problem = describe(result);
    const auto tooLarge = QObject::tr(
        "%n page(s) did not fit the 64 megapixel batch limit and were left out.", "", leftOut);
    if (!batch.received)
        return failed(!problem.isEmpty() ? problem
                : leftOut                ? tooLarge
                                          : QObject::tr("No pages received."));
    if (!problem.isEmpty())
        batch.warning = problem + ' ' + QObject::tr("The pages received before it are kept.");
    if (leftOut)
        batch.warning += (batch.warning.isEmpty() ? QString() : QStringLiteral(" ")) + tooLarge;
    return batch;
}
Batch prepare(Batch batch, const QRect &crop, bool skipWhite, const std::atomic_bool &cancel)
{
    if (!batch.ready())
        return batch;
    QVector<QImage> kept;
    for (auto &page : batch.pages) {
        if (cancel.load())
            return aborted();
        if (crop != QRect()) {
            if (!crop.isValid() || !page.rect().contains(crop))
                return failed(QObject::tr("The crop must fit inside every page."));
            page = page.copy(crop);
        }
        if (page.isNull() || page.format() != QImage::Format_ARGB32_Premultiplied)
            return failed(QObject::tr("Could not prepare the scanned page."));
        if (!skipWhite || !white(page, cancel))
            kept.append(std::move(page));
    }
    if (cancel.load())
        return aborted();
    if (kept.isEmpty())
        return failed(QObject::tr("All scanned pages were white. No cells were changed."));
    batch.pages = std::move(kept);
    return batch;
}
QString commit(Document &doc, const Plan &plan, const Batch &batch)
{
    auto error = validate(doc, plan);
    if (!error.isEmpty())
        return error;
    if (!batch.ready() || batch.received > plan.limit || batch.received < batch.pages.size())
        return QObject::tr("No valid batch to insert.");
    for (const auto &page : batch.pages)
        if (page.isNull())
            return QObject::tr("The batch contains an empty image.");
    auto *layer = doc.currentLayer();
    auto exposure = layer->exposure;
    exposure.resize(doc.scene().frameCount);
    const auto label = QObject::tr("Scan into Cells");
    const auto size = doc.scene().cameraRect();
    int at = plan.start;
    doc.beginMacro(label);
    for (const auto &page : batch.pages) {
        Drawing d;
        d.name = layer->nextDrawingName();
        // Also avoid resolving any dangling references to missing drawings.
        while (exposure.contains(d.name) || layer->findDrawing(d.name))
            d.name += '_';
        auto &bitmap = d.layer(ArtLayer::Line).bitmap;
        bitmap.setImage(page);
        if (plan.fit)
            bitmap.scale = std::min(size.width() / page.width(), size.height() / page.height());
        bitmap.origin = QPointF(-page.width() * .5, -page.height() * .5) * bitmap.scale;
        doc.setDrawing(plan.layer, d, label);
        std::fill_n(exposure.begin() + at, plan.hold, d.name);
        at += plan.hold;
    }
    doc.setExposure(plan.layer, exposure, label);
    doc.endMacro();
    return { };
}
}
