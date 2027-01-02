#include "tools/scan/ScanOps.h"

#include "app/CelRangeOps.h"
#include "tools/drawing/TraceLines.h"
#include "tools/inkpaint/CleanUpOps.h"

#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QPointer>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

namespace wp::scan {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Scan", s);
}

int lumaOf(QRgb u)
{
    return (299 * qRed(u) + 587 * qGreen(u) + 114 * qBlue(u) + 500) / 1000;
}

// Largest image the operations take on (pixels); bigger inputs are refused.
constexpr qint64 kMaxPixels = qint64(1) << 28;

bool usable(const QImage &img)
{
    return !img.isNull() && qint64(img.width()) * img.height() <= kMaxPixels;
}

} // namespace

// ---- Peg holes ---------------------------------------------------------------------------

namespace {

struct Blob {
    int area = 0;
    int minX = 0, maxX = 0, minY = 0, maxY = 0;
    double sumX = 0, sumY = 0;
    int w() const { return maxX - minX + 1; }
    int h() const { return maxY - minY + 1; }
    QPointF centre() const { return QPointF(sumX / area, sumY / area); }
};

bool isHolePixel(QRgb premul, const PegOptions &o)
{
    const int a = qAlpha(premul);
    if (a < 128)
        return o.look == HoleLook::Transparent;
    if (o.look == HoleLook::Transparent)
        return false;
    const int l = lumaOf(qUnpremultiply(premul));
    return o.look == HoleLook::Dark ? l < o.darkThreshold : l > 245;
}

double pointLineDistance(const QPointF &p, const QPointF &a, const QPointF &b)
{
    const QPointF d = b - a;
    const double len = std::hypot(d.x(), d.y());
    if (len < 1e-9)
        return std::hypot(p.x() - a.x(), p.y() - a.y());
    return std::abs(d.x() * (p.y() - a.y()) - d.y() * (p.x() - a.x())) / len;
}

} // namespace

