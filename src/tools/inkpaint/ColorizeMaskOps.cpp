#include "tools/inkpaint/ColorizeMaskOps.h"

#include "geom/StrokeGeometry.h"
#include "render/AlphaLock.h"
#include "render/Renderer.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPen>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <queue>
#include <vector>

namespace wp::colorizemask {

namespace {

    constexpr int kMaxSide = 4096;
    constexpr qint64 kMaxPixels = qint64(16) * 1024 * 1024;

    QString tr(const char *s, const char *disambig = nullptr, int n = -1)
    {
        return QCoreApplication::translate("wp::ColorizeMask", s, disambig, n);
    }

    int lumaOf(QRgb unp)
    {
        return (qRed(unp) * 54 + qGreen(unp) * 183 + qBlue(unp) * 19) >> 8;
    }

    // Detects whether `img` has an opaque light paper background (e.g. scanned roughs)
    // vs transparent background (digital roughs). Inspects the tight opaque rect
    // because the solver pads `lineImage` with transparent margin.
    bool hasOpaqueLightBackground(const QImage &img)
    {
        const int w = img.width();
        const int h = img.height();
        if (w <= 0 || h <= 0)
            return false;
        int minX = w, minY = h, maxX = -1, maxY = -1;
        for (int y = 0; y < h; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                if (qAlpha(row[x]) >= 200) {
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                }
            }
        }
        if (maxX - minX < 8 || maxY - minY < 8)
            return false;
        int total = 0;
        int opaqueLight = 0;
        auto sample = [&](int x, int y) {
            ++total;
            const QRgb pm = reinterpret_cast<const QRgb *>(img.constScanLine(y))[x];
            if (qAlpha(pm) < 200)
                return;
            const QRgb unp = qUnpremultiply(pm);
            if (lumaOf(unp) >= 210)
                ++opaqueLight;
        };
        const int bw = maxX - minX + 1;
        const int bh = maxY - minY + 1;
        const int stepX = std::max(1, bw / 64);
        const int stepY = std::max(1, bh / 64);
        for (int x = minX; x <= maxX; x += stepX) {
            sample(x, minY);
            sample(x, maxY);
        }
        for (int y = minY; y <= maxY; y += stepY) {
            sample(minX, y);
            sample(maxX, y);
        }
        return total > 0 && opaqueLight * 4 >= total * 3;
    }

    // Builds a per-pixel line barrier strength in [0..255].
    std::vector<uint8_t> buildBarrierStrength(const QImage &lineImage)
    {
        const int w = lineImage.width();
        const int h = lineImage.height();
        std::vector<uint8_t> strength(size_t(w) * size_t(h), 0);
        if (w <= 0 || h <= 0)
            return strength;

        const QImage img = lineImage.format() == QImage::Format_ARGB32_Premultiplied
            ? lineImage
            : lineImage.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const bool paperBg = hasOpaqueLightBackground(img);

        for (int y = 0; y < h; ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            uint8_t *dst = strength.data() + size_t(y) * size_t(w);
            for (int x = 0; x < w; ++x) {
                const QRgb pm = row[x];
                const int a = qAlpha(pm);
                if (a == 0)
                    continue;
                if (paperBg) {
                    const QRgb unp = qUnpremultiply(pm);
                    const int darkness = 255 - lumaOf(unp);
                    dst[x] = uint8_t(std::clamp((darkness * a) / 255, 0, 255));
                } else {
                    // Digital roughs on transparent canvas: alpha is the primary barrier
                    // (works for black, blue, red, or grey pencil roughs alike).
                    dst[x] = uint8_t(a);
                }
            }
        }
        return strength;
    }

    // Separable O(W*H) morphological dilation / erosion on a binary mask (0 or 1).
    // `erodeMode == true` treats out-of-bounds pixels as 0 so borders don't seal.
    std::vector<uint8_t> morphOp(
        const std::vector<uint8_t> &src, int w, int h, int radius, bool erodeMode)
    {
        if (radius <= 0 || w <= 0 || h <= 0)
            return src;
        const int win = 2 * radius + 1;
        std::vector<uint8_t> tmp(size_t(w) * size_t(h), 0);
        std::vector<uint8_t> dst(size_t(w) * size_t(h), 0);

        // Horizontal pass.
        for (int y = 0; y < h; ++y) {
            const uint8_t *inRow = src.data() + size_t(y) * size_t(w);
            uint8_t *outRow = tmp.data() + size_t(y) * size_t(w);
            int sum = 0;
            for (int x = 0; x <= std::min(radius, w - 1); ++x)
                sum += inRow[x] ? 1 : 0;
            for (int x = 0; x < w; ++x) {
                outRow[x] = erodeMode ? uint8_t(sum == win ? 1 : 0) : uint8_t(sum > 0 ? 1 : 0);
                const int rem = x - radius;
                const int add = x + radius + 1;
                if (rem >= 0)
                    sum -= inRow[rem] ? 1 : 0;
                if (add < w)
                    sum += inRow[add] ? 1 : 0;
            }
        }

        // Vertical pass.
        for (int x = 0; x < w; ++x) {
            int sum = 0;
            for (int y = 0; y <= std::min(radius, h - 1); ++y)
                sum += tmp[size_t(y) * size_t(w) + size_t(x)] ? 1 : 0;
            for (int y = 0; y < h; ++y) {
                dst[size_t(y) * size_t(w) + size_t(x)]
                    = erodeMode ? uint8_t(sum == win ? 1 : 0) : uint8_t(sum > 0 ? 1 : 0);
                const int rem = y - radius;
                const int add = y + radius + 1;
                if (rem >= 0)
                    sum -= tmp[size_t(rem) * size_t(w) + size_t(x)] ? 1 : 0;
                if (add < h)
                    sum += tmp[size_t(add) * size_t(w) + size_t(x)] ? 1 : 0;
            }
        }
        return dst;
    }

