#include "tools/inkpaint/FillOps.h"

#include "app/CelRangeOps.h"
#include "geom/StrokeGeometry.h"
#include "core/WrapTile.h"
#include "render/AlphaLock.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QPainterPath>
#include <QThread>
#include <QThreadPool>
#include <QUndoStack>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace wp::fillops {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::FillOps", s);
}

QImage grayToAlpha(const QImage &gray)
{
    QImage out(gray.size(), QImage::Format_Alpha8);
    for (int y = 0; y < gray.height(); ++y)
        std::memcpy(out.scanLine(y), gray.constScanLine(y), size_t(gray.width()));
    return out;
}

// The mask's pixels (scale 1, origin on the integer grid of the image whose
// top-left stage corner is `origin`) as a Grayscale8 image, 255 where >= 128.
QImage maskToGray(const SelectionMask &m, const QSize &size, const QPointF &origin)
{
    QImage out(size, QImage::Format_Grayscale8);
    out.fill(0);
    if (m.isEmpty())
        return out;
    const int ox = int(std::lround(m.origin.x() - origin.x()));
    const int oy = int(std::lround(m.origin.y() - origin.y()));
    for (int y = 0; y < m.alpha.height(); ++y) {
        const int ty = y + oy;
        if (ty < 0 || ty >= size.height())
            continue;
        const uchar *s = m.alpha.constScanLine(y);
        uchar *d = out.scanLine(ty);
        for (int x = 0; x < m.alpha.width(); ++x) {
            const int tx = x + ox;
            if (tx >= 0 && tx < size.width() && s[x] >= 128)
                d[tx] = 255;
        }
    }
    return out;
}

void addResult(paintops::Result &a, const paintops::Result &b)
{
    a.created += b.created;
    a.recoloured += b.recoloured;
    a.removed += b.removed;
    a.protectedSkipped += b.protectedSkipped;
    if (a.error.isEmpty())
        a.error = b.error;
}

paintops::Params paramsFor(const TargetInfo &t, const FillSettings &s)
{
    paintops::Params p;
    p.mode = s.mode;
    p.region = s.region;
    p.frame = t.toLocal.map(s.frame);
    p.toStage = t.toStage;
    p.color = s.color;
    const double scale = std::max(1e-6, t.stageScale);
    p.gapClose = s.gapStage / scale;
    p.tolerance = s.tolerance;
    p.areaScale = s.areaScale / scale;
    p.bitmapAreaScale = s.areaScale;
    p.narrowPx = s.narrow;
    return p;
}

bool bitmapDiffers(const BitmapCanvas &now, const BitmapCanvas &was)
{
    if (now.image.isNull() && was.image.isNull())
        return false;
    if (!now.image.isNull() && !was.image.isNull() && now.image.size() == was.image.size()
        && now.origin == was.origin && now.scale == was.scale)
        return now.image != was.image;
    // Different geometry: compare pixel by pixel in the new canvas.
    if (now.image.isNull())
        return true;
    for (int y = 0; y < now.image.height(); ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(now.image.constScanLine(y));
        for (int x = 0; x < now.image.width(); ++x) {
            QRgb before = 0;
            if (!was.image.isNull()) {
                const QPointF wp = was.toPixel(now.toLocal(QPointF(x + 0.5, y + 0.5)));
                const int wx = int(std::floor(wp.x())), wy = int(std::floor(wp.y()));
                if (wx >= 0 && wy >= 0 && wx < was.image.width() && wy < was.image.height())
                    before = reinterpret_cast<const QRgb *>(was.image.constScanLine(wy))[wx];
            }
            if (row[x] != before)
                return true;
        }
    }
    return false;
}

// Selection clip and lock transparent pixels for every bitmap the op changed.
// Returns whether any bitmap of the drawing really changed.
bool enforceBitmaps(Drawing &d, const Drawing &before, const TargetInfo &t, const FillContext &c)
{
    bool any = false;
    auto one = [&](BitmapCanvas &now, const BitmapCanvas &was) {
        if (now.image.isNull() || (!was.image.isNull() && now.image.cacheKey() == was.image.cacheKey()))
            return;
        if (now.image.format() != QImage::Format_ARGB32_Premultiplied)
            now.image = now.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (!t.wrapTile.isNull())
            wrap::foldToTile(now, was, t.wrapTile);
        if (t.lockAlpha && !t.wholeDrawing) {
            if (was.image.isNull()) {
                now.image.fill(0);
            } else {
                const QPoint off(int(std::lround((now.origin.x() - was.origin.x()) / now.scale)),
                    int(std::lround((now.origin.y() - was.origin.y()) / now.scale)));
                restoreAlpha(now.image, QRect(QPoint(0, 0), now.image.size()), was.image, off);
            }
        }
        if (!c.selection.isEmpty() && !t.wholeDrawing)
            clipBitmapToSelection(now, &was, c.selection, t.toStage);
        if (bitmapDiffers(now, was))
            any = true;
    };
    // Every art layer and sub-layer: range erasing may touch more than the target art.
    for (int a = 0; a < kArtLayerCount; ++a)
        one(d.art[size_t(a)].bitmap, before.art[size_t(a)].bitmap);
    static const BitmapCanvas none;
    for (auto &kv : d.subArt) {
        const auto it = before.subArt.find(kv.first);
        one(kv.second.bitmap, it != before.subArt.end() ? it->second.bitmap : none);
    }
    return any;
}