PegDetection detectPegHoles(const QImage &imageIn, const PegOptions &o)
{
    PegDetection res;
    if (!usable(imageIn)) {
        res.error = tr("The drawing has no usable bitmap.");
        return res;
    }
    const QImage image = imageIn.format() == QImage::Format_ARGB32_Premultiplied
        ? imageIn
        : imageIn.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int bandH = std::clamp(int(std::lround(image.height() * o.bandFraction)), 3, image.height());
    const int bandTop = o.edge == PegEdge::Top ? 0 : image.height() - bandH;
    const int w = image.width();
    const qint64 count = qint64(w) * bandH;
    std::vector<unsigned char> hole(size_t(count), 0);
    for (int y = 0; y < bandH; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(bandTop + y));
        for (int x = 0; x < w; ++x)
            hole[size_t(y) * size_t(w) + size_t(x)] = isHolePixel(row[x], o) ? 1 : 0;
    }

    // Connected blobs (8-connected) inside the band.
    constexpr int kMaxBlobs = 4096;
    std::vector<Blob> blobs;
    std::vector<unsigned char> seen(size_t(count), 0);
    std::vector<int64_t> stack;
    for (int sy = 0; sy < bandH && int(blobs.size()) < kMaxBlobs; ++sy)
        for (int sx = 0; sx < w && int(blobs.size()) < kMaxBlobs; ++sx) {
            const size_t si = size_t(sy) * size_t(w) + size_t(sx);
            if (seen[si] || !hole[si])
                continue;
            Blob b;
            b.minX = b.maxX = sx;
            b.minY = b.maxY = sy;
            stack.clear();
            stack.push_back(int64_t(si));
            seen[si] = 1;
            while (!stack.empty()) {
                const int64_t idx = stack.back();
                stack.pop_back();
                const int x = int(idx % w), y = int(idx / w);
                ++b.area;
                b.sumX += x + 0.5;
                b.sumY += y + 0.5;
                b.minX = std::min(b.minX, x);
                b.maxX = std::max(b.maxX, x);
                b.minY = std::min(b.minY, y);
                b.maxY = std::max(b.maxY, y);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= w || ny >= bandH)
                            continue;
                        const size_t ni = size_t(ny) * size_t(w) + size_t(nx);
                        if (seen[ni] || !hole[ni])
                            continue;
                        seen[ni] = 1;
                        stack.push_back(int64_t(ni));
                    }
            }
            blobs.push_back(b);
        }

    // Keep the blobs shaped like a hole: size range, aspect, fill ratio, and
    // not touching the edge of the band (a cut-off blob is no hole).
    const bool acme = o.shape == PegShape::Acme;
    struct Cand {
        QPointF pos; // Image pixel coordinates
        double size;
    };
    std::vector<Cand> cands;
    for (const Blob &b : blobs) {
        if (b.minX <= 0 || b.maxX >= w - 1 || b.minY <= 0 || b.maxY >= bandH - 1)
            continue;
        if (b.w() < o.minSize || b.h() < o.minSize || b.w() > o.maxSize * (acme ? 2 : 1)
            || b.h() > o.maxSize)
            continue;
        const double aspect = double(b.w()) / b.h();
        if (acme ? (aspect < 0.5 || aspect > 3.0) : (aspect < 0.7 || aspect > 1.43))
            continue;
        const double fill = double(b.area) / (double(b.w()) * b.h());
        if (fill < (acme ? 0.7 : 0.62) || fill > 1.0)
            continue;
        const QPointF c = b.centre();
        cands.push_back({ QPointF(c.x(), c.y() + bandTop), std::sqrt(double(b.area)) });
    }
    std::sort(cands.begin(), cands.end(),
        [](const Cand &a, const Cand &b) { return a.pos.x() < b.pos.x(); });
    // Cap the combinations tried (hostile images with hundreds of specks).
    if (cands.size() > 28)
        cands.resize(28);

    const size_t n = cands.size();
    double bestScore = 1e9;
    std::vector<size_t> best;
    auto sizeVar = [&](std::initializer_list<size_t> ids) {
        double lo = 1e18, hi = 0;
        for (size_t i : ids) {
            lo = std::min(lo, cands[i].size);
            hi = std::max(hi, cands[i].size);
        }
        return (hi - lo) / std::max(hi, 1.0);
    };
    if (o.layout == PegLayout::ThreeHole) {
        for (size_t i = 0; i < n; ++i)
            for (size_t j = i + 1; j < n; ++j)
                for (size_t k = j + 1; k < n; ++k) {
                    const double d1 = QLineF(cands[i].pos, cands[j].pos).length();
                    const double d2 = QLineF(cands[j].pos, cands[k].pos).length();
                    const double span = d1 + d2;
                    const double avg = (cands[i].size + cands[j].size + cands[k].size) / 3.0;
                    if (span < 3.0 * avg * 2.0)
                        continue;
                    const double score = std::abs(d1 - d2) / span
                        + pointLineDistance(cands[j].pos, cands[i].pos, cands[k].pos) / span
                        + sizeVar({ i, j, k });
                    if (score < bestScore) {
                        bestScore = score;
                        best = { i, j, k };
                    }
                }
    } else {
        for (size_t i = 0; i < n; ++i)
            for (size_t j = i + 1; j < n; ++j) {
                const double dx = cands[j].pos.x() - cands[i].pos.x();
                const double dy = cands[j].pos.y() - cands[i].pos.y();
                const double avg = (cands[i].size + cands[j].size) / 2.0;
                if (dx < 3.0 * avg * 2.0)
                    continue;
                const double score = std::abs(dy) / dx + sizeVar({ i, j });
                if (score < bestScore) {
                    bestScore = score;
                    best = { i, j };
                }
            }
    }
    if (best.empty() || bestScore > 0.3) {
        res.error = tr("No peg holes were found at the paper edge.");
        return res;
    }
    for (size_t i : best)
        res.holes.push_back(cands[i].pos);
    const QPointF a = res.holes.first(), b = res.holes.last();
    res.centre = (a + b) / 2.0;
    res.angleDeg = std::atan2(b.y() - a.y(), b.x() - a.x()) * 180.0 / std::numbers::pi;
    res.found = true;
    return res;
}

namespace {

// Moves `from` to `to`, turning by `turnDeg` about it (point mapping order:
// translate to the origin, rotate, translate to the target).
QTransform alignMatrix(const QPointF &from, double turnDeg, const QPointF &to)
{
    QTransform rot;
    if (turnDeg != 0.0)
        rot.rotate(turnDeg);
    return QTransform::fromTranslate(-from.x(), -from.y()) * rot
        * QTransform::fromTranslate(to.x(), to.y());
}

} // namespace

QTransform pegAlignTransform(const PegDetection &d, const QPointF &reference, double referenceAngle)
{
    double turn = referenceAngle - d.angleDeg;
    if (std::abs(turn) < 0.02)
        turn = 0.0; // Keeps the pixels of a drawing that is already level
    return alignMatrix(d.centre, turn, reference);
}

