#include "tools/inkpaint/FillPreview.h"

#include "core/Document.h"

#include <QFutureWatcher>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

constexpr int kMaxSide = 4096;

QImage blank(const QRect &r)
{
    QImage img(r.size(), QImage::Format_ARGB32_Premultiplied);
    if (!img.isNull())
        img.fill(Qt::transparent);
    return img;
}

// The pixels and fill areas that differ between two states of one art layer,
// in one colour, as a picture in stage coordinates.
FillPreview::Result difference(const ArtContent &before, const ArtContent &after,
    const fillops::TargetInfo &t, const PaletteList &palettes)
{
    FillPreview::Result out;
    // New or recoloured vector areas.
    QVector<const FillRegion *> fills;
    QRectF area;
    for (const FillRegion &f : after.fills) {
        const bool same = std::any_of(before.fills.cbegin(), before.fills.cend(),
            [&](const FillRegion &b) { return b.uid == f.uid && b.color == f.color; });
        if (!same) {
            fills.push_back(&f);
            area |= t.toStage.map(f.path).boundingRect();
        }
    }
    for (const FillRegion &b : before.fills)
        if (std::none_of(after.fills.cbegin(), after.fills.cend(),
                [&](const FillRegion &f) { return f.uid == b.uid; })) {
            fills.push_back(&b); // Removed
            area |= t.toStage.map(b.path).boundingRect();
        }
    if (!fills.isEmpty()) {
        const QRect r = area.toAlignedRect();
        if (r.width() > 0 && r.height() > 0 && r.width() <= kMaxSide && r.height() <= kMaxSide) {
            out.image = blank(r);
            out.origin = r.topLeft();
            if (out.image.isNull())
                return out;
            QPainter p(&out.image);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.translate(-r.topLeft());
            for (const FillRegion *f : std::as_const(fills))
                p.fillPath(t.toStage.map(f->path), palettes.colorOf(f->color));
        }
        return out;
    }

    const BitmapCanvas &now = after.bitmap, &was = before.bitmap;
    if (now.isNull() || (now.image.cacheKey() == was.image.cacheKey() && now.origin == was.origin))
        return out;
    // Where the old pixels sit inside the new ones.
    const QPoint shift = was.isNull()
        ? QPoint()
        : ((was.origin - now.origin) / now.scale).toPoint();
    QImage diff(now.image.size(), QImage::Format_ARGB32_Premultiplied);
    if (diff.isNull())
        return out;
    diff.fill(Qt::transparent);
    int l = diff.width(), r = -1, top = diff.height(), bottom = -1;
    for (int y = 0; y < diff.height(); ++y) {
        const QRgb *a = reinterpret_cast<const QRgb *>(now.image.constScanLine(y));
        const int oy = y - shift.y();
        const QRgb *b = !was.isNull() && oy >= 0 && oy < was.image.height()
            ? reinterpret_cast<const QRgb *>(was.image.constScanLine(oy))
            : nullptr;
        QRgb *d = reinterpret_cast<QRgb *>(diff.scanLine(y));
        for (int x = 0; x < diff.width(); ++x) {
            const int ox = x - shift.x();
            const QRgb old = b && ox >= 0 && ox < was.image.width() ? b[ox] : 0;
            if (a[x] == old)
                continue;
            d[x] = qAlpha(a[x]) ? a[x] : old; // Erased pixels show what goes
            l = std::min(l, x);
            r = std::max(r, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    if (r < l)
        return out;
    const QImage cut = diff.copy(QRect(QPoint(l, top), QPoint(r, bottom)));
    const QRectF local(now.origin + QPointF(l, top) * now.scale, QSizeF(cut.size()) * now.scale);
    const QRect box = t.toStage.mapRect(local).toAlignedRect();
    if (box.width() <= 0 || box.height() <= 0 || box.width() > kMaxSide || box.height() > kMaxSide)
        return out;
    out.image = blank(box);
    out.origin = box.topLeft();
    if (out.image.isNull())
        return out;
    QPainter p(&out.image);
    p.translate(-box.topLeft());
    p.setTransform(t.toStage, true);
    p.drawImage(local, cut);
    return out;
}

} // namespace

FillPreview::FillPreview(QObject *parent)
    : QObject(parent)
{
    m_wait.setSingleShot(true);
    m_wait.setInterval(90);
    connect(&m_wait, &QTimer::timeout, this, &FillPreview::start);
}

void FillPreview::request(Document *doc, const QPointF &stage, fillops::Refer refer,
    const fillops::ItemOp &op, std::shared_ptr<QVector<QLineF>> lines, bool dragging)
{
    if (!doc) {
        clear();
        return;
    }
    // Still over the area that is shown: nothing to do.
    if (!dragging && !m_image.isNull() && m_serial == doc->editSerial()) {
        const QPoint px = (stage - m_origin).toPoint();
        if (m_image.rect().contains(px) && qAlpha(m_image.pixel(px)))
            return;
    }
    if (!dragging && !m_image.isNull()) {
        m_image = QImage();
        emit changed();
    }
    m_doc = doc;
    m_at = stage;
    m_refer = refer;
    m_op = op;
    ++m_generation;
    if (!dragging || !m_dragging)
        ++m_dragEpoch;
    m_dragging = dragging;
    m_lines = lines;
    m_wait.setInterval(dragging ? 16 : 90);
    if (!dragging || !m_wait.isActive())
        m_wait.start();
}

void FillPreview::clear()
{
    ++m_generation;
    ++m_dragEpoch;
    m_dragging = false;
    m_wait.stop();
    m_helpers.clear();
    if (m_image.isNull())
        return;
    m_image = QImage();
    emit changed();
}

void FillPreview::start()
{
    if (!m_doc || m_doc->editingMask())
        return;
    if (m_running) {
        m_wait.start(); // One at a time
        return;
    }
    QString why;
    const auto targets = fillops::rangeTargets(
        *m_doc, fillops::ApplyTo::Current, m_refer != fillops::Refer::Editing, &why);
    if (targets.isEmpty())
        return;
    auto job = fillops::prepareFill(*m_doc, targets, m_refer, QString());
    m_serial = job->editSerial;
    const quint64 generation = m_generation;
    const fillops::ItemOp op = m_op;
    m_running = true;
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this,
        [this, watcher, generation, epoch = m_dragEpoch, lines = m_lines]() {
            watcher->deleteLater();
            m_running = false;
            if (generation != m_generation && (!m_dragging || epoch != m_dragEpoch))
                return;
            const Result r = watcher->result();
            m_helpers = lines ? *lines : QVector<QLineF>();
            m_image = r.image;
            m_origin = r.origin;
            emit changed();
        });
    watcher->setFuture(QtConcurrent::run([job, op]() {
        const fillops::FillOutcome outcome = fillops::runPrepared(*job, op);
        if (outcome.changed.isEmpty())
            return Result();
        const fillops::TargetInfo &t = job->targets[outcome.changed.first()];
        Drawing before = job->drawings[outcome.changed.first()];
        Drawing after = outcome.drawings.first();
        // Fills may land on another art layer than the current one (Colour).
        if (t.subLayer)
            return difference(before.subArt[t.subLayer], after.subArt[t.subLayer], t,
                job->ctx.palettes);
        for (int i = 0; i < kArtLayerCount; ++i) {
            Result r = difference(before.layer(ArtLayer(i)), after.layer(ArtLayer(i)), t,
                job->ctx.palettes);
            if (!r.image.isNull())
                return r;
        }
        return Result();
    }));
}

} // namespace wp
