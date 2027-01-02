#include "widgets/colour/ColourWheel.h"

#include "app/Theme.h"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace wp {

namespace {

    constexpr double kPi = std::numbers::pi;
    constexpr double kDegToRad = kPi / 180.0;
    constexpr double kRadToDeg = 180.0 / kPi;

    double wrapHue(double h)
    {
        if (!std::isfinite(h))
            return 0.0;
        double r = std::fmod(h, 360.0);
        if (r < 0.0)
            r += 360.0;
        if (r >= 360.0)
            r = 0.0;
        return r;
    }

    // Screen angle (radians): 0 deg hue is at 12 o'clock (-pi/2), increasing clockwise.
    double hueToScreenRad(double hueDeg)
    {
        return (hueDeg - 90.0) * kDegToRad;
    }

    double screenVecToHue(double dx, double dy)
    {
        const double deg = std::atan2(dy, dx) * kRadToDeg + 90.0;
        return wrapHue(deg);
    }

    void paintWheelHandle(QPainter *p, const QPointF &c, const QColor &fill, double radius = 6.0)
    {
        p->setBrush(fill);
        p->setPen(QPen(Qt::white, 2.0));
        p->drawEllipse(c, radius, radius);
        p->setPen(QPen(QColor(0, 0, 0, 150), 1.0));
        p->setBrush(Qt::NoBrush);
        p->drawEllipse(c, radius + 1.5, radius + 1.5);
    }