QImage pegPreview(const QImage &image, const PegOptions &o, const PegDetection &d,
    const std::optional<QPointF> &referencePx)
{
    QImage out = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (out.isNull())
        return out;
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    const int bandH = int(std::lround(out.height() * o.bandFraction));
    const int top = o.edge == PegEdge::Top ? 0 : out.height() - bandH;
    p.setPen(QPen(QColor(0, 160, 255), 2, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRect(0, top, out.width() - 1, std::max(1, bandH - 1)));
    if (d.found) {
        p.setPen(QPen(QColor(255, 0, 90), 3));
        const double r = std::max(6, o.minSize);
        for (const QPointF &h : d.holes) {
            p.drawEllipse(h, r, r);
            p.drawLine(h - QPointF(r, 0), h + QPointF(r, 0));
            p.drawLine(h - QPointF(0, r), h + QPointF(0, r));
        }
        p.setPen(QPen(QColor(255, 200, 0), 2));
        p.drawLine(d.holes.first(), d.holes.last());
    }
    if (referencePx) {
        p.setPen(QPen(QColor(0, 200, 90), 3));
        const double r = 14;
        p.drawLine(*referencePx - QPointF(r, 0), *referencePx + QPointF(r, 0));
        p.drawLine(*referencePx - QPointF(0, r), *referencePx + QPointF(0, r));
    }
    return out;
}

namespace {

const BitmapCanvas *currentBitmap(const Document &doc)
{
    const Drawing *d = doc.currentDrawing();
    if (!d)
        return nullptr;
    const Uid sub = doc.currentSubLayer();
    if (sub) {
        auto it = d->subArt.find(sub);
        return it == d->subArt.end() ? nullptr : &it->second.bitmap;
    }
    return &d->layer(doc.currentArtLayer()).bitmap;
}

// Shared state of an item op running on a worker.
struct Shared {
    QMutex mutex;
    QStringList skipped;
    int primary = 0;
};

ScanReport makeReport(bool ok, const fillops::FillOutcome &o, const QString &why,
    const std::shared_ptr<Shared> &sh, const QString &doneText)
{
    ScanReport r;
    r.applied = ok;
    r.done = int(o.changed.size());
    QMutexLocker lock(&sh->mutex);
    r.skippedNames = sh->skipped;
    r.skipped = int(sh->skipped.size());
    r.primary = sh->primary;
    r.message = ok ? doneText.arg(r.done) : why;
    if (ok && r.skipped)
        r.message += QStringLiteral(" ") + tr("%1 drawing(s) were left alone.").arg(r.skipped);
    return r;
}

// Scan operations always work on the whole drawing: lock alpha and the
// selection do not apply to them.
QVector<fillops::TargetInfo> wholeTargets(Document &doc, fillops::ApplyTo to, QString *why)
{
    QVector<fillops::TargetInfo> t = fillops::rangeTargets(doc, to, false, why);
    for (fillops::TargetInfo &i : t)
        i.wholeDrawing = true;
    return t;
}

ScanReport runItem(Document &doc, fillops::ApplyTo to, const QString &text,
    const fillops::ItemOp &op, const std::shared_ptr<Shared> &sh, const QString &doneText)
{
    QString why;
    const QVector<fillops::TargetInfo> targets = wholeTargets(doc, to, &why);
    if (targets.isEmpty()) {
        ScanReport r;
        r.message = why;
        return r;
    }
    fillops::FillOutcome outcome;
    const bool ok = fillops::runFillSync(
        doc, targets, fillops::Refer::Editing, text, op, &outcome, &why);
    return makeReport(ok, outcome, why, sh, doneText);
}

bool runItemAsync(Document &doc, fillops::ApplyTo to, const QString &text, const fillops::ItemOp &op,
    const std::shared_ptr<Shared> &sh, const QString &doneText, const DoneFn &done)
{
    QPointer<Document> docPtr(&doc);
    return fillops::AsyncQueue::instance().submit(
        [docPtr, to, text, op, sh, doneText, done]() -> fillops::AsyncQueue::Work {
            if (!docPtr)
                return {};
            QString why;
            const QVector<fillops::TargetInfo> targets
                = wholeTargets(*docPtr, to, &why);
            if (targets.isEmpty()) {
                ScanReport r;
                r.message = why;
                if (done)
                    done(r);
                return {};
            }
            return fillops::makeFillWork(*docPtr, targets, fillops::Refer::Editing, text, op,
                [done, sh, doneText](bool ok, const fillops::FillOutcome &o, const QString &w) {
                    if (done)
                        done(makeReport(ok, o, w, sh, doneText));
                });
        });
}

fillops::ItemOp pegOp(const PegAlignOptions &opt, const std::shared_ptr<Shared> &sh)
{
    return [opt, sh](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &) {
        paintops::Result r;
        BitmapCanvas &src = fillops::targetArt(d, t).bitmap;
        auto skip = [&](const QString &why) {
            QMutexLocker lock(&sh->mutex);
            sh->skipped << d.name;
            r.error = why;
            return r;
        };
        if (src.isNull())
            return skip(tr("This bitmap layer is empty."));
        const PegDetection det = detectPegHoles(src.image(), opt.peg);
        if (!det.found)
            return skip(det.error);
        const QPointF centreLocal = src.toLocal(det.centre);
        double turn = opt.referenceAngle - det.angleDeg;
        if (std::abs(turn) < 0.02)
            turn = 0.0;
        const QTransform m = alignMatrix(centreLocal, turn, opt.reference);
        auto move = [&m](ArtContent &a) {
            const QPointF origin = a.bitmap.origin;
            transformArt(a, m);
            // A pure move shares the pixels; give them their own identity so
            // the fill machinery sees the bitmap as changed.
            if (!a.bitmap.isNull() && a.bitmap.origin != origin)
                a.bitmap.edit().detach();
        };
        for (ArtContent &a : d.art)
            move(a);
        for (auto &kv : d.subArt)
            move(kv.second);
        d.pivot = m.map(d.pivot);
        r.recoloured = 1;
        return r;
    };
}

} // namespace

std::optional<PegDetection> detectCurrent(const Document &doc, const PegOptions &options)
{
    const BitmapCanvas *bm = currentBitmap(doc);
    if (!bm || bm->isNull())
        return std::nullopt;
    return detectPegHoles(bm->image(), options);
}

std::optional<QPointF> currentCentreLocal(const Document &doc, const PegOptions &options)
{
    const auto det = detectCurrent(doc, options);
    const BitmapCanvas *bm = currentBitmap(doc);
    if (!det || !det->found || !bm)
        return std::nullopt;
    return bm->toLocal(det->centre);
}

ScanReport alignPegHoles(Document &doc, fillops::ApplyTo to, const PegAlignOptions &options)
{
    auto sh = std::make_shared<Shared>();
    return runItem(doc, to, tr("Align Peg Holes"), pegOp(options, sh), sh,
        tr("Aligned %1 drawing(s) on the peg holes."));
}

bool alignPegHolesAsync(
    Document &doc, fillops::ApplyTo to, const PegAlignOptions &options, const DoneFn &done)
{
    auto sh = std::make_shared<Shared>();
    return runItemAsync(doc, to, tr("Align Peg Holes"), pegOp(options, sh), sh,
        tr("Aligned %1 drawing(s) on the peg holes."), done);
}

// ---- Scan clean-up ---------------------------------------------------------------------

namespace {

// Box blur of an 8-bit plane with an edge-clamped window of 2r+1.
void boxBlurPlane(std::vector<unsigned char> &plane, int w, int h, int r)
{
    if (r <= 0 || w <= 0 || h <= 0)
        return;
    std::vector<unsigned char> tmp(plane.size());
    const int win = 2 * r + 1;
    for (int y = 0; y < h; ++y) {
        const unsigned char *src = &plane[size_t(y) * size_t(w)];
        unsigned char *dst = &tmp[size_t(y) * size_t(w)];
        int sum = 0;
        for (int i = -r; i <= r; ++i)
            sum += src[std::clamp(i, 0, w - 1)];
        for (int x = 0; x < w; ++x) {
            dst[x] = (unsigned char)((sum + win / 2) / win);
            sum += src[std::min(x + r + 1, w - 1)] - src[std::max(x - r, 0)];
        }
    }
    for (int x = 0; x < w; ++x) {
        int sum = 0;
        for (int i = -r; i <= r; ++i)
            sum += tmp[size_t(std::clamp(i, 0, h - 1)) * size_t(w) + size_t(x)];
        for (int y = 0; y < h; ++y) {
            plane[size_t(y) * size_t(w) + size_t(x)] = (unsigned char)((sum + win / 2) / win);
            sum += tmp[size_t(std::min(y + r + 1, h - 1)) * size_t(w) + size_t(x)]
                - tmp[size_t(std::max(y - r, 0)) * size_t(w) + size_t(x)];
        }
    }
}

} // namespace

QImage cleanScan(const QImage &source, const CleanOptions &o)
{
    if (!usable(source))
        return {};
    const QImage src = source.convertToFormat(QImage::Format_ARGB32);
    const int w = src.width(), h = src.height();
    // Luminance over white paper.
    std::vector<unsigned char> luma(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(row[x]);
            const int l = lumaOf(row[x]);
            luma[size_t(y) * size_t(w) + size_t(x)] = (unsigned char)((l * a + 255 * (255 - a) + 127) / 255);
        }
    }
    if (o.sharpen > 0) {
        std::vector<unsigned char> blur = luma;
        boxBlurPlane(blur, w, h, std::clamp(o.sharpenRadius, 1, 20));
        const double amount = o.sharpen / 100.0;
        for (size_t i = 0; i < luma.size(); ++i) {
            const double v = luma[i] + amount * (double(luma[i]) - blur[i]);
            luma[i] = (unsigned char)std::clamp(int(std::lround(v)), 0, 255);
        }
    }
    const int black = std::clamp(o.blackPoint, 0, 254);
    const int white = std::clamp(o.whitePoint, black + 1, 255);
    const double gamma = std::pow(2.0, std::clamp(o.darkness, -100, 100) / 50.0);
    unsigned char lut[256];
    for (int l = 0; l < 256; ++l) {
        double v = std::clamp(double(l - black) / double(white - black), 0.0, 1.0);
        v = std::pow(v, gamma);
        lut[l] = (unsigned char)std::clamp(int(std::lround(v * 255.0)), 0, 255);
    }
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    if (out.isNull())
        return {};
    const QRgb fixed = o.lineColour.rgba();
    for (int y = 0; y < h; ++y) {
        const QRgb *in = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int v = lut[luma[size_t(y) * size_t(w) + size_t(x)]]; // 255 = paper
            const int srcA = qAlpha(in[x]);
            if (!o.removePaper) {
                dst[x] = qPremultiply(qRgba(v, v, v, srcA));
                continue;
            }
            int a = (255 - v) * srcA / 255;
            if (o.binarise) {
                const int s = std::max(0, o.softness);
                if (s == 0)
                    a = a >= o.threshold ? 255 : 0;
                else
                    a = std::clamp((a - (o.threshold - s)) * 255 / (2 * s), 0, 255);
            }
            if (!a) {
                dst[x] = 0;
                continue;
            }
            const QRgb c = o.keepColour ? in[x] : fixed;
            dst[x] = qPremultiply(qRgba(qRed(c), qGreen(c), qBlue(c), a));
        }
    }
    if (o.despeckle > 0 && o.removePaper) {
        // Scanner noise is faint; below this level it is not a line.
        constexpr int kNoiseFloor = 12;
        for (int y = 0; y < h; ++y) {
            QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
            for (int x = 0; x < w; ++x)
                if (qAlpha(dst[x]) < kNoiseFloor)
                    dst[x] = 0;
        }
        cleanup::removeDust(out, o.despeckle);
    }
    return out;
}

