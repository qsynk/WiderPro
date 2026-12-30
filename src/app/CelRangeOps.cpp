#include "core/TextSource.h"
#include "app/CelRangeOps.h"

#include "core/EffectCatalog.h"
#include "render/Effects.h"
#include "render/Renderer.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

QStringList drawingsInRange(const Layer &layer, int from, int to)
{
    QStringList out;
    const int n = int(layer.exposure.size());
    const int a = from < 0 ? 0 : from;
    const int b = from < 0 ? n - 1 : std::min(to, n - 1);
    for (int f = a; f <= b; ++f) {
        const QString &name = layer.exposure[f];
        if (!name.isEmpty() && layer.findDrawing(name) && !out.contains(name))
            out << name;
    }
    return out;
}

namespace {

    constexpr double kPi = 3.14159265358979323846;

    // How far (drawing units) an effect can push pixels outside the bitmap.
    double effectReach(const LayerEffect &e)
    {
        if (const EffectInfo *info = effectInfo(e.type); info && info->inRust) {
            const double reach = rustEffectReach(e, 1.0);
            return reach >= 0 ? reach : 150; // Without a limit: some room to fade out
        }
        auto num = [&](const char *k) { return std::abs(e.params.value(QLatin1String(k)).toDouble()); };
        using T = LayerEffect::Type;
        switch (e.type) {
        case T::LiquidShapes:
        case T::Blur:
        case T::Diffusion:
            return num("radius");
        case T::Glow:
        case T::Bloom:
            return num("radius") * 2.5;
        case T::DropShadow:
            return num("radius") * 2.0 + std::max(num("offsetX"), num("offsetY"));
        case T::Outline:
            return num("width");
        case T::MotionBlur:
            return num("distance") * 0.5;
        case T::ChromaticAberration:
            return num("amount");
        default:
            return 0.0;
        }
    }

    // Pixels radial / spin blur can push content outside the bitmap, given the
    // blur centre in bitmap pixels (padding excluded).
    double centreBlurReachPx(const BitmapCanvas &b, const LayerEffect &e, const QPointF &centrePx)
    {
        const bool spin = e.type == LayerEffect::Type::SpinBlur;
        const double extent = spin
            ? std::clamp(e.params.value(QStringLiteral("angle"), 20).toDouble(), 0.0, 180.0) * kPi / 180.0
            : std::clamp(e.params.value(QStringLiteral("amount"), 20).toDouble(), 0.0, 100.0) / 100.0;
        if (extent <= 0)
            return 0;
        const double w = b.image.width(), h = b.image.height();
        double maxR = 0;
        for (const QPointF &c : { QPointF(0, 0), QPointF(w, 0), QPointF(0, h), QPointF(w, h) })
            maxR = std::max(maxR, std::hypot(c.x() - centrePx.x(), c.y() - centrePx.y()));
        if (spin)
            return 2.0 * maxR * std::sin(std::min(extent * 0.5, kPi) * 0.5);
        const double half = extent * 0.5;
        return maxR * half / std::max(1e-3, 1.0 - half);
    }

    // False when nothing was baked (empty bitmap, or the padded image could not
    // be allocated: the bitmap is left as it was).
    bool bakeBitmap(BitmapCanvas &b, const LayerEffect &effect)
    {
        if (b.isNull() || b.scale <= 0)
            return false;
        const double ppu = 1.0 / b.scale; // Pixels per drawing unit
        const double reach = effectReach(effect);
        int pad = reach > 0 ? int(std::clamp(std::ceil(reach * ppu * 1.5) + 2.0, 0.0, 256.0)) : 0;
        if (effect.type == LayerEffect::Type::RadialBlur || effect.type == LayerEffect::Type::SpinBlur) {
            const QPointF centrePx((effect.params.value(QStringLiteral("centerX")).toDouble() - b.origin.x()) * ppu,
                (effect.params.value(QStringLiteral("centerY")).toDouble() - b.origin.y()) * ppu);
            pad = int(std::clamp(std::ceil(centreBlurReachPx(b, effect, centrePx)) + 2.0, 0.0, 1024.0));
        }
        QImage img(b.image.width() + 2 * pad, b.image.height() + 2 * pad,
            QImage::Format_ARGB32_Premultiplied);
        if (img.isNull())
            return false;
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.drawImage(pad, pad, b.image);
        }
        // Drawing units to pixels: the blur centre is given in drawing units.
        const QTransform toPixel(ppu, 0, 0, ppu, -b.origin.x() * ppu + pad, -b.origin.y() * ppu + pad);
        Renderer::applyEffect(img, effect, ppu, 0, &toPixel, true);
        if (img.isNull())
            return false;
        b.image = img;
        b.origin -= QPointF(pad, pad) * b.scale;
        return true;
    }

    // All art contents of a drawing (art layers and sub-layers).
    template <class F> void forEachArt(Drawing &d, F f)
    {
        for (ArtContent &a : d.art)
            f(a);
        for (auto &kv : d.subArt)
            f(kv.second);
    }

    bool lockedOut(const Layer *l)
    {
        return !l || !l->isDrawingLayer() || l->isEffectivelyLocked();
    }

} // namespace