    QPointF closestPointOnSegment(const QPointF &a, const QPointF &b, const QPointF &p)
    {
        const QPointF ab = b - a;
        const double lenSq = ab.x() * ab.x() + ab.y() * ab.y();
        if (lenSq <= 1e-12)
            return a;
        const double t = std::clamp(((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / lenSq,
            0.0, 1.0);
        return a + ab * t;
    }

    // Dim an out-of-gamut RGB pixel gently toward mid-grey so the allowed gamut pops.
    QRgb dimOutOfGamut(QRgb rgb)
    {
        const int r = qRed(rgb);
        const int g = qGreen(rgb);
        const int b = qBlue(rgb);
        const int luma = (r * 77 + g * 150 + b * 29) >> 8;
        const int nr = (r + luma * 2 + 40) / 5;
        const int ng = (g + luma * 2 + 40) / 5;
        const int nb = (b + luma * 2 + 40) / 5;
        return qRgba(nr, ng, nb, qAlpha(rgb));
    }

    QPointF polarDisc(double angleDeg, double radius)
    {
        const double rad = hueToScreenRad(angleDeg);
        return QPointF(std::cos(rad) * radius, std::sin(rad) * radius);
    }

} // namespace

ColourWheel::ColourWheel(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setCursor(Qt::CrossCursor);
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() { update(); });
}

QColor ColourWheel::colorFromModel(Model model, double h, double s, double vl, double alpha)
{
    const float hf = float(wrapHue(h) / 360.0);
    const float sf = float(std::clamp(s, 0.0, 1.0));
    const float vlf = float(std::clamp(vl, 0.0, 1.0));
    const float af = float(std::clamp(alpha, 0.0, 1.0));
    if (model == Model::HLS)
        return QColor::fromHslF(hf, sf, vlf, af);
    return QColor::fromHsvF(hf, sf, vlf, af);
}

void ColourWheel::colorToModel(
    const QColor &c, Model model, double *h, double *s, double *vl, double fallbackHue)
{
    float fh = -1.0f, fs = 0.0f, fvl = 0.0f;
    if (model == Model::HLS)
        c.getHslF(&fh, &fs, &fvl);
    else
        c.getHsvF(&fh, &fs, &fvl);
    if (h)
        *h = fh >= 0.0f ? wrapHue(double(fh) * 360.0) : wrapHue(fallbackHue);
    if (s)
        *s = std::clamp(double(fs), 0.0, 1.0);
    if (vl)
        *vl = std::clamp(double(fvl), 0.0, 1.0);
}

QVector<QColor> ColourWheel::harmonyColors(const QColor &base, Harmony mode, Model model)
{
    if (!base.isValid())
        return {};
    double h = 0.0, s = 0.0, vl = 0.0;
    colorToModel(base, model, &h, &s, &vl, 0.0);
    const double a = base.alphaF();

    QVector<QColor> out;
    auto pushHue = [&](double offsetDeg) {
        out.push_back(colorFromModel(model, wrapHue(h + offsetDeg), s, vl, a));
    };

    switch (mode) {
    case Harmony::None:
        out.push_back(base);
        break;
    case Harmony::Complementary:
        pushHue(0.0);
        pushHue(180.0);
        break;
    case Harmony::Analogous:
        pushHue(-30.0);
        pushHue(0.0);
        pushHue(30.0);
        break;
    case Harmony::Triadic:
        pushHue(0.0);
        pushHue(120.0);
        pushHue(240.0);
        break;
    case Harmony::SplitComplementary:
        pushHue(0.0);
        pushHue(150.0);
        pushHue(210.0);
        break;
    case Harmony::Tetradic:
        pushHue(0.0);
        pushHue(90.0);
        pushHue(180.0);
        pushHue(270.0);
        break;
    case Harmony::Monochromatic: {
        const double dark = std::clamp(vl * 0.55, 0.08, 0.92);
        const double light = std::clamp(vl + (1.0 - vl) * 0.55, 0.08, 0.96);
        out.push_back(colorFromModel(model, h, std::min(1.0, s * 1.1), dark, a));
        out.push_back(colorFromModel(model, h, s, vl, a));
        out.push_back(colorFromModel(model, h, s * 0.65, light, a));
        break;
    }
    }
    return out;
}

QString ColourWheel::harmonyName(Harmony mode)
{
    switch (mode) {
    case Harmony::None:
        return QCoreApplication::translate("wp::ColourWheel", "None");
    case Harmony::Complementary:
        return QCoreApplication::translate("wp::ColourWheel", "Complementary");
    case Harmony::Analogous:
        return QCoreApplication::translate("wp::ColourWheel", "Analogous");
    case Harmony::Triadic:
        return QCoreApplication::translate("wp::ColourWheel", "Triadic");
    case Harmony::SplitComplementary:
        return QCoreApplication::translate("wp::ColourWheel", "Split-Complementary");
    case Harmony::Tetradic:
        return QCoreApplication::translate("wp::ColourWheel", "Tetradic (Square)");
    case Harmony::Monochromatic:
        return QCoreApplication::translate("wp::ColourWheel", "Monochromatic");
    }
    return {};
}

QString ColourWheel::gamutMaskName(GamutMask mask)
{
    switch (mask) {
    case GamutMask::None:
        return QCoreApplication::translate("wp::ColourWheel", "None (Full Gamut)");
    case GamutMask::AtmosphericTriad:
        return QCoreApplication::translate("wp::ColourWheel", "Atmospheric Triad");
    case GamutMask::Complementary:
        return QCoreApplication::translate("wp::ColourWheel", "Complementary");
    case GamutMask::MoodAccent:
        return QCoreApplication::translate("wp::ColourWheel", "Mood & Accent");
    case GamutMask::DominantHue:
        return QCoreApplication::translate("wp::ColourWheel", "Dominant Hue");
    case GamutMask::Triad:
        return QCoreApplication::translate("wp::ColourWheel", "Triad");
    }
    return {};
}

QPolygonF ColourWheel::gamutPolygon(GamutMask mask, double rotationDegrees)
{
    QPolygonF poly;
    const double r = wrapHue(rotationDegrees);
    switch (mask) {
    case GamutMask::None:
        return poly;
    case GamutMask::AtmosphericTriad:
        poly << polarDisc(r + 0.0, 0.95) << polarDisc(r + 135.0, 0.55)
             << polarDisc(r + 225.0, 0.55);
        break;
    case GamutMask::Complementary:
        poly << polarDisc(r + 0.0, 0.95) << polarDisc(r + 90.0, 0.22)
             << polarDisc(r + 180.0, 0.95) << polarDisc(r + 270.0, 0.22);
        break;
    case GamutMask::MoodAccent:
        poly << polarDisc(r - 40.0, 0.92) << polarDisc(r + 0.0, 0.98)
             << polarDisc(r + 40.0, 0.92) << polarDisc(r + 100.0, 0.25)
             << polarDisc(r + 180.0, 0.85) << polarDisc(r + 260.0, 0.25);
        break;
    case GamutMask::DominantHue:
        poly << polarDisc(r - 32.0, 0.96) << polarDisc(r + 0.0, 0.98)
             << polarDisc(r + 32.0, 0.96) << polarDisc(r + 180.0, 0.16);
        break;
    case GamutMask::Triad:
        poly << polarDisc(r + 0.0, 0.96) << polarDisc(r + 120.0, 0.96)
             << polarDisc(r + 240.0, 0.96);
        break;
    }
    return poly;
}

QPointF ColourWheel::hueSatToDisc(double hueDeg, double sat)
{
    return polarDisc(hueDeg, std::clamp(sat, 0.0, 1.0));
}

void ColourWheel::discToHueSat(const QPointF &pt, double *hueDeg, double *sat)
{
    const double r = std::hypot(pt.x(), pt.y());
    if (sat)
        *sat = std::clamp(r, 0.0, 1.0);
    if (hueDeg && r > 1e-6)
        *hueDeg = screenVecToHue(pt.x(), pt.y());
}

QPointF ColourWheel::nearestPointInPolygon(const QPolygonF &poly, const QPointF &pt)
{
    if (poly.size() < 3 || poly.containsPoint(pt, Qt::OddEvenFill))
        return pt;
    double bestDistSq = std::numeric_limits<double>::max();
    QPointF best = pt;
    const int n = int(poly.size());
    for (int i = 0; i < n; ++i) {
        const QPointF candidate = closestPointOnSegment(poly[i], poly[(i + 1) % n], pt);
        const QPointF d = candidate - pt;
        const double distSq = d.x() * d.x() + d.y() * d.y();
        if (distSq < bestDistSq) {
            bestDistSq = distSq;
            best = candidate;
        }
    }
    return best;
}

bool ColourWheel::isInGamut(const QColor &c) const
{
    if (m_gamut == GamutMask::None || !c.isValid())
        return true;
    double h = 0.0, s = 0.0, vl = 0.0;
    colorToModel(c, m_model, &h, &s, &vl, m_h);
    const QPolygonF poly = gamutPolygon(m_gamut, m_gamutRotation);
    const QPointF pt = hueSatToDisc(h, s);
    if (poly.containsPoint(pt, Qt::OddEvenFill))
        return true;
    // Allow boundary points within floating-point tolerance.
    const QPointF snapped = nearestPointInPolygon(poly, pt);
    return std::hypot(snapped.x() - pt.x(), snapped.y() - pt.y()) <= 1e-4;
}

QColor ColourWheel::clampToGamut(const QColor &c) const
{
    if (m_gamut == GamutMask::None || !c.isValid())
        return c;
    double h = 0.0, s = 0.0, vl = 0.0;
    colorToModel(c, m_model, &h, &s, &vl, m_h);
    const QPolygonF poly = gamutPolygon(m_gamut, m_gamutRotation);
    const QPointF pt = hueSatToDisc(h, s);
    if (poly.containsPoint(pt, Qt::OddEvenFill))
        return c;
    const QPointF clamped = nearestPointInPolygon(poly, pt);
    double nh = h, ns = s;
    discToHueSat(clamped, &nh, &ns);
    return colorFromModel(m_model, nh, ns, vl, c.alphaF());
}

void ColourWheel::setColor(const QColor &color)
{
    if (!color.isValid())
        return;
    m_alpha = color.alphaF();
    colorToModel(color, m_model, &m_h, &m_s, &m_vl, m_h);
    update();
}

QColor ColourWheel::color() const
{
    return colorFromModel(m_model, m_h, m_s, m_vl, m_alpha);
}

void ColourWheel::setComponents(double h, double s, double vl)
{
    m_h = wrapHue(h);
    m_s = std::clamp(s, 0.0, 1.0);
    m_vl = std::clamp(vl, 0.0, 1.0);
    update();
}

void ColourWheel::setModel(Model model)
{
    if (m_model == model)
        return;
    const QColor cur = color();
    m_model = model;
    colorToModel(cur, m_model, &m_h, &m_s, &m_vl, m_h);
    m_innerCacheHue = -1;
    update();
}

void ColourWheel::setInnerShape(InnerShape shape)
{
    if (m_shape == shape)
        return;
    m_shape = shape;
    m_innerCacheHue = -1;
    update();
}

void ColourWheel::setHarmony(Harmony harmony)
{
    if (m_harmony == harmony)
        return;
    m_harmony = harmony;
    update();
}

void ColourWheel::setGamutMask(GamutMask mask)
{
    if (m_gamut == mask)
        return;
    m_gamut = mask;
    m_ringCacheSize = {};
    m_innerCacheHue = -1;
    update();
}

void ColourWheel::setGamutRotation(double degrees)
{
    const double wrapped = wrapHue(degrees);
    if (std::abs(m_gamutRotation - wrapped) < 1e-4)
        return;
    m_gamutRotation = wrapped;
    m_ringCacheSize = {};
    m_innerCacheHue = -1;
    update();
}

void ColourWheel::setConstrainToGamut(bool on)
{
    if (m_constrainGamut == on)
        return;
    m_constrainGamut = on;
    update();
}

QVector<QColor> ColourWheel::currentHarmonyColors() const
{
    return harmonyColors(color(), m_harmony, m_model);
}

ColourWheel::Geometry ColourWheel::geometry() const
{
    Geometry g;
    const int side = std::max(40, std::min(width(), height()) - 12);
    g.center = QPointF(width() * 0.5, height() * 0.5);
    g.outerR = side * 0.5;
    const double ringThickness = std::clamp(g.outerR * 0.20, 14.0, 26.0);
    g.innerR = std::max(12.0, g.outerR - ringThickness);

    const double padR = std::max(8.0, g.innerR - 5.0);
    const int sqSide = std::max(12, int(std::floor(padR * std::sqrt(2.0))));
    const int sx = int(std::round(g.center.x() - sqSide * 0.5));
    const int sy = int(std::round(g.center.y() - sqSide * 0.5));
    g.squareRect = QRect(sx, sy, sqSide, sqSide);

    const double a0 = hueToScreenRad(m_h);
    const double a1 = a0 + 2.0 * kPi / 3.0; // White
    const double a2 = a0 - 2.0 * kPi / 3.0; // Black
    g.triHue = g.center + QPointF(std::cos(a0) * padR, std::sin(a0) * padR);
    g.triWhite = g.center + QPointF(std::cos(a1) * padR, std::sin(a1) * padR);
    g.triBlack = g.center + QPointF(std::cos(a2) * padR, std::sin(a2) * padR);
    return g;
}

void ColourWheel::rebuildRingCache(const Geometry &g)
{
    if (m_ringCacheSize == size() && m_ringCacheGamut == m_gamut
        && std::abs(m_ringCacheGamutRot - m_gamutRotation) < 1e-3 && !m_ringCache.isNull())
        return;

    m_ringCacheSize = size();
    m_ringCacheGamut = m_gamut;
    m_ringCacheGamutRot = m_gamutRotation;
    for (const Ring &ring : std::as_const(m_rings))
        if (ring.size == size() && ring.gamut == m_gamut && std::abs(ring.rotation - m_gamutRotation) < 1e-3) {
            m_ringCache = ring.picture;
            return;
        }

    QImage img(size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    const QPolygonF gamutPoly = gamutPolygon(m_gamut, m_gamutRotation);
    const bool hasGamut = (m_gamut != GamutMask::None && gamutPoly.size() >= 3);

    for (int y = 0; y < img.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const double dy = (y + 0.5) - g.center.y();
        for (int x = 0; x < img.width(); ++x) {
            const double dx = (x + 0.5) - g.center.x();
            const double dist = std::hypot(dx, dy);
            if (dist < g.innerR - 1.0 || dist > g.outerR + 1.0)
                continue;
            const double alphaOuter = std::clamp(g.outerR + 0.5 - dist, 0.0, 1.0);
            const double alphaInner = std::clamp(dist - (g.innerR - 0.5), 0.0, 1.0);
            const double cov = std::min(alphaOuter, alphaInner);
            if (cov <= 0.0)
                continue;

            const double hue = screenVecToHue(dx, dy);
            QColor col = QColor::fromHsvF(float(hue / 360.0), 1.0f, 1.0f);
            QRgb rgb = col.rgb();
            if (hasGamut) {
                // Check if this hue has significant saturation allowed inside the gamut mask.
                bool allowed = false;
                for (double testSat : { 0.35, 0.65, 0.90 }) {
                    if (gamutPoly.containsPoint(hueSatToDisc(hue, testSat), Qt::OddEvenFill)) {
                        allowed = true;
                        break;
                    }
                }
                if (!allowed)
                    rgb = dimOutOfGamut(rgb);
            }
            const int a = int(std::lround(cov * 255.0));
            line[x] = qPremultiply(qRgba(qRed(rgb), qGreen(rgb), qBlue(rgb), a));
        }
    }
    m_ringCache = std::move(img);
    m_rings.prepend({ size(), m_gamut, m_gamutRotation, m_ringCache });
    if (m_rings.size() > 4)
        m_rings.removeLast();
}

void ColourWheel::rebuildInnerCache(const Geometry &g)
{
    const int hueKey = int(std::lround(m_h * 2.0));
    const QSize cacheSz = (m_shape == InnerShape::Square) ? g.squareRect.size() : size();
    if (m_innerCacheHue == hueKey && m_innerCacheModel == m_model && m_innerCacheShape == m_shape
        && m_innerCacheSize == cacheSz && m_innerCacheGamut == m_gamut
        && std::abs(m_innerCacheGamutRot - m_gamutRotation) < 1e-3 && !m_innerCache.isNull())
        return;

    m_innerCacheHue = hueKey;
    m_innerCacheModel = m_model;
    m_innerCacheShape = m_shape;
    m_innerCacheSize = cacheSz;
    m_innerCacheGamut = m_gamut;
    m_innerCacheGamutRot = m_gamutRotation;

    const QPolygonF gamutPoly = gamutPolygon(m_gamut, m_gamutRotation);
    const bool hasGamut = (m_gamut != GamutMask::None && gamutPoly.size() >= 3);

    if (m_shape == InnerShape::Square) {
        QImage img(g.squareRect.size(), QImage::Format_ARGB32_Premultiplied);
        const int w = std::max(1, img.width() - 1);
        const int h = std::max(1, img.height() - 1);
        for (int y = 0; y < img.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
            const double vl = 1.0 - double(y) / h;
            for (int x = 0; x < img.width(); ++x) {
                const double s = double(x) / w;
                QRgb rgb = colorFromModel(m_model, m_h, s, vl).rgb();
                if (hasGamut && !gamutPoly.containsPoint(hueSatToDisc(m_h, s), Qt::OddEvenFill))
                    rgb = dimOutOfGamut(rgb);
                line[x] = qPremultiply(rgb);
            }
        }
        m_innerCache = std::move(img);
        return;
    }

    // Equilateral triangle rasterized via exact barycentric coordinates.
    QImage img(size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    const QPointF p0 = g.triHue;
    const QPointF p1 = g.triWhite;
    const QPointF p2 = g.triBlack;
    const double det = (p1.y() - p2.y()) * (p0.x() - p2.x())
        + (p2.x() - p1.x()) * (p0.y() - p2.y());
    if (std::abs(det) < 1e-6) {
        m_innerCache = std::move(img);
        return;
    }

    const int minX = std::max(0, int(std::floor(std::min({ p0.x(), p1.x(), p2.x() }))) - 1);
    const int maxX
        = std::min(img.width() - 1, int(std::ceil(std::max({ p0.x(), p1.x(), p2.x() }))) + 1);
    const int minY = std::max(0, int(std::floor(std::min({ p0.y(), p1.y(), p2.y() }))) - 1);
    const int maxY
        = std::min(img.height() - 1, int(std::ceil(std::max({ p0.y(), p1.y(), p2.y() }))) + 1);

    for (int y = minY; y <= maxY; ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const double py = y + 0.5;
        for (int x = minX; x <= maxX; ++x) {
            const double px = x + 0.5;
            const double w0
                = ((p1.y() - p2.y()) * (px - p2.x()) + (p2.x() - p1.x()) * (py - p2.y())) / det;
            const double w1
                = ((p2.y() - p0.y()) * (px - p2.x()) + (p0.x() - p2.x()) * (py - p2.y())) / det;
            const double w2 = 1.0 - w0 - w1;
            const double minW = std::min({ w0, w1, w2 });
            if (minW < -0.015)
                continue;
            const double cov = std::clamp((minW + 0.015) / 0.025, 0.0, 1.0);
            const double c0 = std::clamp(w0, 0.0, 1.0);
            const double c1 = std::clamp(w1, 0.0, 1.0);
            const double c2 = std::clamp(w2, 0.0, 1.0);
            const double sum = c0 + c1 + c2;
            const double wHue = sum > 1e-9 ? c0 / sum : 0.0;
            const double wWhite = sum > 1e-9 ? c1 / sum : 0.0;
            const double wBlack = sum > 1e-9 ? c2 / sum : 1.0;

            double s = 0.0;
            double vl = 0.0;
            if (m_model == Model::HSV) {
                vl = 1.0 - wBlack;
                s = vl > 1e-6 ? std::clamp(wHue / vl, 0.0, 1.0) : 0.0;
            } else {
                vl = std::clamp(wWhite + 0.5 * wHue, 0.0, 1.0);
                const double denom = 1.0 - std::abs(2.0 * vl - 1.0);
                s = denom > 1e-6 ? std::clamp(wHue / denom, 0.0, 1.0) : 0.0;
            }

            QRgb rgb = colorFromModel(m_model, m_h, s, vl).rgb();
            if (hasGamut && !gamutPoly.containsPoint(hueSatToDisc(m_h, s), Qt::OddEvenFill))
                rgb = dimOutOfGamut(rgb);
            const int a = int(std::lround(cov * 255.0));
            line[x] = qPremultiply(qRgba(qRed(rgb), qGreen(rgb), qBlue(rgb), a));
        }
    }
    m_innerCache = std::move(img);
}

QPointF ColourWheel::innerHandlePos(const Geometry &g) const
{
    if (m_shape == InnerShape::Square) {
        return QPointF(g.squareRect.left() + m_s * std::max(1, g.squareRect.width() - 1),
            g.squareRect.top() + (1.0 - m_vl) * std::max(1, g.squareRect.height() - 1));
    }
    double wHue = 0.0, wWhite = 0.0, wBlack = 0.0;
    if (m_model == Model::HSV) {
        wHue = m_s * m_vl;
        wWhite = (1.0 - m_s) * m_vl;
        wBlack = 1.0 - m_vl;
    } else {
        const double chroma = (1.0 - std::abs(2.0 * m_vl - 1.0)) * m_s;
        wHue = chroma;
        wWhite = std::clamp(m_vl - 0.5 * chroma, 0.0, 1.0);
        wBlack = std::clamp(1.0 - wHue - wWhite, 0.0, 1.0);
    }
    return g.triHue * wHue + g.triWhite * wWhite + g.triBlack * wBlack;
}

void ColourWheel::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const Geometry g = geometry();
    rebuildRingCache(g);
    rebuildInnerCache(g);

    // 1. Hue ring
    p.drawImage(0, 0, m_ringCache);
    p.setPen(QPen(Theme::colors().border, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(g.center, g.outerR, g.outerR);
    p.drawEllipse(g.center, g.innerR, g.innerR);

    // 2. Inner square or triangle
    if (m_shape == InnerShape::Square) {
        p.drawImage(g.squareRect.topLeft(), m_innerCache);
        p.setPen(QPen(Theme::colors().border, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(g.squareRect).adjusted(0.5, 0.5, -0.5, -0.5));
    } else {
        p.drawImage(0, 0, m_innerCache);
        QPolygonF tri;
        tri << g.triHue << g.triWhite << g.triBlack;
        p.setPen(QPen(Theme::colors().border, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(tri);
    }

    // 3. Gamut mask polygon overlay (projected into wheel radius for visual guidance).
    if (m_gamut != GamutMask::None) {
        const QPolygonF discPoly = gamutPolygon(m_gamut, m_gamutRotation);
        QPolygonF viewPoly;
        const double rScale = g.innerR;
        for (const QPointF &pt : discPoly)
            viewPoly << (g.center + pt * rScale);
        p.save();
        p.setPen(QPen(QColor(255, 255, 255, 210), 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(viewPoly);
        p.restore();
    }

    // 4. Harmony guides on the ring.
    const double midR = 0.5 * (g.innerR + g.outerR);
    if (m_harmony != Harmony::None && m_harmony != Harmony::Monochromatic) {
        const QVector<QColor> harms = currentHarmonyColors();
        const QPointF mainPt = g.center
            + QPointF(std::cos(hueToScreenRad(m_h)) * midR, std::sin(hueToScreenRad(m_h)) * midR);
        p.save();
        p.setPen(QPen(QColor(255, 255, 255, 160), 1.25));
        for (const QColor &hc : harms) {
            double hh = 0.0, hs = 0.0, hvl = 0.0;
            colorToModel(hc, m_model, &hh, &hs, &hvl, m_h);
            const double rad = hueToScreenRad(hh);
            const QPointF hpt = g.center + QPointF(std::cos(rad) * midR, std::sin(rad) * midR);
            if (std::hypot(hpt.x() - mainPt.x(), hpt.y() - mainPt.y()) > 4.0) {
                p.drawLine(g.center, hpt);
                paintWheelHandle(&p, hpt, QColor::fromHsvF(float(hh / 360.0), 1.0f, 1.0f), 4.5);
            }
        }
        p.restore();
    }

    // 5. Primary ring and inner handles.
    const double rad = hueToScreenRad(m_h);
    const QPointF ringPt = g.center + QPointF(std::cos(rad) * midR, std::sin(rad) * midR);
    paintWheelHandle(&p, ringPt, QColor::fromHsvF(float(m_h / 360.0), 1.0f, 1.0f), 6.0);
    paintWheelHandle(&p, innerHandlePos(g), color(), 6.0);
}

void ColourWheel::applyGamutConstraint()
{
    if (!m_constrainGamut || m_gamut == GamutMask::None)
        return;
    const QColor clamped = clampToGamut(color());
    colorToModel(clamped, m_model, &m_h, &m_s, &m_vl, m_h);
}

void ColourWheel::pickInnerSquare(const Geometry &g, const QPointF &pos)
{
    const QRect &sq = g.squareRect;
    m_s = std::clamp((pos.x() - sq.left()) / std::max(1, sq.width() - 1), 0.0, 1.0);
    m_vl = 1.0 - std::clamp((pos.y() - sq.top()) / std::max(1, sq.height() - 1), 0.0, 1.0);
}

void ColourWheel::pickInnerTriangle(const Geometry &g, const QPointF &pos)
{
    QPolygonF tri;
    tri << g.triHue << g.triWhite << g.triBlack;
    const QPointF pt = nearestPointInPolygon(tri, pos);

    const QPointF p0 = g.triHue;
    const QPointF p1 = g.triWhite;
    const QPointF p2 = g.triBlack;
    const double det = (p1.y() - p2.y()) * (p0.x() - p2.x())
        + (p2.x() - p1.x()) * (p0.y() - p2.y());
    if (std::abs(det) < 1e-6)
        return;
    double w0 = ((p1.y() - p2.y()) * (pt.x() - p2.x()) + (p2.x() - p1.x()) * (pt.y() - p2.y()))
        / det;
    double w1 = ((p2.y() - p0.y()) * (pt.x() - p2.x()) + (p0.x() - p2.x()) * (pt.y() - p2.y()))
        / det;
    double w2 = 1.0 - w0 - w1;
    w0 = std::clamp(w0, 0.0, 1.0);
    w1 = std::clamp(w1, 0.0, 1.0);
    w2 = std::clamp(w2, 0.0, 1.0);
    const double sum = w0 + w1 + w2;
    if (sum <= 1e-9)
        return;
    w0 /= sum;
    w1 /= sum;
    w2 /= sum;

    if (m_model == Model::HSV) {
        m_vl = 1.0 - w2;
        m_s = m_vl > 1e-6 ? std::clamp(w0 / m_vl, 0.0, 1.0) : 0.0;
    } else {
        m_vl = std::clamp(w1 + 0.5 * w0, 0.0, 1.0);
        const double denom = 1.0 - std::abs(2.0 * m_vl - 1.0);
        m_s = denom > 1e-6 ? std::clamp(w0 / denom, 0.0, 1.0) : 0.0;
    }
}

void ColourWheel::pickAt(const QPointF &pos)
{
    const Geometry g = geometry();
    if (m_drag == Drag::Ring) {
        const QPointF d = pos - g.center;
        if (std::hypot(d.x(), d.y()) > 1e-3)
            m_h = screenVecToHue(d.x(), d.y());
    } else if (m_drag == Drag::Inner) {
        if (m_shape == InnerShape::Square)
            pickInnerSquare(g, pos);
        else
            pickInnerTriangle(g, pos);
    } else {
        return;
    }
    applyGamutConstraint();
    update();
    emit colorChanged(color());
}

void ColourWheel::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const Geometry g = geometry();
    const QPointF pos = event->position();
    const double dist = std::hypot(pos.x() - g.center.x(), pos.y() - g.center.y());
    if (dist >= g.innerR - 2.0)
        m_drag = Drag::Ring;
    else
        m_drag = Drag::Inner;
    pickAt(pos);
}

void ColourWheel::mouseMoveEvent(QMouseEvent *event)
{
    if (m_drag != Drag::None)
        pickAt(event->position());
}

void ColourWheel::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || m_drag == Drag::None)
        return;
    m_drag = Drag::None;
    emit released();
}

void ColourWheel::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_ringCacheSize = {};
    m_innerCacheHue = -1;
}

} // namespace wp