// Whether the vector part (strokes, fills) of any art layer looks different.
bool vectorDiffers(const ArtContent &a, const ArtContent &b)
{
    if (a.strokes.size() != b.strokes.size() || a.fills.size() != b.fills.size())
        return true;
    for (int i = 0; i < a.strokes.size(); ++i) {
        const VectorStroke &x = a.strokes[i], &y = b.strokes[i];
        if (x.uid != y.uid || x.points.size() != y.points.size() || x.color != y.color)
            return true;
    }
    for (int i = 0; i < a.fills.size(); ++i)
        if (a.fills[i].uid != b.fills[i].uid || a.fills[i].color != b.fills[i].color
            || a.fills[i].path != b.fills[i].path)
            return true;
    return false;
}

bool anyVectorDiffers(const Drawing &now, const Drawing &was)
{
    for (int a = 0; a < kArtLayerCount; ++a)
        if (vectorDiffers(now.art[size_t(a)], was.art[size_t(a)]))
            return true;
    for (const auto &kv : now.subArt) {
        const auto it = was.subArt.find(kv.first);
        static const ArtContent none;
        if (vectorDiffers(kv.second, it != was.subArt.end() ? it->second : none))
            return true;
    }
    return false;
}

} // namespace

// ---- Targets ---------------------------------------------------------------------

namespace {

bool makeInfo(Document &doc, Layer &l, const QString &name, bool isCurrent, TargetInfo &out)
{
    const int frame = doc.currentFrame();
    bool invertible = false;
    const QTransform world = l.worldTransform(frame);
    const QTransform toLocal = world.inverted(&invertible);
    if (!invertible)
        return false;
    out = TargetInfo();
    out.layer = l.uid;
    out.name = name;
    out.toLocal = toLocal;
    out.toStage = world;
    out.stageScale = std::sqrt(std::abs(world.determinant()));
    out.art = doc.currentArtLayer();
    out.isCurrent = isCurrent;
    out.subLayer = 0;
    out.mode = l.artMode[size_t(int(out.art))];
    out.artModes = l.artMode;
    if (isCurrent) {
        if (const Uid sub = doc.currentSubLayer()) {
            if (const SubLayerDef *def = l.subLayer(sub)) {
                out.subLayer = sub;
                out.mode = def->mode;
            }
        }
    }
    out.lockAlpha = l.lockAlpha && out.mode == ArtMode::Bitmap;
    out.wrapTile = wrap::tileRect(l, doc.scene());
    return true;
}

} // namespace

QVector<TargetInfo> rangeTargets(Document &doc, ApplyTo to, bool allowCreate, QString *why)
{
    QVector<TargetInfo> out;
    auto fail = [&](const QString &msg) {
        if (why)
            *why = msg;
        return QVector<TargetInfo>();
    };
    Layer *cur = doc.currentLayer();
    const int frame = doc.currentFrame();

    if (to == ApplyTo::VisibleLayers) {
        for (Layer *l : doc.scene().drawingLayers()) {
            if (!l->isEffectivelyVisible() || l->isEffectivelyLocked()
                || !doc.soloShows(l))
                continue;
            const Drawing *drawing = l->drawingAt(frame);
            TargetInfo t;
            if (!drawing || !makeInfo(doc, *l, drawing->name, l == cur, t))
                continue;
            if (const auto *sub = l->subLayer(t.subLayer); sub && (sub->locked || !sub->visible))
                continue;
            t.lockAlpha = l->lockAlpha;
            out.push_back(t);
        }
        if (out.isEmpty())
            return fail(tr("There are no editable drawings at this frame."));
        return out;
    }
    if (to == ApplyTo::CellRange) {
        const CellSelection sel = doc.effectiveCellSelection();
        for (Uid uid : sel.layers) {
            Layer *l = doc.layer(uid);
            if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked() || !l->visible)
                continue;
            const QStringList names = drawingsInRange(*l, sel.from, sel.to);
            for (const QString &n : names) {
                TargetInfo t;
                if (makeInfo(doc, *l, n, l == cur, t))
                    out.push_back(t);
            }
            if (l == cur && names.isEmpty() && allowCreate && !l->drawingAt(frame)
                && sel.contains(uid, frame)) {
                TargetInfo t;
                if (makeInfo(doc, *l, QString(), true, t))
                    out.push_back(t);
            }
        }
        if (out.isEmpty())
            return fail(tr("There are no editable drawings in the selected cells."));
        return out;
    }

    QString msg;
    if (!doc.canEditCurrentLayer(&msg))
        return fail(msg);
    const Drawing *curDrawing = cur->drawingAt(frame);
    if (!curDrawing && !allowCreate)
        return fail(tr("There is no drawing in this cell."));
    QStringList names;
    if (to == ApplyTo::AllDrawings) {
        for (const QString &n : cur->exposure)
            if (!n.isEmpty() && !names.contains(n) && cur->findDrawing(n))
                names << n;
    }
    if (curDrawing && !names.contains(curDrawing->name))
        names.prepend(curDrawing->name);
    if (!curDrawing)
        names.prepend(QString());
    for (const QString &n : std::as_const(names)) {
        TargetInfo t;
        if (!makeInfo(doc, *cur, n, true, t)) {
            if (names.size() == 1)
                return fail(tr("The layer is collapsed to nothing at this frame."));
            continue;
        }
        out.push_back(t);
    }
    return out;
}