QVariantMap cleanOptionsToMap(const CleanOptions &o)
{
    QVariantMap m;
    m["removePaper"] = o.removePaper;
    m["blackPoint"] = o.blackPoint;
    m["whitePoint"] = o.whitePoint;
    m["darkness"] = o.darkness;
    m["sharpen"] = o.sharpen;
    m["sharpenRadius"] = o.sharpenRadius;
    m["despeckle"] = o.despeckle;
    m["binarise"] = o.binarise;
    m["threshold"] = o.threshold;
    m["softness"] = o.softness;
    m["keepColour"] = o.keepColour;
    m["lineColour"] = o.lineColour.name(QColor::HexRgb);
    m["toLineArt"] = o.toLineArt;
    return m;
}

CleanOptions cleanOptionsFromMap(const QVariantMap &m)
{
    CleanOptions o;
    o.removePaper = m.value("removePaper", o.removePaper).toBool();
    o.blackPoint = std::clamp(m.value("blackPoint", o.blackPoint).toInt(), 0, 254);
    o.whitePoint = std::clamp(m.value("whitePoint", o.whitePoint).toInt(), 1, 255);
    o.darkness = std::clamp(m.value("darkness", o.darkness).toInt(), -100, 100);
    o.sharpen = std::clamp(m.value("sharpen", o.sharpen).toInt(), 0, 500);
    o.sharpenRadius = std::clamp(m.value("sharpenRadius", o.sharpenRadius).toInt(), 1, 20);
    o.despeckle = std::clamp(m.value("despeckle", o.despeckle).toInt(), 0, 10000);
    o.binarise = m.value("binarise", o.binarise).toBool();
    o.threshold = std::clamp(m.value("threshold", o.threshold).toInt(), 1, 255);
    o.softness = std::clamp(m.value("softness", o.softness).toInt(), 0, 127);
    o.keepColour = m.value("keepColour", o.keepColour).toBool();
    const QColor c(m.value("lineColour", o.lineColour.name()).toString());
    if (c.isValid())
        o.lineColour = c;
    o.toLineArt = m.value("toLineArt", o.toLineArt).toBool();
    return o;
}

