#include "tools/inkpaint/AutoColour.h"

#include "geom/ShapeInbetween.h"
#include "geom/StrokeGeometry.h"
#include "render/Renderer.h"
#include "tools/inkpaint/PaintOps.h"

#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QPointer>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace wp::autocolour {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::AutoColour", s);
}

bool isKeyLike(DrawingMark m)
{
    return m == DrawingMark::Key || m == DrawingMark::Breakdown;
}

// Drawing names in order of first appearance in the exposure.
QStringList sequence(const Layer &layer)
{
    QStringList seq;
    for (const QString &n : layer.exposure)
        if (!n.isEmpty() && !seq.contains(n) && layer.findDrawing(n))
            seq << n;
    return seq;
}

struct KeyInfo {
    std::shared_ptr<Drawing> prev, next;
    int prevDist = 0, nextDist = 0;
};

struct Shared {
    QMutex mutex;
    int filled = 0, left = 0, drawings = 0, skipped = 0;
    QStringList notes;
};

constexpr int kMaxRaster = 2048;

// One closed unpainted region found in the in-between.
struct Region {
    int count = 0;
    int painted = 0;
    bool open = false; // Touches the border of the raster
    int bestDist = -1;
    int bestIdx = -1;
};

} // namespace

bool inbetweenKeys(const Layer &layer, const QString &name, QString *prevKey, QString *nextKey)
{
    const Drawing *d = layer.findDrawing(name);
    if (!d || isKeyLike(d->mark))
        return false;
    const QStringList seq = sequence(layer);
    const int i = int(seq.indexOf(name));
    if (i < 0)
        return false;
    // Beside one that is marked as an in-between, whatever is none is a key: few
    // mark their keys as well.
    const bool marked = d->mark == DrawingMark::InBetween;
    const auto isKey = [&](const QString &other) {
        const Drawing *k = layer.findDrawing(other);
        return k && (isKeyLike(k->mark) || (marked && k->mark != DrawingMark::InBetween));
    };
    QString prev, next;
    for (int j = i - 1; j >= 0 && prev.isEmpty(); --j)
        if (isKey(seq[j]))
            prev = seq[j];
    for (int j = i + 1; j < seq.size() && next.isEmpty(); ++j)
        if (isKey(seq[j]))
            next = seq[j];
    if (!(marked || (!prev.isEmpty() && !next.isEmpty())))
        return false;
    if (prevKey)
        *prevKey = prev;
    if (nextKey)
        *nextKey = next;
    return true;
}

std::optional<KeyColour> sampleKeyPaint(
    const Drawing &key, const PaletteList &palettes, const QPointF &local)
{
    const ArtContent &art = key.layer(ArtLayer::Colour);
    for (qsizetype i = art.fills.size() - 1; i >= 0; --i) {
        if (art.fills[i].path.contains(local)) {
            KeyColour k;
            k.id = art.fills[i].color;
            k.colour = palettes.colorOf(k.id);
            return k;
        }
    }
    const BitmapCanvas &bm = art.bitmap;
    if (!bm.isNull() && bm.scale > 0) {
        const QPointF px = bm.toPixel(local);
        const int x = int(std::floor(px.x())), y = int(std::floor(px.y()));
        if (x >= 0 && y >= 0 && x < bm.width() && y < bm.height()) {
            const QImage &img = bm.image();
            QRgb p = 0;
            if (img.format() == QImage::Format_ARGB32_Premultiplied
                || img.format() == QImage::Format_ARGB32)
                p = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
            else
                p = img.pixel(x, y);
            if (img.format() != QImage::Format_ARGB32)
                p = qUnpremultiply(p);
            if (qAlpha(p) >= 128) {
                KeyColour k;
                k.colour = QColor(qRed(p), qGreen(p), qBlue(p));
                k.id = palettes.findColor(k.colour);
                return k;
            }
        }
    }
    return std::nullopt;
}