QVector<TargetInfo> followingTargets(Document &doc, int count, QString *why)
{
    QString msg;
    if (!doc.canEditCurrentLayer(&msg)) {
        if (why)
            *why = msg;
        return {};
    }
    Layer *l = doc.currentLayer();
    const int frame = doc.currentFrame();
    QVector<TargetInfo> out;
    QStringList names;
    if (const Drawing *d = l->drawingAt(frame))
        names << d->name;
    else
        names << QString();
    for (int f = frame + 1; f < l->exposure.size() && names.size() < count + 1; ++f) {
        const QString &n = l->exposure[f];
        if (!n.isEmpty() && l->findDrawing(n) && !names.contains(n))
            names << n;
    }
    for (const QString &n : std::as_const(names)) {
        TargetInfo t;
        if (makeInfo(doc, *l, n, true, t))
            out.push_back(t);
    }
    if (out.isEmpty() && why)
        *why = tr("The layer is collapsed to nothing at this frame.");
    return out;
}

namespace {
// QPainterPath shares its data (and fills lazy bound caches without locking)
// between copies; the worker reads the snapshot while the GUI thread keeps
// painting the live scene, so every fill path gets its own data.
void detachFillPaths(ArtContent &art)
{
    for (FillRegion &f : art.fills) {
        QPainterPath own;
        own.setFillRule(f.path.fillRule());
        const int n = f.path.elementCount();
        for (int i = 0; i < n; ++i) {
            const QPainterPath::Element e = f.path.elementAt(i);
            if (e.type == QPainterPath::MoveToElement) {
                own.moveTo(e.x, e.y);
            } else if (e.type == QPainterPath::LineToElement) {
                own.lineTo(e.x, e.y);
            } else if (e.type == QPainterPath::CurveToElement && i + 2 < n) {
                own.cubicTo(e.x, e.y, f.path.elementAt(i + 1).x, f.path.elementAt(i + 1).y,
                    f.path.elementAt(i + 2).x, f.path.elementAt(i + 2).y);
                i += 2;
            }
        }
        f.path = own;
    }
}

void detachLayerPaths(Layer &l)
{
    for (auto &kv : l.drawings)
        detachDrawingPaths(kv.second);
    for (const auto &child : l.children)
        detachLayerPaths(*child);
}
} // namespace

void detachDrawingPaths(Drawing &d)
{
    for (ArtContent &a : d.art)
        detachFillPaths(a);
    for (auto &sub : d.subArt)
        detachFillPaths(sub.second);
}

void detachScenePaths(Scene &scene)
{
    detachLayerPaths(*scene.root);
}

std::shared_ptr<Scene> snapshotScene(const Scene &scene)
{
    return copyScene(scene);
}

std::unique_ptr<Scene> copyScene(const Scene &scene)
{
    auto c = std::make_unique<Scene>();
    c->name = scene.name;
    c->width = scene.width;
    c->height = scene.height;
    c->fps = scene.fps;
    c->frameCount = scene.frameCount;
    c->backgroundColor = scene.backgroundColor;
    c->palettes = scene.palettes;
    c->camera = scene.camera;
    c->cameraShake = scene.cameraShake;
    c->rig = scene.rig;
    c->guides = scene.guides;
    c->timesheet = scene.timesheet;
    c->cut = scene.cut;
    c->root = scene.root->clone(false);
    c->root->stage = c.get();
    detachLayerPaths(*c->root);
    return c;
}

void collectReferBoundaries(const Scene &scene, int frame, Refer refer, const Layer *current,
    const QTransform &stageToLocal, QVector<QPainterPath> &shapes, QVector<QPolygonF> &thin)
{
    if (refer == Refer::Editing)
        return;
    for (const Layer *l : scene.drawingLayers()) {
        if (!l->isEffectivelyVisible())
            continue;
        if (refer == Refer::Reference ? !l->reference : l->draft)
            continue;
        // The editing layer's own strokes are collected by the fill itself,
        // except when it is the reference.
        if (l == current && refer != Refer::Reference)
            continue;
        const Drawing *d = l->drawingAt(frame);
        if (!d)
            continue;
        const QTransform m = l->worldTransform(frame) * stageToLocal;
        for (ArtLayer a : { ArtLayer::Line, ArtLayer::Colour }) {
            for (const VectorStroke &s : d->layer(a).strokes) {
                if (s.points.isEmpty())
                    continue;
                if (s.type == StrokeType::Invisible) {
                    QPolygonF poly;
                    for (const StrokePoint &p : s.points)
                        poly << p.pos;
                    if (s.closed && !poly.isEmpty())
                        poly << poly.first();
                    thin.push_back(m.map(poly));
                } else {
                    shapes.push_back(m.map(geom::strokeOutline(s)));
                }
            }
        }
    }
}