QStringList cleanPresetNames()
{
    QSettings s;
    s.beginGroup(QStringLiteral("scanCleanUp/presets"));
    return s.childKeys();
}

bool saveCleanPreset(const QString &name, const CleanOptions &o)
{
    if (name.trimmed().isEmpty() || name.contains(QLatin1Char('/')))
        return false;
    QSettings s;
    s.setValue(QStringLiteral("scanCleanUp/presets/") + name.trimmed(), cleanOptionsToMap(o));
    s.sync();
    return true;
}

std::optional<CleanOptions> loadCleanPreset(const QString &name)
{
    QSettings s;
    const QVariant v = s.value(QStringLiteral("scanCleanUp/presets/") + name);
    if (!v.isValid() || !v.canConvert<QVariantMap>())
        return std::nullopt;
    return cleanOptionsFromMap(v.toMap());
}

void deleteCleanPreset(const QString &name)
{
    QSettings s;
    s.remove(QStringLiteral("scanCleanUp/presets/") + name);
    s.sync();
}

namespace {

// Puts a scan result on the Line art layer. Replaces what is there when the
// scan itself came from the Line layer; otherwise the result is laid over the
// existing line art so it is not destroyed. False when the canvas cannot grow.
bool placeOnLineArt(Drawing &d, const fillops::TargetInfo &t, const BitmapCanvas &result)
{
    BitmapCanvas &dst = d.layer(ArtLayer::Line).bitmap;
    if (dst.isNull() || (t.art == ArtLayer::Line && !t.subLayer)) {
        dst = result;
        return true;
    }
    BitmapCanvas merged = dst;
    if (!merged.ensureCovers(result.bounds()))
        return false;
    {
        QPainter p(&merged.edit());
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        const QPointF at = (result.origin - merged.origin) / merged.scale;
        const double k = result.scale / merged.scale;
        p.drawImage(QRectF(at, QSizeF(result.width() * k, result.height() * k)),
            result.image());
    }
    dst = merged;
    return true;
}

fillops::ItemOp cleanOp(const CleanOptions &opt, const std::shared_ptr<Shared> &sh)
{
    return [opt, sh](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &) {
        paintops::Result r;
        BitmapCanvas &src = fillops::targetArt(d, t).bitmap;
        if (src.isNull()) {
            QMutexLocker lock(&sh->mutex);
            sh->skipped << d.name;
            r.error = tr("This bitmap layer is empty.");
            return r;
        }
        QImage out = cleanScan(src.image(), opt);
        if (out.isNull()) {
            r.error = tr("The scan is too large to clean up.");
            return r;
        }
        BitmapCanvas result;
        result.setImage(out);
        result.origin = src.origin;
        result.scale = src.scale;
        if (opt.toLineArt && !t.subLayer) {
            if (!placeOnLineArt(d, t, result)) {
                r.error = tr("The line art layer cannot grow to hold the result.");
                return r;
            }
        } else {
            src = result;
        }
        r.recoloured = 1;
        return r;
    };
}

} // namespace

