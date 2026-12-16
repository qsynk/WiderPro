#include "render/VersionCompare.h"

#include "render/Renderer.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace wp {

QImage renderTake(const CompareTake &take, const QSize &size)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    if (!take.scene || size.isEmpty())
        return img;
    const Scene &scene = *take.scene;
    const QRectF cam = scene.cameraRect();
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double sx = size.width() / cam.width();
    const double sy = size.height() / cam.height();
    const double s = std::min(sx, sy);
    p.translate((size.width() - cam.width() * s) / 2.0, (size.height() - cam.height() * s) / 2.0);
    p.scale(s, s);
    p.translate(-cam.topLeft());
    if (take.layer == 0) {
        p.fillRect(cam, scene.backgroundColor);
        Renderer::Options o;
        o.drawBackground = false;
        o.output = true;
        Renderer::drawStage(p, scene, take.frame, o);
    } else if (const Layer *l = scene.findLayer(take.layer)) {
        if (const Drawing *d = l->findDrawing(take.drawing)) {
            p.setTransform(l->worldTransform(take.frame) * p.transform());
            Renderer::drawCel(p, *l, *d, scene.palettes, DrawingStyle {}, true, true);
        }
    }
    return img;
}

namespace {
    // Ink amount 0..1 of a pixel drawn over white.
    double ink(QRgb px)
    {
        const double lum = (0.299 * qRed(px) + 0.587 * qGreen(px) + 0.114 * qBlue(px)) / 255.0;
        return std::clamp(1.0 - lum, 0.0, 1.0);
    }

    int lerp(int from, int to, double t) { return int(std::lround(from + (to - from) * t)); }
} // namespace

QImage compareImages(const QImage &ain, const QImage &bin, const CompareOptions &o)
{
    const QImage a = ain.convertToFormat(QImage::Format_ARGB32);
    QImage b = bin.convertToFormat(QImage::Format_ARGB32);
    if (o.mode == CompareOptions::Mode::SideBySide) {
        const int gap = 4;
        QImage out(a.width() + gap + b.width(), std::max(a.height(), b.height()),
            QImage::Format_ARGB32_Premultiplied);
        out.fill(QColor(90, 90, 90));
        QPainter p(&out);
        p.drawImage(0, 0, a);
        p.drawImage(a.width() + gap, 0, b);
        return out;
    }
    if (b.size() != a.size())
        b = b.scaled(a.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage out(a.size(), QImage::Format_ARGB32);
    const double op = std::clamp(o.opacity, 0.0, 1.0);
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *pa = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        QRgb *po = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (o.mode == CompareOptions::Mode::Difference) {
                po[x] = qRgb(255 - std::abs(qRed(pa[x]) - qRed(pb[x])),
                    255 - std::abs(qGreen(pa[x]) - qGreen(pb[x])),
                    255 - std::abs(qBlue(pa[x]) - qBlue(pb[x])));
                continue;
            }
            const double ca = ink(pa[x]) * (1.0 - op);
            const double cb = ink(pb[x]) * op;
            int r = 255, g = 255, bl = 255;
            r = lerp(r, o.tintA.red(), ca);
            g = lerp(g, o.tintA.green(), ca);
            bl = lerp(bl, o.tintA.blue(), ca);
            r = lerp(r, o.tintB.red(), cb);
            g = lerp(g, o.tintB.green(), cb);
            bl = lerp(bl, o.tintB.blue(), cb);
            po[x] = qRgb(r, g, bl);
        }
    }
    return out;
}

DifferenceStats imageDifference(const QImage &ain, const QImage &bin, int threshold)
{
    DifferenceStats s;
    s.total = ain.width() * ain.height();
    if (ain.size() != bin.size()) {
        s.differing = s.total;
        return s;
    }
    const QImage a = ain.convertToFormat(QImage::Format_ARGB32);
    const QImage b = bin.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *pa = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x)
            if (std::abs(qRed(pa[x]) - qRed(pb[x])) > threshold
                || std::abs(qGreen(pa[x]) - qGreen(pb[x])) > threshold
                || std::abs(qBlue(pa[x]) - qBlue(pb[x])) > threshold)
                ++s.differing;
    }
    return s;
}

} // namespace wp