// ---- Bitmap regions ---------------------------------------------------------------

QImage scaleMask(const QImage &mask, int px)
{
    if (px == 0 || mask.isNull())
        return mask;
    SelectionMask m = SelectionMask::fromImage(grayToAlpha(mask), QPointF(0, 0));
    if (m.isEmpty())
        return mask;
    m = px > 0 ? m.grown(px) : m.shrunk(-px);
    return maskToGray(m, mask.size(), QPointF(0, 0));
}

QImage narrowFillMask(const QImage &image, const QImage &region, int width)
{
    if (width < 2 || image.isNull() || region.size() != image.size())
        return region;
    const QImage src = image.format() == QImage::Format_ARGB32_Premultiplied
        ? image
        : image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int w = src.width(), h = src.height();
    const int r = std::max(1, width / 2);
    const int pad = r + 2;
    // Candidates: transparent pixels the region skipped; outside the image counts
    // as wide open so the border does not make everything look narrow.
    QImage cand(w + 2 * pad, h + 2 * pad, QImage::Format_Alpha8);
    cand.fill(255);
    for (int y = 0; y < h; ++y) {
        const QRgb *s = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        const uchar *rg = region.constScanLine(y);
        uchar *d = cand.scanLine(y + pad) + pad;
        for (int x = 0; x < w; ++x)
            d[x] = (qAlpha(s[x]) < 8 && !rg[x]) ? 255 : 0;
    }
    const SelectionMask all = SelectionMask::fromImage(cand, QPointF(0, 0));
    SelectionMask opened;
    if (!all.isEmpty()) {
        const SelectionMask eroded = all.shrunk(r);
        opened = eroded.isEmpty() ? SelectionMask() : eroded.grown(r);
    }
    const QImage openedGray = maskToGray(opened, cand.size(), QPointF(0, 0));
    // Thin pieces: candidates the opening could not reach.
    QImage thinMask(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y) {
        const uchar *c = cand.constScanLine(y + pad) + pad;
        const uchar *o = openedGray.constScanLine(y + pad) + pad;
        uchar *d = thinMask.scanLine(y);
        for (int x = 0; x < w; ++x)
            d[x] = (c[x] && !o[x]) ? 255 : 0;
    }
    const QImage near = scaleMask(region, 3);
    QImage out = region;
    std::vector<int> label(size_t(w) * h, 0);
    std::vector<QPoint> stack, comp;
    for (int sy = 0; sy < h; ++sy)
        for (int sx = 0; sx < w; ++sx) {
            if (!thinMask.constScanLine(sy)[sx] || label[size_t(sy) * w + sx])
                continue;
            comp.clear();
            stack.clear();
            stack.push_back(QPoint(sx, sy));
            label[size_t(sy) * w + sx] = 1;
            bool touches = false;
            while (!stack.empty()) {
                const QPoint p = stack.back();
                stack.pop_back();
                comp.push_back(p);
                if (near.constScanLine(p.y())[p.x()])
                    touches = true;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = p.x() + dx, ny = p.y() + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h || label[size_t(ny) * w + nx]
                            || !thinMask.constScanLine(ny)[nx])
                            continue;
                        label[size_t(ny) * w + nx] = 1;
                        stack.push_back(QPoint(nx, ny));
                    }
            }
            if (touches)
                for (const QPoint &p : comp)
                    out.scanLine(p.y())[p.x()] = 255;
        }
    return out;
}

ReferRegion referRegion(const QImage &imageIn, const QPointF &origin, const QPointF &seedStage,
    int tolerance, int closeGap, int areaScale, int narrow, const paintops::RegionOptions &options)
{
    ReferRegion out;
    if (imageIn.isNull()) {
        out.error = tr("The reference layers could not be rendered.");
        return out;
    }
    const QImage image = imageIn.format() == QImage::Format_ARGB32_Premultiplied
        ? imageIn
        : imageIn.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QPoint seed(int(std::floor(seedStage.x() - origin.x())),
        int(std::floor(seedStage.y() - origin.y())));
    if (!image.rect().contains(seed)) {
        out.error = tr("Click inside the work area.");
        return out;
    }
    const bool transparent = qAlpha(image.pixel(seed)) < 8;
    const QImage mask = paintops::colourRegion(image, seed, tolerance, closeGap, options,
        QTransform::fromTranslate(origin.x(), origin.y()));
    SelectionMask m = SelectionMask::fromImage(grayToAlpha(mask), origin);
    if (m.isEmpty()) {
        out.error = tr("Nothing to fill here.");
        return out;
    }
    const QRectF b = m.bounds();
    if (!options.outside && !options.similar
        && (b.left() <= origin.x() + 0.5 || b.top() <= origin.y() + 0.5
            || b.right() >= origin.x() + image.width() - 0.5
            || b.bottom() >= origin.y() + image.height() - 0.5)) {
        out.error = tr("This area is not closed. Close the gap or raise the tolerance.");
        return out;
    }
    if (narrow > 0) {
        const QImage region = maskToGray(m, image.size(), origin);
        const QImage widened = narrowFillMask(image, region, narrow);
        m = SelectionMask::fromImage(grayToAlpha(widened), origin, 1.0);
    }
    const int grow = (transparent && !options.darkest ? 1 : 0) + areaScale;
    if (grow > 0)
        m = m.grown(grow);
    else if (grow < 0)
        m = m.shrunk(-grow);
    if (m.isEmpty()) {
        out.error = tr("The area scaling left nothing to fill.");
        return out;
    }
    out.mask = m;
    return out;
}