namespace {

// Where a spot of an in-between is in a key: a shape that moves takes its paint
// along. Lines tell it best; for painted ones the whole drawing is compared.
class Moved {
public:
    Moved(const Drawing &from, const Drawing &to)
    {
        // Only lines: paint is what is missing.
        Drawing a, b;
        a.layer(ArtLayer::Line).strokes = from.layer(ArtLayer::Line).strokes;
        b.layer(ArtLayer::Line).strokes = to.layer(ArtLayer::Line).strokes;
        m_places = geom::partners(a, b, geom::pairShapes(a, b), 16);
        if (m_places.isEmpty()) {
            const QRectF was = inkBox(from.layer(ArtLayer::Line).bitmap), is = inkBox(to.layer(ArtLayer::Line).bitmap);
            if (!was.isEmpty() && !is.isEmpty() && std::abs(was.width() - is.width()) < 0.15 * was.width()
                && std::abs(was.height() - is.height()) < 0.15 * was.height())
                m_places.append({ was.center(), is.center() });
        }
    }

    QPointF map(const QPointF &p) const
    {
        QPointF sum;
        double weights = 0;
        for (const auto &[at, there] : m_places) {
            const QPointF d = p - at;
            const double far = QPointF::dotProduct(d, d) + 1;
            const double w = 1 / (far * far); // The lines around the spot decide
            sum += (there - at) * w;
            weights += w;
        }
        return weights > 0 ? p + sum / weights : p;
    }

private:
    // Where something is drawn: a bitmap is usually larger.
    static QRectF inkBox(const BitmapCanvas &b)
    {
        if (b.isNull() || b.image().format() != QImage::Format_ARGB32_Premultiplied)
            return {};
        const QImage &image = b.image();
        int left = image.width(), right = -1, top = image.height(), bottom = -1;
        for (int y = 0; y < image.height(); ++y) {
            const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            int first = 0, last = image.width() - 1;
            while (first <= last && qAlpha(line[first]) < 90)
                ++first;
            if (first > last)
                continue;
            while (qAlpha(line[last]) < 90)
                --last;
            left = std::min(left, first);
            right = std::max(right, last);
            top = std::min(top, y);
            bottom = y;
        }
        if (right < left)
            return {};
        return QRectF(b.toLocal({ double(left), double(top) }), b.toLocal({ double(right + 1), double(bottom + 1) }));
    }

    QVector<std::pair<QPointF, QPointF>> m_places;
};

// Paints one drawing; returns the regions filled / left.
void colourDrawing(Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c,
    const KeyInfo &keys, int &filled, int &left, QStringList &leftWhy)
{
    // The raster covers the lines and paint of the in-between.
    QRectF area;
    for (ArtLayer a : { ArtLayer::Line, ArtLayer::Colour }) {
        const QRectF b = d.layer(a).bounds();
        if (!b.isNull())
            area = area.isNull() ? b : area.united(b);
    }
    if (area.isNull() || !std::isfinite(area.width()) || !std::isfinite(area.height()))
        return;
    area = area.adjusted(-4, -4, 4, 4);
    const double s = std::max(1.0, std::ceil(std::max(area.width(), area.height()) / kMaxRaster));
    const int W = int(std::ceil(area.width() / s));
    const int H = int(std::ceil(area.height() / s));
    if (W < 3 || H < 3)
        return;
    const QTransform toPx = QTransform::fromTranslate(-area.left(), -area.top())
        * QTransform::fromScale(1.0 / s, 1.0 / s);

    // Lines (visible and invisible strokes, line bitmap) and existing paint.
    QImage ink(W, H, QImage::Format_ARGB32_Premultiplied);
    QImage paint(W, H, QImage::Format_ARGB32_Premultiplied);
    if (ink.isNull() || paint.isNull())
        return;
    ink.fill(0);
    paint.fill(0);
    {
        QPainter p(&ink);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setTransform(toPx);
        for (ArtLayer a : { ArtLayer::Line, ArtLayer::Colour }) {
            const ArtContent &art = d.layer(a);
            if (a == ArtLayer::Line && !art.bitmap.isNull())
                p.drawImage(art.bitmap.bounds(), art.bitmap.image());
            for (const VectorStroke &st : art.strokes) {
                if (st.type == StrokeType::Invisible) {
                    QPen pen(Qt::black, 2.0 * s);
                    p.setPen(pen);
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(geom::centerlinePath(st.points, st.closed, st.smooth));
                } else {
                    p.setPen(Qt::NoPen);
                    p.setBrush(Qt::black);
                    p.drawPath(geom::strokeOutline(st));
                }
            }
        }
    }
    {
        QPainter p(&paint);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setTransform(toPx);
        DrawingStyle style;
        style.skipStrokes = true;
        Renderer::drawArt(p, d.layer(ArtLayer::Colour), c.palettes, style);
    }

    const size_t n = size_t(W) * size_t(H);
    std::vector<unsigned char> block(n), painted(n);
    for (int y = 0; y < H; ++y) {
        const QRgb *ir = reinterpret_cast<const QRgb *>(ink.constScanLine(y));
        const QRgb *pr = reinterpret_cast<const QRgb *>(paint.constScanLine(y));
        for (int x = 0; x < W; ++x) {
            block[size_t(y) * W + x] = qAlpha(ir[x]) >= 90;
            painted[size_t(y) * W + x] = qAlpha(pr[x]) >= 128;
        }
    }
    // Manhattan distance to the nearest line or border, for the deepest point.
    std::vector<int> dist(n);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t i = size_t(y) * W + x;
            int v = (block[i] || x == 0 || y == 0 || x == W - 1 || y == H - 1) ? 0 : 1 << 20;
            if (x > 0)
                v = std::min(v, dist[i - 1] + 1);
            if (y > 0)
                v = std::min(v, dist[i - W] + 1);
            dist[i] = v;
        }
    for (int y = H - 1; y >= 0; --y)
        for (int x = W - 1; x >= 0; --x) {
            const size_t i = size_t(y) * W + x;
            int v = dist[i];
            if (x + 1 < W)
                v = std::min(v, dist[i + 1] + 1);
            if (y + 1 < H)
                v = std::min(v, dist[i + W] + 1);
            dist[i] = v;
        }