    std::vector<uint8_t> closeGaps(const std::vector<uint8_t> &binary, int w, int h, int radius)
    {
        if (radius <= 0)
            return binary;
        const std::vector<uint8_t> dilated = morphOp(binary, w, h, radius, false);
        return morphOp(dilated, w, h, radius, true);
    }

    QRect tightOpaqueRect(const QImage &img)
    {
        if (img.isNull())
            return {};
        int minX = img.width(), minY = img.height(), maxX = -1, maxY = -1;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(row[x]) == 0)
                    continue;
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
        if (maxX < 0)
            return {};
        return QRect(minX, minY, maxX - minX + 1, maxY - minY + 1);
    }

    bool bitmapsSemanticallyEqual(const BitmapCanvas &a, const BitmapCanvas &b)
    {
        const QRect ra = a.isNull() ? QRect() : tightOpaqueRect(a.image);
        const QRect rb = b.isNull() ? QRect() : tightOpaqueRect(b.image);
        if (ra.isEmpty() && rb.isEmpty())
            return true;
        if (ra.isEmpty() != rb.isEmpty())
            return false;
        if (std::abs(a.scale - b.scale) > 1e-9 || ra.size() != rb.size())
            return false;
        const QPointF posA = a.origin + QPointF(ra.topLeft()) * a.scale;
        const QPointF posB = b.origin + QPointF(rb.topLeft()) * b.scale;
        if (std::abs(posA.x() - posB.x()) > 1e-4 || std::abs(posA.y() - posB.y()) > 1e-4)
            return false;
        for (int y = 0; y < ra.height(); ++y) {
            const QRgb *rowA
                = reinterpret_cast<const QRgb *>(a.image.constScanLine(ra.y() + y)) + ra.x();
            const QRgb *rowB
                = reinterpret_cast<const QRgb *>(b.image.constScanLine(rb.y() + y)) + rb.x();
            if (std::memcmp(rowA, rowB, size_t(ra.width()) * sizeof(QRgb)) != 0)
                return false;
        }
        return true;
    }

    // Collects the bounds of line art on `drawing` (and optional extra refer layers)
    // in target drawing-local coordinates.
    struct LineSource {
        const Layer *layer = nullptr;
        const Drawing *drawing = nullptr;
        QTransform toTargetLocal;
    };

    QVector<LineSource> collectLineSources(const Scene &scene, const Layer &targetLayer,
        const Drawing &targetDrawing, int frame, fillops::Refer refer)
    {
        QVector<LineSource> out;
        out.push_back({ &targetLayer, &targetDrawing, QTransform() });
        if (refer == fillops::Refer::Editing)
            return out;

        bool ok = false;
        const QTransform invTarget = targetLayer.worldTransform(frame).inverted(&ok);
        if (!ok)
            return out;

        for (const Layer *l : scene.drawingLayers()) {
            if (!l || l == &targetLayer || !l->isEffectivelyVisible() || l->selectionStore
                || l->correction.has_value())
                continue;
            if (refer == fillops::Refer::Reference ? !l->reference : l->draft)
                continue;
            const Drawing *od = l->drawingAt(l->sourceFrame(frame));
            if (!od)
                continue;
            out.push_back({ l, od, l->worldTransform(frame) * invTarget });
        }
        return out;
    }

    QRectF lineSourceBounds(const LineSource &ls, bool includeRoughSubLayers)
    {
        QRectF local;
        auto unite = [&](const QRectF &r) {
            if (!r.isEmpty())
                local = local.isEmpty() ? r : local.united(r);
        };
        unite(ls.drawing->layer(ArtLayer::Line).bounds());
        unite(ls.drawing->layer(ArtLayer::Overlay).bounds());
        for (const SubLayerDef &sub : ls.layer->subLayers) {
            if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                || sub.role == SubLayerDef::Role::ColorizeMask)
                continue;
            if (sub.role == SubLayerDef::Role::Rough && !includeRoughSubLayers)
                continue;
            if (sub.anchor != ArtLayer::Line && sub.anchor != ArtLayer::Overlay)
                continue;
            const auto it = ls.drawing->subArt.find(sub.uid);
            if (it != ls.drawing->subArt.end())
                unite(it->second.bounds());
        }
        if (local.isEmpty())
            return {};
        return ls.toTargetLocal.isIdentity() ? local : ls.toTargetLocal.mapRect(local);
    }

    void drawLineSource(QPainter &p, const LineSource &ls, const PaletteList &palettes,
        bool includeRoughSubLayers, const QTransform &localToPx)
    {
        p.save();
        p.setTransform(ls.toTargetLocal * localToPx);
        DrawingStyle style;
        style.opacity = 1.0;
        Renderer::drawArt(p, ls.drawing->layer(ArtLayer::Line), palettes, style);
        for (const SubLayerDef &sub : ls.layer->subLayers) {
            if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                || sub.role == SubLayerDef::Role::ColorizeMask)
                continue;
            if (sub.role == SubLayerDef::Role::Rough && !includeRoughSubLayers)
                continue;
            if (sub.anchor != ArtLayer::Line)
                continue;
            const auto it = ls.drawing->subArt.find(sub.uid);
            if (it != ls.drawing->subArt.end())
                Renderer::drawArt(p, it->second, palettes, style);
        }
        Renderer::drawArt(p, ls.drawing->layer(ArtLayer::Overlay), palettes, style);
        for (const SubLayerDef &sub : ls.layer->subLayers) {
            if (!sub.visible || sub.role == SubLayerDef::Role::Notes
                || sub.role == SubLayerDef::Role::ColorizeMask)
                continue;
            if (sub.role == SubLayerDef::Role::Rough && !includeRoughSubLayers)
                continue;
            if (sub.anchor != ArtLayer::Overlay)
                continue;
            const auto it = ls.drawing->subArt.find(sub.uid);
            if (it != ls.drawing->subArt.end())
                Renderer::drawArt(p, it->second, palettes, style);
        }
        p.restore();
    }

    // Finds or appends `c` to `paletteColors` and returns its solver label (>= 2).
    uint16_t registerColourLabel(QVector<QColor> &paletteColors, const QColor &c)
    {
        const QColor solid(c.red(), c.green(), c.blue(), 255);
        for (int i = 0; i < paletteColors.size(); ++i) {
            if (paletteColors[i].rgb() == solid.rgb())
                return uint16_t(i + 2);
        }
        if (paletteColors.size() >= 65500)
            return uint16_t(paletteColors.size() + 1);
        paletteColors.push_back(solid);
        return uint16_t(paletteColors.size() + 1);
    }

    // Rasterizes Colorize Mask key strokes (vector strokes + optional bitmap pixels)
    // into a label buffer aligned with the solver pixel grid.
    bool rasterizeKeySeeds(const ArtContent &maskArt, const PaletteList &palettes, int w, int h,
        const QTransform &localToPx, QVector<uint16_t> &seedLabels, QVector<QColor> &paletteColors)
    {
        seedLabels.fill(0, w * h);
        paletteColors.clear();
        bool anySeed = false;

        // 1. Optional bitmap scribbles painted directly on the Colorize Mask sub-layer.
        if (!maskArt.bitmap.isNull() && maskArt.bitmap.scale > 0.0) {
            QImage bmMapped(w, h, QImage::Format_ARGB32_Premultiplied);
            bmMapped.fill(Qt::transparent);
            {
                QPainter p(&bmMapped);
                p.setRenderHint(QPainter::Antialiasing, false);
                p.setRenderHint(QPainter::SmoothPixmapTransform, false);
                const QTransform srcPxToLocal
                    = QTransform::fromScale(maskArt.bitmap.scale, maskArt.bitmap.scale)
                    * QTransform::fromTranslate(maskArt.bitmap.origin.x(), maskArt.bitmap.origin.y());
                p.setTransform(srcPxToLocal * localToPx);
                p.drawImage(0, 0, maskArt.bitmap.image);
            }
            for (int y = 0; y < h; ++y) {
                const QRgb *row = reinterpret_cast<const QRgb *>(bmMapped.constScanLine(y));
                for (int x = 0; x < w; ++x) {
                    if (qAlpha(row[x]) < 64)
                        continue;
                    const QRgb unp = qUnpremultiply(row[x]);
                    const uint16_t lbl
                        = registerColourLabel(paletteColors, QColor(qRed(unp), qGreen(unp), qBlue(unp)));
                    seedLabels[y * w + x] = lbl;
                    anySeed = true;
                }
            }
        }

        // 2. Editable vector key strokes (later strokes override earlier ones where they overlap).
        if (!maskArt.strokes.isEmpty()) {
            QImage strokeMask(w, h, QImage::Format_Alpha8);
            const double scaleFactor = std::sqrt(std::abs(localToPx.determinant()));
            for (const VectorStroke &s : maskArt.strokes) {
                if (!s.isValid())
                    continue;
                uint16_t lbl = 1; // Transparent key stroke
                if (!isTransparentKeyStroke(s)) {
                    const QColor col = palettes.colorOf(s.color);
                    lbl = col.alpha() < 8 ? uint16_t(1) : registerColourLabel(paletteColors, col);
                }

                strokeMask.fill(0);
                {
                    QPainter p(&strokeMask);
                    p.setRenderHint(QPainter::Antialiasing, false);
                    p.setTransform(localToPx);
                    const double widthLocal = std::max(1.0 / std::max(1e-6, scaleFactor), double(s.width));
                    QPen pen(Qt::white, widthLocal, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                    p.setPen(pen);
                    if (s.points.size() == 1) {
                        p.setBrush(Qt::white);
                        p.setPen(Qt::NoPen);
                        const double r = widthLocal * 0.5;
                        p.drawEllipse(s.points[0].pos, r, r);
                    } else {
                        QPainterPath path;
                        path.moveTo(s.points[0].pos);
                        for (int i = 1; i < s.points.size(); ++i)
                            path.lineTo(s.points[i].pos);
                        if (s.closed)
                            path.closeSubpath();
                        p.drawPath(path);
                    }
                }
                for (int y = 0; y < h; ++y) {
                    const uchar *row = strokeMask.constScanLine(y);
                    for (int x = 0; x < w; ++x) {
                        if (row[x] >= 128) {
                            seedLabels[y * w + x] = lbl;
                            anySeed = true;
                        }
                    }
                }
            }
        }
        return anySeed;
    }

    struct TargetDrawing {
        Uid layerUid = 0;
        Uid maskSubUid = 0;
        QString drawingName;
        int frame = 0;
    };

    QVector<TargetDrawing> collectTargets(const Document &doc, fillops::ApplyTo to, QString *why)
    {
        QVector<TargetDrawing> out;
        auto fail = [&](const QString &msg) {
            if (why)
                *why = msg;
            return QVector<TargetDrawing>();
        };

        auto layerEditable = [](const Layer *l) {
            return l && l->isDrawingLayer() && !l->selectionStore && l->fileSource.isEmpty()
                && !l->isEffectivelyLocked() && l->isEffectivelyVisible();
        };

        const int curFrame = doc.currentFrame();
        QSet<QString> seen;
        auto addIfValid = [&](const Layer *l, Uid maskUid, const QString &name, int frame) {
            if (!l || !maskUid || name.isEmpty() || !l->findDrawing(name))
                return;
            const QString key = QStringLiteral("%1:%2").arg(l->uid).arg(name);
            if (seen.contains(key))
                return;
            seen.insert(key);
            out.push_back({ l->uid, maskUid, name, frame });
        };

        if (to == fillops::ApplyTo::VisibleLayers) {
            const Layer *solo = doc.layer(doc.viewOptions().soloLayer);
            for (const Layer *l : doc.scene().drawingLayers()) {
                if (!layerEditable(l) || (solo && !solo->soloIncludes(l)))
                    continue;
                const Uid maskUid = findMaskSubLayer(*l);
                if (!maskUid)
                    continue;
                if (const SubLayerDef *sub = l->subLayer(maskUid); sub && sub->locked)
                    continue;
                addIfValid(l, maskUid, l->drawingNameAt(l->sourceFrame(curFrame)), curFrame);
            }
            if (out.isEmpty())
                return fail(tr("No editable layers with a Colorize Mask were found at this frame."));
            return out;
        }

        if (to == fillops::ApplyTo::CellRange) {
            const CellSelection sel = doc.effectiveCellSelection();
            for (Uid uid : sel.layers) {
                const Layer *l = doc.layer(uid);
                if (!layerEditable(l))
                    continue;
                const Uid maskUid = findMaskSubLayer(*l);
                if (!maskUid)
                    continue;
                if (const SubLayerDef *sub = l->subLayer(maskUid); sub && sub->locked)
                    continue;
                const int a = std::max(0, sel.from);
                const int b = std::min(doc.scene().frameCount - 1, sel.to);
                for (int f = a; f <= b; ++f)
                    addIfValid(l, maskUid, l->drawingNameAt(l->sourceFrame(f)), f);
            }
            if (out.isEmpty())
                return fail(tr("No editable cels with a Colorize Mask in the selected cells."));
            return out;
        }

        const Layer *cur = doc.currentLayer();
        if (!cur || !cur->isDrawingLayer() || cur->selectionStore)
            return fail(tr("Select an editable drawing layer first."));
        if (cur->isEffectivelyLocked())
            return fail(tr("The layer \"%1\" is locked.").arg(cur->name));
        if (!cur->isEffectivelyVisible())
            return fail(tr("The layer \"%1\" is hidden.").arg(cur->name));
        if (!cur->fileSource.isEmpty())
            return fail(tr("The layer \"%1\" is file-linked and cannot be edited.").arg(cur->name));

        const Uid maskUid = findMaskSubLayer(*cur);
        if (!maskUid)
            return fail(tr("This layer has no Colorize Mask yet. Paint colour scribbles with the "
                           "Colorize Mask tool first."));
        if (const SubLayerDef *sub = cur->subLayer(maskUid); sub && sub->locked)
            return fail(tr("The Colorize Mask sub-layer is locked."));

        const QString curName = cur->drawingNameAt(cur->sourceFrame(curFrame));
        if (to == fillops::ApplyTo::Current) {
            if (curName.isEmpty() || !cur->findDrawing(curName))
                return fail(tr("There is no drawing in this cell."));
            addIfValid(cur, maskUid, curName, curFrame);
            return out;
        }

        if (!curName.isEmpty())
            addIfValid(cur, maskUid, curName, curFrame);
        for (int f = 0; f < doc.scene().frameCount; ++f)
            addIfValid(cur, maskUid, cur->drawingNameAt(cur->sourceFrame(f)), f);
        for (const QString &name : cur->drawingNames())
            addIfValid(cur, maskUid, name, curFrame);
        if (out.isEmpty())
            return fail(tr("There are no drawings on this layer."));
        return out;
    }

} // namespace