bool applyRegionToBitmap(ArtContent &art, const SelectionMask &region, const QTransform &toStage,
    paintops::PaintMode mode, const QColor &colour)
{
    if (region.isEmpty())
        return false;
    bool invertible = false;
    const QTransform toLocal = toStage.inverted(&invertible);
    if (!invertible)
        return false;
    BitmapCanvas &bm = art.bitmap;
    const QRectF localRect = toLocal.mapRect(region.bounds()).adjusted(-2, -2, 2, 2);
    const bool adds = mode == paintops::PaintMode::Paint || mode == paintops::PaintMode::PaintUnpainted;
    if (adds) {
        if (bm.isNull() || !bm.bounds().contains(localRect))
            bm.ensureCovers(localRect);
    }
    if (bm.isNull())
        return false;
    if (bm.image.format() != QImage::Format_ARGB32_Premultiplied)
        bm.image = bm.image.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    const QPointF p00 = toStage.map(bm.toLocal(QPointF(0.5, 0.5)));
    const QPointF dx = toStage.map(bm.toLocal(QPointF(1.5, 0.5))) - p00;
    const QPointF dy = toStage.map(bm.toLocal(QPointF(0.5, 1.5))) - p00;
    const QRectF pr = QRectF(bm.toPixel(localRect.topLeft()), bm.toPixel(localRect.bottomRight()))
                          .normalized();
    const int x0 = std::max(0, int(std::floor(pr.left())) - 1);
    const int x1 = std::min(bm.image.width() - 1, int(std::ceil(pr.right())) + 1);
    const int y0 = std::max(0, int(std::floor(pr.top())) - 1);
    const int y1 = std::min(bm.image.height() - 1, int(std::ceil(pr.bottom())) + 1);
    const QRgb premul = qPremultiply(colour.rgba());
    const QRgb colourRgb = colour.rgba();
    bool changed = false;
    for (int y = y0; y <= y1; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(bm.image.scanLine(y));
        for (int x = x0; x <= x1; ++x) {
            const QPointF sp = p00 + dx * x + dy * y;
            const int mx = int(std::floor((sp.x() - region.origin.x()) / region.scale));
            const int my = int(std::floor((sp.y() - region.origin.y()) / region.scale));
            if (mx < 0 || my < 0 || mx >= region.alpha.width() || my >= region.alpha.height())
                continue;
            const int v = region.alpha.constScanLine(my)[mx];
            if (!v)
                continue;
            const QRgb old = row[x];
            QRgb now = old;
            const int a = qAlpha(old);
            switch (mode) {
            case paintops::PaintMode::Paint:
            case paintops::PaintMode::PaintUnpainted: {
                const int ur = qRed(premul) * v / 255, ug = qGreen(premul) * v / 255,
                          ub = qBlue(premul) * v / 255, ua = qAlpha(premul) * v / 255;
                const int ia = 255 - a;
                now = qRgba(qRed(old) + ur * ia / 255, qGreen(old) + ug * ia / 255,
                    qBlue(old) + ub * ia / 255, a + ua * ia / 255);
                break;
            }
            case paintops::PaintMode::Repaint: {
                if (!a)
                    break;
                const int na = int(std::lround(a * qAlpha(colourRgb) / 255.0));
                const QRgb target = qPremultiply(qRgba(qRed(colourRgb), qGreen(colourRgb), qBlue(colourRgb), na));
                auto lerp = [v](int p, int q) { return p + (q - p) * v / 255; };
                now = qRgba(lerp(qRed(old), qRed(target)), lerp(qGreen(old), qGreen(target)),
                    lerp(qBlue(old), qBlue(target)), lerp(a, qAlpha(target)));
                break;
            }
            case paintops::PaintMode::Unpaint: {
                const int k = 255 - v;
                now = qRgba(qRed(old) * k / 255, qGreen(old) * k / 255, qBlue(old) * k / 255,
                    a * k / 255);
                break;
            }
            }
            if (now != old) {
                row[x] = now;
                changed = true;
            }
        }
    }
    return changed;
}

// ---- Fill operations -----------------------------------------------------------------