    // Closed regions: connected non-line pixels that do not reach the border.
    std::vector<int> label(n, -1);
    std::vector<Region> regions;
    std::vector<int> stack;
    for (int sy = 0; sy < H; ++sy)
        for (int sx = 0; sx < W; ++sx) {
            const size_t si = size_t(sy) * W + sx;
            if (block[si] || label[si] >= 0)
                continue;
            Region r;
            const int id = int(regions.size());
            stack.clear();
            stack.push_back(int(si));
            label[si] = id;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                const int x = i % W, y = i / W;
                ++r.count;
                r.painted += painted[size_t(i)];
                if (x == 0 || y == 0 || x == W - 1 || y == H - 1)
                    r.open = true;
                if (dist[size_t(i)] > r.bestDist) {
                    r.bestDist = dist[size_t(i)];
                    r.bestIdx = i;
                }
                const int nb[4] = { x > 0 ? i - 1 : -1, x + 1 < W ? i + 1 : -1, y > 0 ? i - W : -1,
                    y + 1 < H ? i + W : -1 };
                for (int j : nb)
                    if (j >= 0 && !block[size_t(j)] && label[size_t(j)] < 0) {
                        label[size_t(j)] = id;
                        stack.push_back(j);
                    }
            }
            regions.push_back(r);
        }

    // Sample the keys: nearer one first, then the other.
    std::vector<std::optional<KeyColour>> colour(regions.size());
    const std::shared_ptr<Drawing> order[2]
        = { keys.prevDist <= keys.nextDist || !keys.next ? keys.prev : keys.next,
              keys.prevDist <= keys.nextDist || !keys.next ? keys.next : keys.prev };
    const bool any = std::any_of(regions.begin(), regions.end(),
        [](const Region &r) { return !r.open && r.count >= 6 && r.painted * 2 < r.count; });
    std::optional<Moved> moved[2];
    for (int i = 0; any && i < 2; ++i)
        if (order[i])
            moved[i].emplace(d, *order[i]);
    for (size_t k = 0; k < regions.size(); ++k) {
        const Region &r = regions[k];
        if (r.open || r.count < 6 || r.painted * 2 >= r.count)
            continue;
        const QPointF centre((r.bestIdx % W + 0.5) * s + area.left(),
            (r.bestIdx / W + 0.5) * s + area.top());
        static const QPointF offsets[5] = { { 0, 0 }, { 3, 0 }, { -3, 0 }, { 0, 3 }, { 0, -3 } };
        // Where the lines around it have come from, in either key; then the same spot.
        for (const bool along : { true, false })
            for (int i = 0; i < 2; ++i) {
                if (!order[i] || colour[k])
                    continue;
                const QPointF there = along ? moved[i]->map(centre) : centre;
                for (const QPointF &o : offsets)
                    if (auto kc = sampleKeyPaint(*order[i], c.palettes, there + o * s)) {
                        colour[k] = kc;
                        break;
                    }
            }
    }

    const ArtMode mode = t.artModes[size_t(int(ArtLayer::Colour))];
    QImage fill;
    std::vector<unsigned char> done;
    if (mode == ArtMode::Bitmap) {
        fill = QImage(W, H, QImage::Format_ARGB32_Premultiplied);
        fill.fill(0);
        done.assign(n, 0);
    }
    int regionNo = 0;
    for (size_t k = 0; k < regions.size(); ++k) {
        const Region &r = regions[k];
        if (r.open || r.count < 6 || r.painted * 2 >= r.count)
            continue;
        ++regionNo;
        if (!colour[k]) {
            ++left;
            leftWhy << tr("no paint under it in the key");
            continue;
        }
        if (mode == ArtMode::Vector) {
            if (!colour[k]->id) {
                ++left;
                leftWhy << tr("its colour is not in the palette");
                continue;
            }
            paintops::Params params;
            params.mode = paintops::PaintMode::PaintUnpainted;
            params.color = colour[k]->id;
            const QPointF at((r.bestIdx % W + 0.5) * s + area.left(),
                (r.bestIdx / W + 0.5) * s + area.top());
            const paintops::Result res
                = paintops::paintPoint(d, ArtLayer::Line, c.palettes, at, params);
            if (res.changes() > 0) {
                ++filled;
            } else {
                ++left;
                leftWhy << (res.error.isEmpty() ? tr("the region is not closed") : res.error);
            }
            continue;
        }
        ++filled;
        const QRgb px = qPremultiply(colour[k]->colour.rgba());
        for (size_t i = 0; i < n; ++i)
            if (label[i] == int(k)) {
                reinterpret_cast<QRgb *>(fill.bits())[i] = px;
                done[i] = 1;
            }
    }
    if (mode == ArtMode::Bitmap && filled > 0) {
        // Tuck the paint two pixels under the lines.
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<std::pair<size_t, QRgb>> grow;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const size_t i = size_t(y) * W + x;
                    if (done[i] || !block[i] || painted[i])
                        continue;
                    const int nb[4] = { x > 0 ? int(i) - 1 : -1, x + 1 < W ? int(i) + 1 : -1,
                        y > 0 ? int(i) - W : -1, y + 1 < H ? int(i) + W : -1 };
                    for (int j : nb)
                        if (j >= 0 && done[size_t(j)]) {
                            grow.emplace_back(i, reinterpret_cast<const QRgb *>(fill.constBits())[j]);
                            break;
                        }
                }
            for (const auto &g : grow) {
                reinterpret_cast<QRgb *>(fill.bits())[g.first] = g.second;
                done[g.first] = 1;
            }
        }
        BitmapCanvas &bm = d.layer(ArtLayer::Colour).bitmap;
        if (bm.isNull()) {
            bm.setImage(QImage(W, H, QImage::Format_ARGB32_Premultiplied));
            bm.edit().fill(0);
            bm.origin = area.topLeft();
            bm.scale = s;
        } else if (!bm.ensureCovers(QRectF(area.topLeft(), QSizeF(W * s, H * s)))) {
            // Nothing was painted: the regions found count as left.
            left += filled;
            for (int i = 0; i < filled; ++i)
                leftWhy << tr("the colour layer cannot grow to hold the paint");
            filled = 0;
            return;
        }
        QPainter p(&bm.edit());
        p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        const QRectF dest((area.topLeft() - bm.origin) / bm.scale,
            QSizeF(W * s / bm.scale, H * s / bm.scale));
        p.drawImage(dest, fill);
    }
    Q_UNUSED(regionNo);
}