Uid findMaskSubLayer(const Layer &layer)
{
    for (const SubLayerDef &d : layer.subLayers) {
        if (d.role == SubLayerDef::Role::ColorizeMask)
            return d.uid;
    }
    return 0;
}

Uid ensureMaskSubLayer(Document &doc, Uid layerUid)
{
    Layer *l = doc.layer(layerUid);
    if (!l || !l->isDrawingLayer() || l->selectionStore || !l->fileSource.isEmpty()
        || l->isEffectivelyLocked())
        return 0;
    if (const Uid existing = findMaskSubLayer(*l))
        return existing;
    const Uid uid = doc.addSubLayer(layerUid, tr("Colorize Mask"),
        SubLayerDef::Role::ColorizeMask, ArtLayer::Overlay, ArtMode::Vector);
    if (uid) {
        doc.modifySubLayer(layerUid, uid, tr("Configure Colorize Mask"),
            [](SubLayerDef &d) { d.opacity = 0.85; });
    }
    return uid;
}

bool setKeyStrokesVisible(Document &doc, Uid layerUid, bool visible)
{
    Layer *l = doc.layer(layerUid);
    if (!l)
        return false;
    const Uid maskUid = findMaskSubLayer(*l);
    if (!maskUid)
        return false;
    const SubLayerDef *sub = l->subLayer(maskUid);
    if (!sub || sub->visible == visible)
        return false;
    doc.modifySubLayer(layerUid, maskUid,
        visible ? tr("Show Colorize Key Strokes") : tr("Hide Colorize Key Strokes"),
        [visible](SubLayerDef &d) { d.visible = visible; });
    return true;
}