namespace {

// `covered` (optional, the size of the reference image): zones a lasso or
// scribble already filled; a seed inside one is skipped, a new zone is added.
paintops::Result referBitmapFill(ArtContent &art, const TargetInfo &t, const FillContext &c,
    const QPointF &stage, const FillSettings &s, QImage *covered = nullptr)
{
    using paintops::PaintMode;
    paintops::Result r;
    if (covered && !c.referImage.isNull()) {
        const QPoint sp(int(std::floor(stage.x() - c.referOrigin.x())),
            int(std::floor(stage.y() - c.referOrigin.y())));
        if (covered->rect().contains(sp) && covered->constScanLine(sp.y())[sp.x()]) {
            r.error = tr("This area is already filled.");
            return r;
        }
    }
    bool painted = false;
    const BitmapCanvas &bm = art.bitmap;
    if (!bm.isNull() && bm.image.format() == QImage::Format_ARGB32_Premultiplied) {
        const QPointF px = bm.toPixel(t.toLocal.map(stage));
        const QPoint sp(int(std::floor(px.x())), int(std::floor(px.y())));
        if (bm.image.rect().contains(sp))
            painted = qAlpha(bm.image.pixel(sp)) >= 8;
    }
    if (s.mode == PaintMode::Unpaint && !painted) {
        r.error = tr("There is nothing to unpaint here.");
        return r;
    }
    if (s.mode == PaintMode::PaintUnpainted && painted) {
        r.error = tr("This area is already painted.");
        return r;
    }
    if (s.mode == PaintMode::Repaint && !painted) {
        r.error = tr("There is nothing to repaint here.");
        return r;
    }
    const ReferRegion region = referRegion(c.referImage, c.referOrigin, stage, s.tolerance,
        int(std::lround(s.gapStage)), s.areaScale, s.narrow, s.region);
    if (!region.error.isEmpty()) {
        r.error = region.error;
        return r;
    }
    const PaintMode eff = (s.mode == PaintMode::Paint && painted) ? PaintMode::Repaint : s.mode;
    if (!applyRegionToBitmap(art, region.mask, t.toStage, eff, c.palettes.colorOf(s.color))) {
        r.error = tr("Nothing to change here.");
        return r;
    }
    if (covered) {
        const QRectF b = region.mask.bounds();
        const int ox = int(std::lround(region.mask.origin.x() - c.referOrigin.x()));
        const int oy = int(std::lround(region.mask.origin.y() - c.referOrigin.y()));
        for (int y = 0; y < region.mask.alpha.height(); ++y) {
            const int ty = y + oy;
            if (ty < 0 || ty >= covered->height())
                continue;
            const uchar *m = region.mask.alpha.constScanLine(y);
            uchar *d = covered->scanLine(ty);
            for (int x = 0; x < region.mask.alpha.width(); ++x) {
                const int tx = x + ox;
                if (m[x] >= 128 && tx >= 0 && tx < covered->width())
                    d[tx] = 255;
            }
        }
        Q_UNUSED(b)
    }
    if (eff == PaintMode::Unpaint)
        ++r.removed;
    else if (eff == PaintMode::Repaint)
        ++r.recoloured;
    else
        ++r.created;
    return r;
}

// Vector params with the boundaries of the layers the fill refers to.
struct VectorFillData {
    paintops::Params p;
    QVector<QPainterPath> shapes;
    QVector<QPolygonF> thin;
};

void vectorData(
    VectorFillData &v, const TargetInfo &t, const FillContext &c, const FillSettings &s)
{
    v.p = paramsFor(t, s);
    v.p.cancel = c.cancel;
    if (s.refer != Refer::Editing && c.scene) {
        collectReferBoundaries(*c.scene, c.frame, s.refer, c.scene->findLayer(t.layer),
            t.toLocal, v.shapes, v.thin);
        v.p.extraShapes = &v.shapes;
        v.p.extraThin = &v.thin;
        v.p.ownBoundaries = s.refer != Refer::Reference;
    }
}

} // namespace

namespace {
paintops::Result fillAtImpl(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QPointF &stage, const FillSettings &s, QImage *covered)
{
    using paintops::PaintMode;
    ArtContent &art = targetArt(d, t);
    const QPointF local = t.toLocal.map(stage);
    if (t.mode == ArtMode::Bitmap) {
        if (s.refer == Refer::Editing) {
            paintops::Params p = paramsFor(t, s);
            return paintops::bitmapFill(art, local, p, c.palettes);
        }
        return referBitmapFill(art, t, c, stage, s, covered);
    }
    paintops::Result r;
    const bool strokeMode = s.mode == PaintMode::Paint || s.mode == PaintMode::Repaint;
    if (strokeMode && s.recolourStrokes) {
        const double tol = s.recolourTolStage / std::max(1e-6, t.stageScale);
        bool prot = false;
        if (paintops::recolourStrokeAt(art, c.palettes, local, tol, s.color, &prot)) {
            if (prot) {
                ++r.protectedSkipped;
                r.error = tr("The colour of this line is protected.");
            } else {
                ++r.recoloured;
            }
            return r;
        }
    }
    VectorFillData v;
    vectorData(v, t, c, s);
    return paintops::paintPoint(d, t.art, c.palettes, local, v.p, t.subLayer);
}
} // namespace

paintops::Result fillAt(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QPointF &stage, const FillSettings &s)
{
    return fillAtImpl(d, t, c, stage, s, nullptr);
}