ScanReport cleanScans(Document &doc, fillops::ApplyTo to, const CleanOptions &options)
{
    auto sh = std::make_shared<Shared>();
    return runItem(doc, to, tr("Clean Up Scan"), cleanOp(options, sh), sh,
        tr("Cleaned up %1 scan(s)."));
}

bool cleanScansAsync(
    Document &doc, fillops::ApplyTo to, const CleanOptions &options, const DoneFn &done)
{
    auto sh = std::make_shared<Shared>();
    return runItemAsync(doc, to, tr("Clean Up Scan"), cleanOp(options, sh), sh,
        tr("Cleaned up %1 scan(s)."), done);
}

// ---- Colour line separation ----------------------------------------------------------

namespace {

int hueDistance(int a, int b)
{
    const int d = std::abs(a - b) % 360;
    return std::min(d, 360 - d);
}

} // namespace

LineClass classifyLinePixel(QRgb rgb, const SeparateOptions &o, int *strength)
{
    if (strength)
        *strength = 0;
    const int r = qRed(rgb), g = qGreen(rgb), b = qBlue(rgb);
    const int mn = std::min({ r, g, b });
    const int mx = std::max({ r, g, b });
    const int white = std::clamp(o.whitePoint, 1, 255);
    if (mn >= white)
        return LineClass::None; // Paper
    const int sat = mx ? (mx - mn) * 255 / mx : 0;
    if (sat >= o.minSaturation) {
        const int hue = QColor(rgb).hue();
        const HueRule *rules[3] = { &o.red, &o.blue, &o.green };
        const LineClass classes[3] = { LineClass::Red, LineClass::Blue, LineClass::Green };
        int bestDist = 1000;
        LineClass best = LineClass::None;
        for (int i = 0; i < 3; ++i) {
            if (!rules[i]->enabled)
                continue;
            const int d = hueDistance(hue, rules[i]->hue);
            if (d <= rules[i]->tolerance && d < bestDist) {
                bestDist = d;
                best = classes[i];
            }
        }
        if (best != LineClass::None) {
            if (strength)
                *strength = std::clamp((white - mn) * 255 / white, 0, 255);
            return best;
        }
        if (!o.keepOther)
            return LineClass::None;
    }
    if (strength)
        *strength = std::clamp((white - lumaOf(rgb)) * 255 / white, 0, 255);
    return *strength > 0 ? LineClass::Line : LineClass::None;
}