VectorStroke makeTransparentStroke(const QVector<QPointF> &localPoints, double width)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Invisible;
    s.color = 0;
    s.width = float(std::max(1.0, width));
    s.minWidth = s.width;
    s.smooth = true;
    for (const QPointF &pt : localPoints) {
        StrokePoint sp;
        sp.pos = pt;
        s.points.push_back(sp);
    }
    return s;
}

QImage solveFlats(const QImage &lineImage, const QVector<uint16_t> &seedLabels,
    const QVector<QColor> &paletteColors, const Options &options)
{
    const int w = lineImage.width();
    const int h = lineImage.height();
    const size_t total = size_t(w) * size_t(h);
    if (w <= 0 || h <= 0 || size_t(seedLabels.size()) != total)
        return {};

    const int lineThr = std::clamp(options.lineThreshold, 1, 255);
    const int gapR = std::clamp(options.gapClose, 0, 24);
    const std::vector<uint8_t> rawStrength = buildBarrierStrength(lineImage);

    // Binary line mask + morphological gap closing for sketchy/broken lines.
    std::vector<uint8_t> binaryLine(total, 0);
    int lineMinX = w, lineMinY = h, lineMaxX = -1, lineMaxY = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = size_t(y) * size_t(w) + size_t(x);
            if (rawStrength[idx] >= lineThr) {
                binaryLine[idx] = 1;
                lineMinX = std::min(lineMinX, x);
                lineMaxX = std::max(lineMaxX, x);
                lineMinY = std::min(lineMinY, y);
                lineMaxY = std::max(lineMaxY, y);
            }
        }
    }
    const std::vector<uint8_t> closedLine = closeGaps(binaryLine, w, h, gapR);

    // Working copy of seeds (so we can optionally add auto-exterior transparent border seeds).
    std::vector<uint16_t> labels(total, 0);
    bool hasAnyColourSeed = false;
    bool hasExplicitTransparent = false;
    bool hasColourOutsideLineBox = false;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = size_t(y) * size_t(w) + size_t(x);
            const uint16_t lbl = seedLabels[qsizetype(idx)];
            if (lbl == 0)
                continue;
            labels[idx] = lbl;
            if (lbl == 1) {
                hasExplicitTransparent = true;
            } else {
                hasAnyColourSeed = true;
                if (lineMaxX >= 0
                    && (x < lineMinX || x > lineMaxX || y < lineMinY || y > lineMaxY)) {
                    hasColourOutsideLineBox = true;
                }
            }
        }
    }
    if (!hasAnyColourSeed && !hasExplicitTransparent)
        return {};

    // Auto exterior transparent: keep unseeded exterior around enclosed/rough
    // line art transparent automatically, while never overriding explicit
    // background colour scribbles placed outside the line art.
    if (options.autoExteriorTransparent && lineMaxX >= 0) {
        std::vector<uint8_t> exterior(total, 0);
        std::vector<int> stack;
        stack.reserve(size_t(w + h) * 2);
        auto tryPush = [&](int x, int y) {
            const size_t idx = size_t(y) * size_t(w) + size_t(x);
            if (!exterior[idx] && !closedLine[idx]) {
                exterior[idx] = 1;
                stack.push_back(int(idx));
            }
        };
        for (int x = 0; x < w; ++x) {
            tryPush(x, 0);
            tryPush(x, h - 1);
        }
        for (int y = 0; y < h; ++y) {
            tryPush(0, y);
            tryPush(w - 1, y);
        }
        bool exteriorHasColourSeed = false;
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            if (labels[size_t(cur)] >= 2)
                exteriorHasColourSeed = true;
            const int cx = cur % w;
            const int cy = cur / w;
            if (cx > 0)
                tryPush(cx - 1, cy);
            if (cx + 1 < w)
                tryPush(cx + 1, cy);
            if (cy > 0)
                tryPush(cx, cy - 1);
            if (cy + 1 < h)
                tryPush(cx, cy + 1);
        }

        const bool seedBorderTransparent = !exteriorHasColourSeed
            || (!hasExplicitTransparent && options.limitToLineBounds && !hasColourOutsideLineBox);
        if (seedBorderTransparent) {
            auto seedBorder = [&](int x, int y) {
                const size_t idx = size_t(y) * size_t(w) + size_t(x);
                if (labels[idx] == 0 && !closedLine[idx])
                    labels[idx] = 1;
            };
            for (int x = 0; x < w; ++x) {
                seedBorder(x, 0);
                seedBorder(x, h - 1);
            }
            for (int y = 0; y < h; ++y) {
                seedBorder(0, y);
                seedBorder(w - 1, y);
            }
        }
    }

    // Multi-label competitive geodesic Dijkstra (8-connected):
    // Open space expands cheaply (10/14), rough texture adds light resistance,
    // closed gap bridges add strong wall cost, and solid lines add steep barrier
    // cost so colours meet dead-center inside rough lines with zero halo!
    struct Node {
        uint32_t dist;
        int idx;
        // Keep tied boundaries identical across STL heap implementations.
        bool operator>(const Node &o) const
        {
            return dist == o.dist ? idx > o.idx : dist > o.dist;
        }
    };

    std::vector<uint32_t> dist(total, std::numeric_limits<uint32_t>::max());
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> pq;

    for (size_t i = 0; i < total; ++i) {
        if (labels[i] != 0) {
            dist[i] = 0;
            pq.push({ 0, int(i) });
        }
    }

    static constexpr int kDx[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
    static constexpr int kDy[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };
    static constexpr uint32_t kBase[8] = { 10, 10, 10, 10, 14, 14, 14, 14 };

    while (!pq.empty()) {
        const Node cur = pq.top();
        pq.pop();
        if (cur.dist != dist[size_t(cur.idx)])
            continue;
        const uint16_t curLbl = labels[size_t(cur.idx)];
        const int cx = cur.idx % w;
        const int cy = cur.idx / w;

        for (int dir = 0; dir < 8; ++dir) {
            const int nx = cx + kDx[dir];
            const int ny = cy + kDy[dir];
            if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                continue;
            const size_t nIdx = size_t(ny) * size_t(w) + size_t(nx);
            const uint8_t rb = rawStrength[nIdx];
            uint32_t step = kBase[dir];
            if (rb >= lineThr)
                step += uint32_t(rb) * 24u;
            else if (closedLine[nIdx])
                step += 3500u;
            else if (rb > 0)
                step += uint32_t(rb) * 6u;

            const uint32_t nd = cur.dist + step;
            if (nd < dist[nIdx]) {
                dist[nIdx] = nd;
                labels[nIdx] = curLbl;
                pq.push({ nd, int(nIdx) });
            }
        }
    }

    // Edge grow / shrink: tuck flats further under thick rough lines (+),
    // or pull flats slightly back from edges (-).
    const int edgeGrow = std::clamp(options.edgeGrow, -2, 6);
    if (edgeGrow > 0) {
        std::vector<uint16_t> next = labels;
        for (int iter = 0; iter < edgeGrow; ++iter) {
            next = labels;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const size_t idx = size_t(y) * size_t(w) + size_t(x);
                    if (labels[idx] != 1 || rawStrength[idx] < lineThr)
                        continue;
                    uint16_t best = 0;
                    int bestCount = 0;
                    uint16_t cands[4];
                    int nCand = 0;
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + kDx[d];
                        const int ny = y + kDy[d];
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                            continue;
                        const uint16_t nl = labels[size_t(ny) * size_t(w) + size_t(nx)];
                        if (nl >= 2)
                            cands[nCand++] = nl;
                    }
                    for (int a = 0; a < nCand; ++a) {
                        int cnt = 1;
                        for (int b = a + 1; b < nCand; ++b)
                            if (cands[b] == cands[a])
                                ++cnt;
                        if (cnt > bestCount) {
                            bestCount = cnt;
                            best = cands[a];
                        }
                    }
                    if (best >= 2)
                        next[idx] = best;
                }
            }
            labels.swap(next);
        }
    } else if (edgeGrow < 0) {
        std::vector<uint16_t> next = labels;
        for (int iter = 0; iter < -edgeGrow; ++iter) {
            next = labels;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const size_t idx = size_t(y) * size_t(w) + size_t(x);
                    if (labels[idx] < 2)
                        continue;
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + kDx[d];
                        const int ny = y + kDy[d];
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h
                            || labels[size_t(ny) * size_t(w) + size_t(nx)] <= 1) {
                            next[idx] = 1;
                            break;
                        }
                    }
                }
            }
            labels.swap(next);
        }
    }

    // Optional 1px speckle cleanup: replace isolated pixels surrounded by >= 6 identical neighbors.
    if (options.cleanUpSpeckles && w >= 3 && h >= 3) {
        std::vector<uint16_t> cleaned = labels;
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                const size_t idx = size_t(y) * size_t(w) + size_t(x);
                const uint16_t self = labels[idx];
                uint16_t nbrs[8];
                int same = 0;
                for (int d = 0; d < 8; ++d) {
                    const uint16_t nl = labels[size_t(y + kDy[d]) * size_t(w) + size_t(x + kDx[d])];
                    nbrs[d] = nl;
                    if (nl == self)
                        ++same;
                }
                if (same > 1)
                    continue;
                uint16_t best = self;
                int bestCount = 0;
                for (int a = 0; a < 8; ++a) {
                    int cnt = 1;
                    for (int b = a + 1; b < 8; ++b)
                        if (nbrs[b] == nbrs[a])
                            ++cnt;
                    if (cnt > bestCount) {
                        bestCount = cnt;
                        best = nbrs[a];
                    }
                }
                if (bestCount >= 6)
                    cleaned[idx] = best;
            }
        }
        labels.swap(cleaned);
    }

    // Render final flat image.
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    if (out.isNull())
        return {};
    out.fill(Qt::transparent);

    QVector<QRgb> premulColors;
    premulColors.reserve(paletteColors.size());
    for (const QColor &c : paletteColors)
        premulColors.push_back(qPremultiply(qRgba(c.red(), c.green(), c.blue(), 255)));

    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(out.scanLine(y));
        const uint16_t *lrow = labels.data() + size_t(y) * size_t(w);
        for (int x = 0; x < w; ++x) {
            const uint16_t lbl = lrow[x];
            if (lbl >= 2 && int(lbl - 2) < premulColors.size())
                row[x] = premulColors[int(lbl - 2)];
        }
    }
    return out;
}