paintops::Result fillLasso(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QVector<QPointF> &stagePolygon, const FillSettings &s)
{
    paintops::Result total;
    QPolygonF lasso;
    for (const QPointF &p : stagePolygon)
        lasso << t.toLocal.map(p);
    if (t.mode == ArtMode::Vector) {
        VectorFillData v;
        vectorData(v, t, c, s);
        return paintops::paintLasso(d, t.art, c.palettes, lasso, v.p, t.subLayer);
    }
    // Bitmap: seeds on a grid across the lasso (stage coordinates), skipping
    // the ones a region already filled.
    QPainterPath lp;
    QPolygonF stagePoly;
    for (const QPointF &p : stagePolygon)
        stagePoly << p;
    lp.addPolygon(stagePoly);
    lp.closeSubpath();
    const QRectF box = stagePoly.boundingRect();
    const double step = std::max(std::max(box.width(), box.height()) / 16.0, 2.0);
    QImage covered;
    if (s.refer != Refer::Editing && !c.referImage.isNull()) {
        covered = QImage(c.referImage.size(), QImage::Format_Grayscale8);
        covered.fill(0);
    }
    for (double y = box.top() + step / 2; y < box.bottom(); y += step)
        for (double x = box.left() + step / 2; x < box.right(); x += step) {
            if (c.cancel && c.cancel->load()) {
                total.error = tr("The fill was cancelled.");
                return total;
            }
            const QPointF seed(x, y);
            if (!lp.contains(seed))
                continue;
            const paintops::Result r
                = fillAtImpl(d, t, c, seed, s, covered.isNull() ? nullptr : &covered);
            if (r.changes() > 0)
                addResult(total, r);
            else if (total.error.isEmpty())
                total.error = r.error;
        }
    if (total.changes() > 0)
        total.error.clear();
    if (total.changes() == 0 && total.error.isEmpty())
        total.error = tr("No closed area found inside the selection.");
    return total;
}

paintops::Result fillZonesAt(Drawing &d, const TargetInfo &t, const FillContext &c,
    const QVector<QPointF> &stagePoints, const FillSettings &sIn)
{
    using paintops::PaintMode;
    FillSettings s = sIn;
    s.recolourStrokes = false;
    // Bitmap zones are filled once: a point on paint (a line, or a zone filled
    // earlier in this scribble) is skipped.
    if (t.mode == ArtMode::Bitmap)
        s.mode = PaintMode::PaintUnpainted;
    paintops::Result total;
    QImage covered;
    if (s.refer != Refer::Editing && !c.referImage.isNull()) {
        covered = QImage(c.referImage.size(), QImage::Format_Grayscale8);
        covered.fill(0);
    }
    for (const QPointF &p : stagePoints) {
        if (c.cancel && c.cancel->load()) {
            total.error = tr("The fill was cancelled.");
            return total;
        }
        paintops::Result r = fillAtImpl(d, t, c, p, s, covered.isNull() ? nullptr : &covered);
        // Points on lines and in zones that are not closed are expected.
        if (r.changes() > 0)
            addResult(total, r);
        else if (total.error.isEmpty())
            total.error = r.error;
    }
    if (total.changes() > 0)
        total.error.clear();
    return total;
}

QVector<QPointF> resamplePolyline(const QVector<QPointF> &points, double step)
{
    QVector<QPointF> out;
    if (points.isEmpty())
        return out;
    step = std::max(0.5, step);
    out.push_back(points.first());
    double carry = 0;
    for (int i = 1; i < points.size(); ++i) {
        const QLineF seg(points[i - 1], points[i]);
        const double len = seg.length();
        double t = step - carry;
        while (t <= len) {
            out.push_back(seg.pointAt(t / std::max(len, 1e-9)));
            t += step;
        }
        carry = len - (t - step);
    }
    if (out.last() != points.last())
        out.push_back(points.last());
    return out;
}

// ---- Prepared jobs ---------------------------------------------------------------------

std::shared_ptr<PreparedFill> prepareFill(
    Document &doc, const QVector<TargetInfo> &targets, Refer refer, const QString &text)
{
    auto job = std::make_shared<PreparedFill>();
    job->targets = targets;
    job->text = text;
    job->editSerial = doc.editSerial();
    for (const TargetInfo &t : targets) {
        const Layer *l = doc.layer(t.layer);
        const Drawing *d = l ? l->findDrawing(t.name) : nullptr;
        job->drawings.push_back(d ? *d : Drawing());
        detachDrawingPaths(job->drawings.back());
    }
    FillContext &c = job->ctx;
    c.palettes = doc.scene().palettes;
    c.frame = doc.currentFrame();
    c.currentLayer = doc.currentLayerUid();
    c.refer = refer;
    if (doc.hasSelection())
        c.selection = doc.selection();
    c.cancel = AsyncQueue::instance().cancelFlag();
    if (refer != Refer::Editing)
        c.scene = snapshotScene(doc.scene());
    return job;
}

