#include "tools/SelectionOps.h"

#include "geom/FillAlgorithm.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace wp::selops {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Selection", s);
}

QImage grayToAlpha(const QImage &gray)
{
    QImage out(gray.size(), QImage::Format_Alpha8);
    for (int y = 0; y < gray.height(); ++y)
        std::memcpy(out.scanLine(y), gray.constScanLine(y), size_t(gray.width()));
    return out;
}

QPoint originOf(const QRectF &area)
{
    return QPoint(int(std::floor(area.left())), int(std::floor(area.top())));
}

QSize sizeOf(const QRectF &area)
{
    const QPoint o = originOf(area);
    return QSize(int(std::ceil(area.right())) - o.x(), int(std::ceil(area.bottom())) - o.y());
}

} // namespace

QPoint areaOrigin(const QRectF &area)
{
    return originOf(area);
}

QRectF workArea(const Scene &scene)
{
    return scene.cameraRect().adjusted(-kWorkMargin, -kWorkMargin, kWorkMargin, kWorkMargin);
}

SelectionMask::Op opFromModifiers(Qt::KeyboardModifiers mods)
{
    const bool shift = mods.testFlag(Qt::ShiftModifier), alt = mods.testFlag(Qt::AltModifier);
    if (shift && alt)
        return SelectionMask::Op::Intersect;
    if (shift)
        return SelectionMask::Op::Add;
    if (alt)
        return SelectionMask::Op::Subtract;
    return SelectionMask::Op::Replace;
}

QImage renderReferScene(
    const Scene &scene, int frame, const Layer *current, Refer refer, const QRectF &area)
{
    const QSize size = sizeOf(area);
    if (size.isEmpty() || qint64(size.width()) * size.height() > 100'000'000)
        return {};
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    Renderer::Options o;
    o.drawBackground = false;
    switch (refer) {
    case Refer::Editing:
        o.filter = [current](const Layer &l) {
            return current && current->soloIncludes(&l);
        };
        break;
    case Refer::AllVisible:
        o.filter = [](const Layer &l) {
            for (const Layer *a = &l; a; a = a->parent) // A draft group hides its children too
                if (a->draft)
                    return false;
            return true;
        };
        break;
    case Refer::Reference:
        o.filter = [](const Layer &l) {
            for (const Layer *a = &l; a; a = a->parent) // A reference group marks its children
                if (a->reference)
                    return true;
            return false;
        };
        break;
    }
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(-originOf(area));
    Renderer::drawStage(p, scene, frame, o);
    return img;
}

QImage renderRefer(const Document &doc, Refer refer, const QRectF &area)
{
    return renderReferScene(doc.scene(), doc.currentFrame(), doc.currentLayer(), refer, area);
}