struct PendingUpdate {
    Uid layerUid = 0;
    Drawing drawing;
};

// Stage all drawings before opening an undo macro. A failed conversion must
// leave both the existing flats and the editable keys intact on every cel.
static Result prepareFlats(Document &doc, const Options &options,
    QVector<PendingUpdate> &updates, bool converting)
{
    Result res;
    QString why;
    const QVector<TargetDrawing> targets = collectTargets(doc, options.applyTo, &why);
    if (targets.isEmpty()) {
        res.error = why.isEmpty() ? tr("No editable Colorize Mask drawings found.") : why;
        return res;
    }

    const Scene &scene = doc.scene();
    const SelectionMask *selPtr = doc.hasSelection() ? &doc.selection() : nullptr;

    bool sawAnySeeds = false;
    bool blockedByLockAlpha = false;

    for (const TargetDrawing &td : targets) {
        const Layer *layer = doc.layer(td.layerUid);
        if (!layer)
            continue;
        const Drawing *orig = layer->findDrawing(td.drawingName);
        if (!orig)
            continue;
        const auto maskIt = orig->subArt.find(td.maskSubUid);
        if (maskIt == orig->subArt.end()
            || (maskIt->second.strokes.isEmpty() && maskIt->second.bitmap.isNull())) {
            continue;
        }
        const ArtContent &maskArt = maskIt->second;

        // Gather line-art sources and determine working pixel scale and domain.
        const QVector<LineSource> lineSources
            = collectLineSources(scene, *layer, *orig, td.frame, options.refer);
        QRectF lineBounds;
        for (const LineSource &ls : lineSources) {
            const QRectF r = lineSourceBounds(ls, options.includeRoughSubLayers);
            if (!r.isEmpty())
                lineBounds = lineBounds.isEmpty() ? r : lineBounds.united(r);
        }
        const QRectF seedBounds = maskArt.bounds();
        if (seedBounds.isEmpty()) {
            res.error = tr("Drawing %1 has no usable key bounds.").arg(td.drawingName);
            return res;
        }

        // Preserve existing Colour or Line bitmap scale for crisp alignment.
        double scale = 1.0;
        const BitmapCanvas &origColourBm = orig->layer(ArtLayer::Colour).bitmap;
        const BitmapCanvas &origLineBm = orig->layer(ArtLayer::Line).bitmap;
        if (!origColourBm.isNull() && origColourBm.scale > 1e-6)
            scale = origColourBm.scale;
        else if (!origLineBm.isNull() && origLineBm.scale > 1e-6)
            scale = origLineBm.scale;

        if (layer->lockAlpha && origColourBm.isNull()) {
            blockedByLockAlpha = true;
            continue;
        }

        const double padLocal = double(std::clamp(options.gapClose, 0, 24) + 8) * scale;
        QRectF domain = lineBounds.isEmpty() ? seedBounds : lineBounds;
        if (!options.limitToLineBounds || lineBounds.isEmpty())
            domain = domain.united(seedBounds);
        domain = domain.adjusted(-padLocal, -padLocal, padLocal, padLocal);

        const QPointF refOrigin = !origColourBm.isNull()
            ? origColourBm.origin
            : (!origLineBm.isNull() ? origLineBm.origin : domain.topLeft());

        const double minPxX = std::floor((domain.left() - refOrigin.x()) / scale);
        const double minPxY = std::floor((domain.top() - refOrigin.y()) / scale);
        const double maxPxX = std::ceil((domain.right() - refOrigin.x()) / scale);
        const double maxPxY = std::ceil((domain.bottom() - refOrigin.y()) / scale);
        const double wd = maxPxX - minPxX;
        const double hd = maxPxY - minPxY;
        if (!(wd >= 2.0 && hd >= 2.0 && wd <= kMaxSide && hd <= kMaxSide)
            || qint64(wd) * qint64(hd) > kMaxPixels) {
            res.error = tr("Drawing %1 exceeds the Colorize Mask limit of 4096 pixels per side.")
                            .arg(td.drawingName);
            return res;
        }

        const int W = int(wd);
        const int H = int(hd);
        const QPointF origin(refOrigin.x() + minPxX * scale, refOrigin.y() + minPxY * scale);
        const QTransform localToPx = QTransform::fromTranslate(-origin.x(), -origin.y())
            * QTransform::fromScale(1.0 / scale, 1.0 / scale);

        // Rasterize line barriers.
        QImage lineImg(W, H, QImage::Format_ARGB32_Premultiplied);
        if (lineImg.isNull()) {
            res.error = tr("Cannot allocate the Colorize Mask image.");
            return res;
        }
        lineImg.fill(Qt::transparent);
        {
            QPainter p(&lineImg);
            p.setRenderHint(QPainter::Antialiasing, true);
            for (const LineSource &ls : lineSources)
                drawLineSource(p, ls, scene.palettes, options.includeRoughSubLayers, localToPx);
        }

        // Rasterize Colorize Mask seeds.
        QVector<uint16_t> seedLabels;
        QVector<QColor> paletteColors;
        if (!rasterizeKeySeeds(maskArt, scene.palettes, W, H, localToPx, seedLabels, paletteColors)) {
            res.error = tr("No usable keys in drawing %1. Check the line bounds.").arg(td.drawingName);
            return res;
        }
        sawAnySeeds = true;

        const QImage solved = solveFlats(lineImg, seedLabels, paletteColors, options);
        if (solved.isNull()) {
            res.error = tr("Colorize Mask could not solve drawing %1.").arg(td.drawingName);
            return res;
        }

        // Build final BitmapCanvas trimmed tightly to non-transparent pixels.
        BitmapCanvas nextBm;
        const QRect tight = tightOpaqueRect(solved);
        if (!tight.isEmpty()) {
            nextBm.image = solved.copy(tight);
            if (nextBm.image.isNull()) {
                res.error = tr("Cannot allocate the Colorize Mask result.");
                return res;
            }
            nextBm.origin = origin + QPointF(tight.topLeft()) * scale;
            nextBm.scale = scale;
        }

        const QTransform targetWorld = layer->worldTransform(td.frame);

        if (layer->lockAlpha && !origColourBm.isNull()) {
            // Preserve original alpha of ArtLayer::Colour: paint solved colours ONLY
            // onto previously opaque pixels.
            if (nextBm.isNull()) {
                nextBm = origColourBm;
            } else {
                QImage masked = origColourBm.image.copy();
                {
                    QPainter p(&masked);
                    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
                    const QTransform nextPxToOrig
                        = QTransform::fromScale(nextBm.scale, nextBm.scale)
                        * QTransform::fromTranslate(nextBm.origin.x(), nextBm.origin.y())
                        * QTransform::fromTranslate(-origColourBm.origin.x(), -origColourBm.origin.y())
                        * QTransform::fromScale(1.0 / origColourBm.scale, 1.0 / origColourBm.scale);
                    p.setTransform(nextPxToOrig);
                    p.drawImage(0, 0, nextBm.image);
                }
                restoreAlpha(masked, origColourBm.image);
                nextBm.image = std::move(masked);
                nextBm.origin = origColourBm.origin;
                nextBm.scale = origColourBm.scale;
            }
        }

        if (selPtr && !selPtr->isEmpty()) {
            if (nextBm.isNull()) {
                // Transparent result inside selection: clear only pixels inside selection.
                if (!origColourBm.isNull()) {
                    nextBm = origColourBm;
                    nextBm.image.fill(Qt::transparent);
                    clipBitmapToSelection(nextBm, &origColourBm, *selPtr, targetWorld);
                }
            } else {
                clipBitmapToSelection(
                    nextBm, origColourBm.isNull() ? nullptr : &origColourBm, *selPtr, targetWorld);
            }
        }

        if (bitmapsSemanticallyEqual(nextBm, origColourBm))
            continue;

        Drawing updated = *orig;
        updated.layer(ArtLayer::Colour).bitmap = std::move(nextBm);
        updates.push_back({ td.layerUid, std::move(updated) });
        ++res.drawingsUpdated;
        res.regionsColoured += int(paletteColors.size());
    }

    if (converting && blockedByLockAlpha) {
        res.error = tr("Alpha lock prevented conversion. The editable mask was kept.");
        return res;
    }
    if (updates.isEmpty()) {
        if (blockedByLockAlpha)
            res.error = tr("Alpha lock prevented painting flats onto transparent areas.");
        else if (!sawAnySeeds)
            res.error = tr("No colour scribbles were found on the Colorize Mask.");
        else if (converting)
            return res; // Valid, already up to date.
        else if (doc.hasSelection())
            res.error = tr("The Colorize Mask produced no changes inside the current selection.");
        else
            res.error = tr("The Colorize Mask flats are already up to date.");
        return res;
    }

    return res;
}