FillOutcome runPrepared(PreparedFill &job, const ItemOp &op)
{
    FillOutcome out;
    FillContext &c = job.ctx;
    if (c.scene) {
        const QRectF area = selops::workArea(*c.scene);
        c.referImage = selops::renderReferScene(
            *c.scene, c.frame, c.scene->findLayer(c.currentLayer), c.refer, area);
        c.referOrigin = QPointF(selops::areaOrigin(area));
    }
    for (int i = 0; i < job.targets.size(); ++i) {
        const TargetInfo &t = job.targets[i];
        Drawing d = job.drawings[i];
        const Drawing before = d;
        const paintops::Result r = op(d, t, c);
        out.total.created += r.created;
        out.total.recoloured += r.recoloured;
        out.total.removed += r.removed;
        out.total.protectedSkipped += r.protectedSkipped;
        if (out.error.isEmpty())
            out.error = r.error;
        if (r.changes() <= 0)
            continue;
        bool changed = enforceBitmaps(d, before, t, c);
        if (!changed)
            changed = t.mode != ArtMode::Bitmap || anyVectorDiffers(d, before);
        if (!changed)
            continue;
        out.changed.push_back(i);
        out.drawings.push_back(d);
    }
    if (!out.changed.isEmpty())
        out.error.clear();
    return out;
}

bool commitFill(Document &doc, const PreparedFill &job, const FillOutcome &outcome, QString *why)
{
    auto fail = [&](const QString &m) {
        if (why)
            *why = m;
        return false;
    };
    if (outcome.changed.isEmpty())
        return fail(outcome.error.isEmpty() ? tr("Nothing to change here.") : outcome.error);
    if (doc.editSerial() != job.editSerial)
        return fail(tr("The drawing changed while the fill was running; the fill was dropped."));
    bool create = false;
    for (int idx : outcome.changed) {
        const TargetInfo &t = job.targets[idx];
        if (!doc.layer(t.layer))
            return fail(tr("The layer was removed while the fill was running."));
        create |= t.name.isEmpty();
    }
    const bool macro = outcome.changed.size() > 1 || create;
    if (macro)
        doc.beginMacro(job.text);
    for (int k = 0; k < outcome.changed.size(); ++k) {
        const TargetInfo &t = job.targets[outcome.changed[k]];
        Drawing d = outcome.drawings[k];
        if (t.name.isEmpty())
            d.name = doc.createDrawing(t.layer, job.ctx.frame);
        doc.setDrawing(t.layer, d, job.text);
    }
    if (macro)
        doc.endMacro();
    return true;
}

ArtContent &targetArt(Drawing &d, const TargetInfo &t)
{
    return t.subLayer ? d.subArt[t.subLayer] : d.layer(t.art);
}

std::function<std::function<void()>()> makeFillWork(Document &doc,
    const QVector<TargetInfo> &targets, Refer refer, const QString &text, const ItemOp &op,
    const DoneFn &done)
{
    std::shared_ptr<PreparedFill> job = prepareFill(doc, targets, refer, text);
    QPointer<Document> docPtr(&doc);
    return [job, op, docPtr, done]() -> std::function<void()> {
        auto outcome = std::make_shared<FillOutcome>(runPrepared(*job, op));
        return [job, outcome, docPtr, done]() {
            if (!docPtr)
                return;
            QString why;
            const bool ok = commitFill(*docPtr, *job, *outcome, &why);
            if (done)
                done(ok, *outcome, why);
        };
    };
}

bool runFillSync(Document &doc, const QVector<TargetInfo> &targets, Refer refer,
    const QString &text, const ItemOp &op, FillOutcome *outcome, QString *why)
{
    bool ok = false;
    auto work = makeFillWork(doc, targets, refer, text, op,
        [&](bool good, const FillOutcome &o, const QString &w) {
            ok = good;
            if (outcome)
                *outcome = o;
            if (why)
                *why = w;
        });
    if (auto apply = work())
        apply();
    return ok;
}

// ---- Background queue ----------------------------------------------------------------------

struct AsyncQueue::Impl {
    QFutureWatcher<Apply> watcher;
};

AsyncQueue::AsyncQueue(QObject *parent)
    : QObject(parent)
    , d(new Impl)
{
    connect(&d->watcher, &QFutureWatcher<Apply>::finished, this, &AsyncQueue::finished);
}

AsyncQueue &AsyncQueue::instance()
{
    static AsyncQueue *q = new AsyncQueue(QCoreApplication::instance());
    return *q;
}

bool AsyncQueue::submit(Prepare prepare)
{
    if (m_pending.size() >= kMaxQueued)
        return false;
    m_pending.push_back(std::move(prepare));
    if (!m_running)
        startNext();
    return true;
}

void AsyncQueue::startNext()
{
    while (!m_pending.isEmpty()) {
        Prepare p = m_pending.takeFirst();
        m_cancel = false;
        Work w = p();
        if (!w)
            continue;
        m_running = true;
        d->watcher.setFuture(QtConcurrent::run(QThreadPool::globalInstance(), [w]() { return w(); }));
        return;
    }
    if (!m_running)
        emit idle();
}

void AsyncQueue::finished()
{
    Apply apply;
    try {
        apply = d->watcher.result();
    } catch (...) {
    }
    const bool cancelled = m_cancel.load();
    m_running = false;
    if (apply && !cancelled)
        apply();
    if (!m_running)
        startNext();
}

void AsyncQueue::cancelAll()
{
    m_pending.clear();
    if (m_running)
        m_cancel = true;
}

bool AsyncQueue::waitIdle(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (busy() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    return !busy();
}

} // namespace wp::fillops
