#include "tools/inkpaint/CleanUpOps.h"

#include <QCoreApplication>
#include <QPointer>

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace wp::cleanup {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::CleanUp", s);
}

QImage argb(const QImage &image)
{
    return image.format() == QImage::Format_ARGB32_Premultiplied
        ? image
        : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

// Labels the connected components of the pixels `member` accepts; calls
// `visit(pixels)` for each. 4- or 8-connected.
template <class Member, class Visit>
void components(int w, int h, bool eight, const Member &member, const Visit &visit)
{
    std::vector<unsigned char> seen(size_t(w) * h, 0);
    std::vector<int> stack, pixels;
    for (int sy = 0; sy < h; ++sy)
        for (int sx = 0; sx < w; ++sx) {
            const size_t si = size_t(sy) * w + sx;
            if (seen[si] || !member(sx, sy))
                continue;
            pixels.clear();
            stack.clear();
            stack.push_back(int(si));
            seen[si] = 1;
            while (!stack.empty()) {
                const int idx = stack.back();
                stack.pop_back();
                pixels.push_back(idx);
                const int x = idx % w, y = idx / w;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if ((!dx && !dy) || (!eight && dx && dy))
                            continue;
                        const int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                            continue;
                        const size_t ni = size_t(ny) * w + nx;
                        if (seen[ni] || !member(nx, ny))
                            continue;
                        seen[ni] = 1;
                        stack.push_back(int(ni));
                    }
            }
            visit(pixels);
        }
}

} // namespace

int countDust(const QImage &imageIn, int maxSize)
{
    if (imageIn.isNull() || maxSize < 1)
        return 0;
    const QImage img = argb(imageIn);
    int n = 0;
    components(
        img.width(), img.height(), true,
        [&](int x, int y) { return qAlpha(reinterpret_cast<const QRgb *>(img.constScanLine(y))[x]) > 0; },
        [&](const std::vector<int> &px) {
            if (int(px.size()) <= maxSize)
                ++n;
        });
    return n;
}

int removeDust(QImage &image, int maxSize)
{
    if (image.isNull() || maxSize < 1)
        return 0;
    image = argb(image);
    const QImage src = image; // Shares the data until the first write
    const int w = src.width();
    int n = 0;
    std::vector<int> kill;
    components(
        w, src.height(), true,
        [&](int x, int y) { return qAlpha(reinterpret_cast<const QRgb *>(src.constScanLine(y))[x]) > 0; },
        [&](const std::vector<int> &px) {
            if (int(px.size()) <= maxSize) {
                ++n;
                kill.insert(kill.end(), px.begin(), px.end());
            }
        });
    for (int idx : kill)
        reinterpret_cast<QRgb *>(image.scanLine(idx / w))[idx % w] = 0;
    return n;
}

int fillLeftover(QImage &image, int maxArea)
{
    if (image.isNull() || maxArea < 1)
        return 0;
    image = argb(image);
    const QImage src = image;
    const int w = src.width(), h = src.height();
    auto px = [&](int x, int y) { return reinterpret_cast<const QRgb *>(src.constScanLine(y))[x]; };
    int n = 0;
    struct Fill {
        std::vector<int> pixels;
        QRgb colour;
    };
    std::vector<Fill> fills;
    components(
        w, h, false, [&](int x, int y) { return qAlpha(px(x, y)) < 8; },
        [&](const std::vector<int> &pixels) {
            if (int(pixels.size()) > maxArea)
                return;
            std::map<QRgb, int> votes;
            for (int idx : pixels) {
                const int x = idx % w, y = idx / w;
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1)
                    return; // Reaches the border: not enclosed
                const int nb[4][2] = { { x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } };
                for (const auto &p : nb) {
                    const QRgb c = px(p[0], p[1]);
                    if (qAlpha(c) >= 128)
                        ++votes[qUnpremultiply(c)];
                }
            }
            if (votes.empty())
                return;
            const auto best = std::max_element(votes.begin(), votes.end(),
                [](const auto &a, const auto &b) { return a.second < b.second; });
            fills.push_back({ pixels, qPremultiply(best->first | 0xff000000u) });
        });
    for (const Fill &f : fills) {
        for (int idx : f.pixels)
            reinterpret_cast<QRgb *>(image.scanLine(idx / w))[idx % w] = f.colour;
        ++n;
    }
    return n;
}