Result updateColorizeMask(Document &doc, const Options &options)
{
    QVector<PendingUpdate> updates;
    Result res = prepareFlats(doc, options, updates, false);
    if (!res.error.isEmpty() || updates.isEmpty())
        return res;
    doc.beginMacro(tr("Update Colorize Mask"));
    for (const PendingUpdate &u : updates)
        doc.setDrawing(u.layerUid, u.drawing, tr("Update Colorize Mask"));
    doc.endMacro();

    res.applied = true;
    res.message = tr("Updated Colorize Mask flats on %n drawing(s).", nullptr, res.drawingsUpdated);
    return res;
}

Result bakeAndRemoveMask(Document &doc, const Options &options)
{
    Result res;
    Layer *cur = doc.currentLayer();
    if (!cur || !cur->isDrawingLayer() || cur->selectionStore) {
        res.error = tr("Select an editable drawing layer first.");
        return res;
    }
    if (cur->isEffectivelyLocked()) {
        res.error = tr("The layer \"%1\" is locked.").arg(cur->name);
        return res;
    }
    if (!cur->isEffectivelyVisible()) {
        res.error = tr("The layer \"%1\" is hidden.").arg(cur->name);
        return res;
    }
    if (!cur->fileSource.isEmpty()) {
        res.error = tr("The layer \"%1\" is file-linked and cannot be edited.").arg(cur->name);
        return res;
    }
    const Uid maskUid = findMaskSubLayer(*cur);
    if (!maskUid) {
        res.error = tr("This layer has no Colorize Mask to convert.");
        return res;
    }
    if (const SubLayerDef *sub = cur->subLayer(maskUid); sub && sub->locked) {
        res.error = tr("The Colorize Mask sub-layer is locked.");
        return res;
    }

    const Uid layerUid = cur->uid;
    Options bakeOpts = options;
    bakeOpts.applyTo = fillops::ApplyTo::AllDrawings;

    if (doc.hasSelection()) {
        res.error = tr("Clear the selection before converting the entire Colorize Mask.");
        return res;
    }
    QVector<PendingUpdate> updates;
    const Result upd = prepareFlats(doc, bakeOpts, updates, true);
    if (!upd.error.isEmpty())
        return upd;
    doc.beginMacro(tr("Convert Colorize Mask to Colour Art"));
    for (const auto &u : updates)
        doc.setDrawing(u.layerUid, u.drawing, tr("Update Colorize Mask"));
    // Clean up subArt entries for this mask across all drawings of the layer.
    for (const QString &name : cur->drawingNames()) {
        const Drawing *d = cur->findDrawing(name);
        if (!d || d->subArt.find(maskUid) == d->subArt.end())
            continue;
        Drawing clean = *d;
        clean.subArt.erase(maskUid);
        doc.setDrawing(layerUid, clean, tr("Remove Colorize Mask Key Strokes"));
    }
    if (doc.currentSubLayer() == maskUid)
        doc.setCurrentSubLayer(0);
    doc.removeSubLayer(layerUid, maskUid);
    doc.endMacro();

    res.applied = true;
    res.drawingsUpdated = upd.drawingsUpdated;
    res.regionsColoured = upd.regionsColoured;
    res.message = tr("Converted Colorize Mask into Colour Art.");
    return res;
}

} // namespace wp::colorizemask