SelectionMask wandFromImage(
    const QImage &image, const QPoint &seed, const WandOptions &options, const QPointF &origin)
{
    if (image.isNull() || !image.rect().contains(seed))
        return {};
    const QImage src = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int tol = std::clamp(options.tolerance, 0, 255);
    QImage region; // Grayscale8, 255 = inside
    if (options.closeGap <= 0) {
        region = geom::floodFillMask(src, seed, tol);
    } else {
        // Pixels that match the seed colour; the rest are lines. Lines are
        // thickened by half the gap so openings up to the gap are shut, the
        // fill runs on that, and the result grows back into the matching
        // pixels.
        const int r = (options.closeGap + 1) / 2;
        const QRgb target = src.pixel(seed);
        QImage lines(src.size(), QImage::Format_Alpha8);
        for (int y = 0; y < src.height(); ++y) {
            const QRgb *s = reinterpret_cast<const QRgb *>(src.constScanLine(y));
            uchar *d = lines.scanLine(y);
            for (int x = 0; x < src.width(); ++x) {
                const int dist = std::abs(qRed(s[x]) - qRed(target))
                    + std::abs(qGreen(s[x]) - qGreen(target))
                    + std::abs(qBlue(s[x]) - qBlue(target))
                    + std::abs(qAlpha(s[x]) - qAlpha(target));
                d[x] = dist <= tol * 4 ? 0 : 255;
            }
        }
        const SelectionMask thick = SelectionMask::fromImage(lines, QPointF(0, 0)).grown(r);
        // `thick` and `back` are on the pixel grid of `src` (scale 1): read
        // them by index, not through valueAt.
        auto pixelOf = [](const SelectionMask &m, int x, int y) {
            const int mx = x - int(m.origin.x()), my = y - int(m.origin.y());
            if (m.alpha.isNull() || mx < 0 || my < 0 || mx >= m.alpha.width() || my >= m.alpha.height())
                return 0;
            return int(m.alpha.constScanLine(my)[mx]);
        };
        QImage barrier(src.size(), QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < src.height(); ++y) {
            QRgb *d = reinterpret_cast<QRgb *>(barrier.scanLine(y));
            for (int x = 0; x < src.width(); ++x)
                d[x] = pixelOf(thick, x, y) ? 0xff000000u : 0xffffffffu;
        }
        barrier.setPixel(seed, 0xffffffffu);
        const QImage inner = geom::floodFillMask(barrier, seed, 0);
        // Growing back into the matching pixels: a disc (like the barrier)
        // everywhere, plus the corners a square reaches, but only where they
        // are connected to the disc result without crossing a line pixel. A
        // square alone reaches r*sqrt(2) across a closed 45-degree line and
        // would leak to its other side.
        const SelectionMask innerMask = SelectionMask::fromImage(grayToAlpha(inner), QPointF(0, 0));
        const SelectionMask disc = innerMask.grown(r);
        const SelectionMask square = innerMask.grown(r, true);
        const int W = src.width(), H = src.height();
        region = QImage(src.size(), QImage::Format_Grayscale8);
        region.fill(0);
        std::vector<int> stack;
        auto candidate = [&](int x, int y) {
            return lines.constScanLine(y)[x] == 0 && pixelOf(square, x, y) >= 128
                && region.constScanLine(y)[x] == 0;
        };
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (lines.constScanLine(y)[x] == 0 && pixelOf(disc, x, y) >= 128) {
                    region.scanLine(y)[x] = 255;
                    stack.push_back(y * W + x);
                }
        while (!stack.empty()) {
            const int at = stack.back();
            stack.pop_back();
            const int x = at % W, y = at / W;
            const int nx[4] = { x - 1, x + 1, x, x };
            const int ny[4] = { y, y, y - 1, y + 1 };
            for (int k = 0; k < 4; ++k) {
                if (nx[k] < 0 || ny[k] < 0 || nx[k] >= W || ny[k] >= H || !candidate(nx[k], ny[k]))
                    continue;
                region.scanLine(ny[k])[nx[k]] = 255;
                stack.push_back(ny[k] * W + nx[k]);
            }
        }
    }
    SelectionMask m = SelectionMask::fromImage(grayToAlpha(region), origin, 1.0);
    if (options.areaScale > 0)
        m = m.grown(options.areaScale);
    else if (options.areaScale < 0)
        m = m.shrunk(-options.areaScale);
    if (options.antialias)
        m = m.feathered(1.0);
    return m;
}

SelectionMask wandAt(const Document &doc, const QPointF &stage, const WandOptions &options)
{
    const QRectF area = workArea(doc.scene());
    const QImage img = renderRefer(doc, options.refer, area);
    if (img.isNull())
        return {};
    const QPoint o = originOf(area);
    const QPoint seed(int(std::floor(stage.x())) - o.x(), int(std::floor(stage.y())) - o.y());
    return wandFromImage(img, seed, options, QPointF(o));
}

SelectionMask layerAlpha(const Scene &scene, const Layer &layer, int frame)
{
    const QRectF area = workArea(scene);
    const QSize size = sizeOf(area);
    if (size.isEmpty() || qint64(size.width()) * size.height() > 100'000'000)
        return {};
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(-originOf(area));
    Renderer::Options o;
    o.drawBackground = false;
    const QImage isolated = Renderer::renderIsolated(p, scene, layer, frame, o);
    p.end();
    if (isolated.isNull())
        return {};
    return SelectionMask::fromImage(isolated, QPointF(originOf(area)), 1.0);
}