bool brightnessToOpacity(QImage &image, const BrightnessOptions &o)
{
    if (image.isNull())
        return false;
    image = argb(image);
    const int t = std::clamp(o.threshold, 1, 255);
    const QRgb fixed = o.colour.rgba();
    bool changed = false;
    for (int y = 0; y < image.height(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = row[x];
            const int a = qAlpha(p);
            if (!a)
                continue;
            const QRgb u = qUnpremultiply(p);
            const int lum = (299 * qRed(u) + 587 * qGreen(u) + 114 * qBlue(u) + 500) / 1000;
            const double f = lum >= t ? 0.0 : double(t - lum) / t;
            const int na = int(std::lround(a * f));
            const QRgb rgb = o.keepColour ? u : fixed;
            const QRgb out = na ? qPremultiply(qRgba(qRed(rgb), qGreen(rgb), qBlue(rgb), na)) : 0;
            if (out != p) {
                row[x] = out;
                changed = true;
            }
        }
    }
    return changed;
}

namespace {

fillops::ItemOp itemOp(const BitmapFn &fn)
{
    return [fn](Drawing &d, const fillops::TargetInfo &t, const fillops::FillContext &) {
        paintops::Result r;
        if (t.mode != ArtMode::Bitmap) {
            r.error = tr("Clean-up works on bitmap art.");
            return r;
        }
        BitmapCanvas &bm = fillops::targetArt(d, t).bitmap;
        if (bm.isNull()) {
            r.error = tr("This bitmap layer is empty.");
            return r;
        }
        const int n = fn(bm.edit());
        if (n > 0)
            r.recoloured = n;
        else
            r.error = tr("Nothing to clean up.");
        return r;
    };
}

Report reportOf(bool ok, const fillops::FillOutcome &o, const QString &why)
{
    Report r;
    r.applied = ok;
    r.items = o.total.changes();
    r.drawings = int(o.changed.size());
    r.message = ok ? QCoreApplication::translate(
                                  "wp::CleanUp", "Changed %n item(s) in %1 drawing(s)", nullptr, r.items)
                         .arg(r.drawings)
                   : why;
    return r;
}

} // namespace

Report runOnBitmaps(Document &doc, fillops::ApplyTo to, const QString &text, const BitmapFn &fn)
{
    QString why;
    const QVector<fillops::TargetInfo> targets = fillops::rangeTargets(doc, to, false, &why);
    if (targets.isEmpty()) {
        Report r;
        r.message = why;
        return r;
    }
    fillops::FillOutcome outcome;
    const bool ok = fillops::runFillSync(
        doc, targets, fillops::Refer::Editing, text, itemOp(fn), &outcome, &why);
    return reportOf(ok, outcome, why);
}

bool runOnBitmapsAsync(Document &doc, fillops::ApplyTo to, const QString &text, const BitmapFn &fn,
    const std::function<void(const Report &)> &done)
{
    QPointer<Document> docPtr(&doc);
    return fillops::AsyncQueue::instance().submit(
        [docPtr, to, text, fn, done]() -> fillops::AsyncQueue::Work {
            if (!docPtr)
                return {};
            QString why;
            const QVector<fillops::TargetInfo> targets
                = fillops::rangeTargets(*docPtr, to, false, &why);
            if (targets.isEmpty()) {
                Report r;
                r.message = why;
                if (done)
                    done(r);
                return {};
            }
            return fillops::makeFillWork(*docPtr, targets, fillops::Refer::Editing, text, itemOp(fn),
                [done](bool ok, const fillops::FillOutcome &o, const QString &w) {
                    if (done)
                        done(reportOf(ok, o, w));
                });
        });
}

} // namespace wp::cleanup