SeparatedImages separateColourLines(
    const QImage &source, const SeparateOptions &o, const QColor traceColours[3])
{
    SeparatedImages res;
    if (!usable(source))
        return res;
    const QImage src = source.convertToFormat(QImage::Format_ARGB32);
    const int w = src.width(), h = src.height();
    res.line = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
    res.trace = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
    if (res.line.isNull() || res.trace.isNull())
        return {};
    res.line.fill(0);
    res.trace.fill(0);
    for (int y = 0; y < h; ++y) {
        const QRgb *in = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        QRgb *line = reinterpret_cast<QRgb *>(res.line.scanLine(y));
        QRgb *trace = reinterpret_cast<QRgb *>(res.trace.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int sa = qAlpha(in[x]);
            if (!sa)
                continue;
            int strength = 0;
            const LineClass c = classifyLinePixel(in[x], o, &strength);
            const int a = strength * sa / 255;
            if (c == LineClass::None || a <= 0)
                continue;
            if (c == LineClass::Line) {
                line[x] = qPremultiply(qRgba(0, 0, 0, a));
                ++res.linePixels;
            } else {
                const QColor &tc = traceColours[int(c) - 1];
                trace[x] = qPremultiply(qRgba(tc.red(), tc.green(), tc.blue(), a));
                ++res.colourPixels;
            }
        }
    }
    return res;
}