CelRangeResult applyFilterToCels(
    Document &doc, const QVector<Uid> &layers, int from, int to, const LayerEffect &effect)
{
    CelRangeResult res;
    if (!LayerEffect::isImageEffect(effect.type)) {
        res.error = QObject::tr("This effect cannot be baked into cels.");
        return res;
    }
    bool macro = false;
    for (Uid uid : layers) {
        Layer *l = doc.scene().findLayer(uid);
        if (lockedOut(l))
            continue;
        bool any = false;
        for (const QString &name : drawingsInRange(*l, from, to)) {
            Drawing d = *l->findDrawing(name);
            bool changed = false;
            forEachArt(d, [&](ArtContent &a) {
                if (!a.bitmap.isNull() && bakeBitmap(a.bitmap, effect))
                    changed = true;
            });
            if (!changed)
                continue;
            if (!macro)
                doc.beginMacro(QObject::tr("Apply %1 to Cels").arg(LayerEffect::typeName(effect.type)));
            macro = true;
            doc.setDrawing(uid, d, QObject::tr("Apply Filter to Cel"));
            ++res.drawings;
            any = true;
        }
        res.layers += any ? 1 : 0;
    }
    if (macro)
        doc.endMacro();
    return res;
}

QTransform CelTransform::matrix(const QPointF &pivot) const
{
    // QTransform calls prepend: the last call is applied to a point first, so
    // the offset (first call) is applied after scale and rotation.
    QTransform t;
    t.translate(offset.x(), offset.y());
    t.translate(pivot.x(), pivot.y());
    t.rotate(rotation);
    t.scale(scaleX, scaleY);
    t.translate(-pivot.x(), -pivot.y());
    return t;
}

void transformArt(ArtContent &art, const QTransform &t)
{
    const double widthScale = std::sqrt(std::abs(t.determinant()));
    for (VectorStroke &s : art.strokes) {
        for (StrokePoint &pt : s.points)
            pt.pos = t.map(pt.pos);
        s.width = float(s.width * widthScale);
        s.minWidth = float(s.minWidth * widthScale);
    }
    for (FillRegion &f : art.fills)
        typeset::transform(f, t);
    BitmapCanvas &b = art.bitmap;
    if (b.isNull() || b.scale <= 0)
        return;
    // Moving and uniform positive scaling without rotation keep the pixels.
    const bool simple = std::abs(t.m12()) < 1e-12 && std::abs(t.m21()) < 1e-12 && t.m11() > 0
        && std::abs(t.m11() - t.m22()) < 1e-9;
    if (simple) {
        b.origin = t.map(b.origin);
        b.scale *= t.m11();
        return;
    }
    const QRectF target = t.mapRect(b.bounds());
    const double wd = std::ceil(target.width() / b.scale);
    const double hd = std::ceil(target.height() / b.scale);
    // Also rejects NaN and values that do not fit an int.
    if (!(wd >= 1 && hd >= 1 && wd <= 1e6 && hd <= 1e6) || wd * hd > 64.0 * 1024 * 1024)
        return;
    const int w = int(wd), h = int(hd);
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    if (out.isNull())
        return; // Out of memory: keep the original bitmap
    out.fill(Qt::transparent);
    const QTransform srcToLocal = QTransform::fromScale(b.scale, b.scale)
        * QTransform::fromTranslate(b.origin.x(), b.origin.y());
    const QTransform localToDest = QTransform::fromTranslate(-target.x(), -target.y())
        * QTransform::fromScale(1.0 / b.scale, 1.0 / b.scale);
    {
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setTransform(srcToLocal * t * localToDest);
        p.drawImage(0, 0, b.image);
    }
    b.image = out;
    b.origin = target.topLeft();
}

CelRangeResult transformCels(
    Document &doc, const QVector<Uid> &layers, int from, int to, const CelTransform &transform)
{
    CelRangeResult res;
    if (transform.isIdentity() || transform.scaleX == 0.0 || transform.scaleY == 0.0)
        return res;
    bool macro = false;
    for (Uid uid : layers) {
        Layer *l = doc.scene().findLayer(uid);
        if (lockedOut(l))
            continue;
        bool any = false;
        for (const QString &name : drawingsInRange(*l, from, to)) {
            Drawing d = *l->findDrawing(name);
            const QTransform t = transform.matrix(d.pivot);
            forEachArt(d, [&](ArtContent &a) { transformArt(a, t); });
            d.pivot = t.map(d.pivot);
            if (!macro)
                doc.beginMacro(QObject::tr("Transform Cels"));
            macro = true;
            doc.setDrawing(uid, d, QObject::tr("Transform Cel"));
            ++res.drawings;
            any = true;
        }
        res.layers += any ? 1 : 0;
    }
    if (macro)
        doc.endMacro();
    return res;
}

} // namespace wp