fillops::ItemOp autoOp(const std::shared_ptr<QHash<QString, KeyInfo>> &keys,
    const std::shared_ptr<Shared> &sh)
{
    return [keys, sh](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &c) {
        paintops::Result r;
        const auto it = keys->constFind(QString::number(t.layer) + QLatin1Char('/') + d.name);
        if (it == keys->cend()) {
            QMutexLocker lock(&sh->mutex);
            ++sh->skipped;
            r.error = tr("This drawing is not an in-between with a key to copy from.");
            return r;
        }
        int filled = 0, left = 0;
        QStringList why;
        colourDrawing(d, t, c, *it, filled, left, why);
        {
            QMutexLocker lock(&sh->mutex);
            sh->filled += filled;
            sh->left += left;
            if (filled)
                ++sh->drawings;
            if (filled || left) {
                QString note = tr("%1: %2 filled, %3 left").arg(d.name).arg(filled).arg(left);
                if (!why.isEmpty()) {
                    why.removeDuplicates();
                    note += QStringLiteral(" (") + why.join(QStringLiteral("; "))
                        + QStringLiteral(")");
                }
                sh->notes << note;
            }
        }
        if (filled > 0)
            r.created = filled;
        else
            r.error = left ? tr("Nothing could be filled.") : tr("No unpainted closed regions.");
        return r;
    };
}