bool applyWand(Document &doc, const QPointF &stage, const WandOptions &options, SelectionMask::Op op)
{
    const SelectionMask fresh = wandAt(doc, stage, options);
    if (fresh.isEmpty() && op != SelectionMask::Op::Replace)
        return false;
    if (fresh.isEmpty() && !doc.hasSelection())
        return false;
    doc.setSelection(doc.selection().combine(fresh, op), tr("Magic Wand"));
    return true;
}

bool selectFromLayer(Document &doc, Uid layerUid, SelectionMask::Op op)
{
    const Layer *l = doc.layer(layerUid);
    if (!l || l == doc.rootLayer())
        return false;
    const SelectionMask fresh = layerAlpha(doc.scene(), *l, doc.currentFrame());
    if (fresh.isEmpty() && op != SelectionMask::Op::Replace)
        return false;
    doc.setSelection(doc.selection().combine(fresh, op), tr("Selection from Layer"));
    return true;
}

bool selectAll(Document &doc)
{
    // Everything on the stage, not only the camera: off-camera art stays editable.
    const SelectionMask all = SelectionMask().invertedAll(doc.scene().cameraRect());
    if (all.isEmpty())
        return false;
    doc.setSelection(all, tr("Select All"));
    return true;
}

bool invertSelection(Document &doc)
{
    const QRectF area = workArea(doc.scene()).united(doc.selection().bounds());
    doc.setSelection(doc.selection().invertedAll(area), tr("Invert Selection"));
    return true;
}

bool growSelection(Document &doc, int px)
{
    if (!doc.hasSelection() || px <= 0)
        return false;
    doc.setSelection(doc.selection().grown(px), tr("Grow Selection"));
    return true;
}

bool shrinkSelection(Document &doc, int px)
{
    if (!doc.hasSelection() || px <= 0)
        return false;
    doc.setSelection(doc.selection().shrunk(px), tr("Shrink Selection"));
    return true;
}

bool featherSelection(Document &doc, double radius)
{
    if (!doc.hasSelection() || radius <= 0)
        return false;
    doc.setSelection(doc.selection().feathered(radius), tr("Feather Selection"));
    return true;
}

bool maskFromSelection(Document &doc)
{
    Layer *l = doc.currentLayer();
    if (!l || !doc.hasSelection() || l->isEffectivelyLocked())
        return false;
    LayerMask m;
    m.outsideVisible = false; // Hide all: the marks are what shows
    m.enabled = true;
    m.linked = l->mask ? l->mask->linked : true;
    QTransform toStage = m.linked ? l->worldTransform(doc.currentFrame()) : QTransform();
    if (!toStage.isInvertible())
        toStage = QTransform();
    const QTransform toLocal = toStage.inverted();
    const bool outside = doc.selection().outsideSelected;
    // A selection that also covers everything beyond its image reveals the
    // rest of the layer as well: a reveal-all mask whose marks hide.
    QRectF selArea = doc.selection().bounds();
    if (outside)
        selArea = selArea.united(workArea(doc.scene()));
    m.outsideVisible = outside;
    const QRectF local = toLocal.mapRect(selArea);
    const int x0 = int(std::floor(local.left())), y0 = int(std::floor(local.top()));
    const int w = int(std::ceil(local.right())) - x0, h = int(std::ceil(local.bottom())) - y0;
    if (w <= 0 || h <= 0 || qint64(w) * h > 100'000'000)
        return false;
    BitmapCanvas &b = m.art.bitmap;
    b.image = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
    if (b.image.isNull())
        return false; // Out of memory: the layer is left untouched
    b.origin = QPointF(x0, y0);
    b.scale = 1.0;
    const SelectionMask &sel = doc.selection();
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(b.image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int v = sel.valueAt(toStage.map(QPointF(x0 + x + 0.5, y0 + y + 0.5)));
            if (outside)
                v = 255 - v; // Reveal-all masks store what is hidden
            row[x] = qRgba(v, v, v, v);
        }
    }
    doc.modifyLayer(l->uid, tr("Mask from Selection"), [m](Layer &x) { x.mask = m; });
    return true;
}

} // namespace wp::selops