namespace {

constexpr Uid kPendingTrace = ~Uid(0);

fillops::ItemOp separateOp(const SeparateOptions &opt, const std::array<QColor, 3> &colours,
    const std::shared_ptr<Shared> &sh)
{
    return [opt, colours, sh](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &) {
        paintops::Result r;
        BitmapCanvas &src = fillops::targetArt(d, t).bitmap;
        if (src.isNull()) {
            QMutexLocker lock(&sh->mutex);
            sh->skipped << d.name;
            r.error = tr("This bitmap layer is empty.");
            return r;
        }
        const QColor cols[3] = { colours[0], colours[1], colours[2] };
        SeparatedImages sep = separateColourLines(src.image(), opt, cols);
        if (sep.line.isNull()) {
            r.error = tr("The scan is too large to separate.");
            return r;
        }
        BitmapCanvas line;
        line.setImage(sep.line);
        line.origin = src.origin;
        line.scale = src.scale;
        BitmapCanvas trace = line;
        trace.setImage(sep.trace);
        {
            QMutexLocker lock(&sh->mutex);
            sh->primary += sep.colourPixels;
        }
        // The Line art layer takes the black/grey lines; the colours wait in a
        // placeholder sub-layer until the commit creates the real one.
        if (!placeOnLineArt(d, t, line)) {
            r.error = tr("The line art layer cannot grow to hold the result.");
            return r;
        }
        // Always handed to the commit, even when empty, so an earlier trace is replaced.
        if (sep.colourPixels <= 0)
            trace.setImage(QImage()); // Nothing to trace: clears an earlier trace on commit
        d.subArt[kPendingTrace].bitmap = trace;
        r.recoloured = 1;
        return r;
    };
}

// GUI thread: one undo step for the swatches, the sub-layers and the drawings.
ScanReport commitSeparation(Document &doc, const fillops::PreparedFill &job,
    const fillops::FillOutcome &outcome, QString *why, const std::shared_ptr<Shared> &sh)
{
    ScanReport rep;
    auto fail = [&](const QString &m) {
        rep.message = m;
        return rep;
    };
    if (outcome.changed.isEmpty())
        return fail(outcome.error.isEmpty() ? tr("Nothing to separate here.") : outcome.error);
    if (doc.editSerial() != job.editSerial)
        return fail(tr("The drawing changed while the lines were separated; the result was dropped."));
    for (int idx : outcome.changed)
        if (!doc.layer(job.targets[idx].layer))
            return fail(tr("The layer was removed while the lines were separated."));
    bool needTrace = false;
    for (const Drawing &d : outcome.drawings)
        if (const auto it = d.subArt.find(kPendingTrace); it != d.subArt.end())
            needTrace |= !it->second.bitmap.isNull();
    const QString text = tr("Separate Colour Lines");
    doc.beginMacro(text);
    if (needTrace)
        tracelines::ensureSwatches(&doc);
    QHash<Uid, Uid> subOf;
    for (int k = 0; k < outcome.changed.size(); ++k) {
        const fillops::TargetInfo &t = job.targets[outcome.changed[k]];
        Drawing d = outcome.drawings[k];
        auto pending = d.subArt.find(kPendingTrace);
        if (pending != d.subArt.end() && pending->second.bitmap.isNull()) {
            // No colour found this time: an earlier trace of the separation goes.
            if (const Layer *tl = doc.layer(t.layer))
                for (const SubLayerDef &def : tl->subLayers)
                    if (def.role == SubLayerDef::Role::ColourTrace)
                        if (auto st = d.subArt.find(def.uid); st != d.subArt.end())
                            st->second.bitmap = BitmapCanvas();
            d.subArt.erase(kPendingTrace);
        } else if (pending != d.subArt.end()) {
            Uid sub = subOf.value(t.layer, 0);
            if (!sub) {
                sub = tracelines::ensureSubLayer(&doc, t.layer);
                subOf.insert(t.layer, sub);
            }
            if (sub) {
                // Replaces the previous separation; the vector trace strokes stay.
                d.subArt[sub].bitmap = pending->second.bitmap;
            }
            d.subArt.erase(kPendingTrace);
        }
        doc.setDrawing(t.layer, d, text);
    }
    doc.endMacro();
    Q_UNUSED(why);
    rep.applied = true;
    rep.done = int(outcome.changed.size());
    {
        QMutexLocker lock(&sh->mutex);
        rep.skipped = int(sh->skipped.size());
        rep.skippedNames = sh->skipped;
        rep.primary = sh->primary;
    }
    rep.message = tr("Separated the lines of %1 drawing(s); %2 colour pixel(s).")
                      .arg(rep.done)
                      .arg(rep.primary);
    return rep;
}

std::array<QColor, 3> traceColours(const Document &doc)
{
    return { tracelines::traceColour(doc.scene().palettes, 0),
        tracelines::traceColour(doc.scene().palettes, 1),
        tracelines::traceColour(doc.scene().palettes, 2) };
}

} // namespace

ScanReport separateColourLinesInDocument(
    Document &doc, fillops::ApplyTo to, const SeparateOptions &options)
{
    ScanReport rep;
    QString why;
    const QVector<fillops::TargetInfo> targets = wholeTargets(doc, to, &why);
    if (targets.isEmpty()) {
        rep.message = why;
        return rep;
    }
    auto sh = std::make_shared<Shared>();
    auto job = fillops::prepareFill(doc, targets, fillops::Refer::Editing, tr("Separate Colour Lines"));
    const fillops::FillOutcome outcome
        = fillops::runPrepared(*job, separateOp(options, traceColours(doc), sh));
    return commitSeparation(doc, *job, outcome, &why, sh);
}

bool separateColourLinesAsync(
    Document &doc, fillops::ApplyTo to, const SeparateOptions &options, const DoneFn &done)
{
    QPointer<Document> docPtr(&doc);
    return fillops::AsyncQueue::instance().submit(
        [docPtr, to, options, done]() -> fillops::AsyncQueue::Work {
            if (!docPtr)
                return {};
            QString why;
            const QVector<fillops::TargetInfo> targets
                = wholeTargets(*docPtr, to, &why);
            if (targets.isEmpty()) {
                ScanReport r;
                r.message = why;
                if (done)
                    done(r);
                return {};
            }
            auto sh = std::make_shared<Shared>();
            std::shared_ptr<fillops::PreparedFill> job = fillops::prepareFill(
                *docPtr, targets, fillops::Refer::Editing, tr("Separate Colour Lines"));
            const auto op = separateOp(options, traceColours(*docPtr), sh);
            return [job, op, docPtr, sh, done]() -> std::function<void()> {
                auto outcome = std::make_shared<fillops::FillOutcome>(fillops::runPrepared(*job, op));
                return [job, outcome, docPtr, sh, done]() {
                    if (!docPtr)
                        return;
                    QString why;
                    const ScanReport r = commitSeparation(*docPtr, *job, *outcome, &why, sh);
                    if (done)
                        done(r);
                };
            };
        });
}

} // namespace wp::scan