// GUI thread: the key drawings of every target.
QVector<fillops::TargetInfo> inbetweenTargets(Document &doc, fillops::ApplyTo to,
    const std::shared_ptr<QHash<QString, KeyInfo>> &keys, QString *why)
{
    const QVector<fillops::TargetInfo> all = fillops::rangeTargets(doc, to, false, why);
    QVector<fillops::TargetInfo> out;
    for (const fillops::TargetInfo &t : all) {
        const Layer *l = doc.layer(t.layer);
        if (!l)
            continue;
        QString prev, next;
        if (!inbetweenKeys(*l, t.name, &prev, &next) || (prev.isEmpty() && next.isEmpty()))
            continue;
        const QStringList seq = sequence(*l);
        const int i = int(seq.indexOf(t.name));
        KeyInfo k;
        if (!prev.isEmpty()) {
            k.prev = std::make_shared<Drawing>(*l->findDrawing(prev));
            fillops::detachDrawingPaths(*k.prev);
            k.prevDist = i - int(seq.indexOf(prev));
        }
        if (!next.isEmpty()) {
            k.next = std::make_shared<Drawing>(*l->findDrawing(next));
            fillops::detachDrawingPaths(*k.next);
            k.nextDist = int(seq.indexOf(next)) - i;
        }
        keys->insert(QString::number(t.layer) + QLatin1Char('/') + t.name, k);
        out.push_back(t);
    }
    if (out.isEmpty() && why && why->isEmpty())
        *why = tr("There are no in-between drawings with a key to copy the colours from.");
    return out;
}

Report makeReport(bool ok, const QString &why, const std::shared_ptr<Shared> &sh)
{
    Report r;
    QMutexLocker lock(&sh->mutex);
    r.applied = ok;
    r.drawings = sh->drawings;
    r.filled = sh->filled;
    r.left = sh->left;
    r.skippedDrawings = sh->skipped;
    r.notes = sh->notes;
    r.message = ok ? tr("Painted %1 region(s) in %2 drawing(s); %3 region(s) left unpainted.")
                         .arg(r.filled)
                         .arg(r.drawings)
                         .arg(r.left)
                   : why;
    return r;
}

} // namespace

Report autoColour(Document &doc, fillops::ApplyTo to)
{
    auto keys = std::make_shared<QHash<QString, KeyInfo>>();
    auto sh = std::make_shared<Shared>();
    QString why;
    const QVector<fillops::TargetInfo> targets = inbetweenTargets(doc, to, keys, &why);
    if (targets.isEmpty()) {
        Report r;
        r.message = why;
        return r;
    }
    const bool ok = fillops::runFillSync(doc, targets, fillops::Refer::Editing,
        tr("Auto-Colour In-Betweens"), autoOp(keys, sh), nullptr, &why);
    return makeReport(ok, why, sh);
}

bool autoColourAsync(Document &doc, fillops::ApplyTo to, const DoneFn &done)
{
    QPointer<Document> docPtr(&doc);
    return fillops::AsyncQueue::instance().submit([docPtr, to, done]() -> fillops::AsyncQueue::Work {
        if (!docPtr)
            return {};
        auto keys = std::make_shared<QHash<QString, KeyInfo>>();
        auto sh = std::make_shared<Shared>();
        QString why;
        const QVector<fillops::TargetInfo> targets = inbetweenTargets(*docPtr, to, keys, &why);
        if (targets.isEmpty()) {
            Report r;
            r.message = why;
            if (done)
                done(r);
            return {};
        }
        return fillops::makeFillWork(*docPtr, targets, fillops::Refer::Editing,
            tr("Auto-Colour In-Betweens"), autoOp(keys, sh),
            [done, sh](bool ok, const fillops::FillOutcome &, const QString &w) {
                if (done)
                    done(makeReport(ok, w, sh));
            });
    });
}

} // namespace wp::autocolour
