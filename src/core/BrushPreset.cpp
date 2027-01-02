#include "core/BrushPreset.h"

#include <QBuffer>
#include <QColor>
#include <QImageReader>
#include <QCoreApplication>
#include <QUuid>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace wp {

// ---------------------------------------------------------------------------
// ResponseCurve

ResponseCurve::ResponseCurve()
    : m_points { QPointF(0, 0), QPointF(1, 1) }
{
    computeTangents();
}

ResponseCurve::ResponseCurve(QVector<QPointF> points)
{
    // NaN / infinite coordinates would break the strict weak ordering of the
    // sort below (undefined behaviour): drop such points.
    points.erase(std::remove_if(points.begin(), points.end(),
                     [](const QPointF &p) { return !std::isfinite(p.x()) || !std::isfinite(p.y()); }),
        points.end());
    for (QPointF &p : points)
        p = QPointF(std::clamp(p.x(), 0.0, 1.0), std::clamp(p.y(), 0.0, 1.0));
    std::stable_sort(points.begin(), points.end(),
        [](const QPointF &a, const QPointF &b) { return a.x() < b.x(); });
    for (const QPointF &p : points) {
        if (!m_points.isEmpty() && qFuzzyCompare(1.0 + m_points.last().x(), 1.0 + p.x()))
            m_points.last() = p; // Same x: keep the last
        else
            m_points.push_back(p);
    }
    if (m_points.size() < 2)
        m_points = { QPointF(0, 0), QPointF(1, 1) };
    computeTangents();
}

ResponseCurve ResponseCurve::power(double exponent, int samples)
{
    samples = std::max(2, samples);
    exponent = std::max(0.05, exponent);
    QVector<QPointF> pts;
    for (int i = 0; i < samples; ++i) {
        const double x = double(i) / (samples - 1);
        pts.push_back(QPointF(x, std::pow(x, exponent)));
    }
    return ResponseCurve(pts);
}

void ResponseCurve::computeTangents()
{
    // Fritsch-Carlson: monotone piecewise cubic Hermite, so the curve never
    // overshoots its control points (no pressure above 1 or below 0).
    const int n = int(m_points.size());
    m_tangents = QVector<double>(n, 0.0); // QList::assign needs Qt 6.6
    if (n < 2)
        return;
    QVector<double> slope(n - 1);
    for (int i = 0; i < n - 1; ++i) {
        const double dx = m_points[i + 1].x() - m_points[i].x();
        slope[i] = dx > 0 ? (m_points[i + 1].y() - m_points[i].y()) / dx : 0.0;
    }
    m_tangents[0] = slope[0];
    m_tangents[n - 1] = slope[n - 2];
    for (int i = 1; i < n - 1; ++i)
        m_tangents[i] = (slope[i - 1] * slope[i] <= 0) ? 0.0 : (slope[i - 1] + slope[i]) / 2.0;
    for (int i = 0; i < n - 1; ++i) {
        if (slope[i] == 0.0) {
            m_tangents[i] = m_tangents[i + 1] = 0.0;
            continue;
        }
        const double a = m_tangents[i] / slope[i];
        const double b = m_tangents[i + 1] / slope[i];
        const double h = a * a + b * b;
        if (h > 9.0) {
            const double t = 3.0 / std::sqrt(h);
            m_tangents[i] = t * a * slope[i];
            m_tangents[i + 1] = t * b * slope[i];
        }
    }
}

double ResponseCurve::map(double x) const
{
    if (!std::isfinite(x))
        x = 0.0;
    x = std::clamp(x, 0.0, 1.0);
    const int n = int(m_points.size());
    if (x <= m_points.first().x())
        return m_points.first().y();
    if (x >= m_points.last().x())
        return m_points.last().y();
    int i = 0;
    while (i < n - 2 && x > m_points[i + 1].x())
        ++i;
    const QPointF &p0 = m_points[i];
    const QPointF &p1 = m_points[i + 1];
    const double h = p1.x() - p0.x();
    if (h <= 0)
        return p1.y();
    const double t = (x - p0.x()) / h;
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double y = (2 * t3 - 3 * t2 + 1) * p0.y() + (t3 - 2 * t2 + t) * h * m_tangents[i]
        + (-2 * t3 + 3 * t2) * p1.y() + (t3 - t2) * h * m_tangents[i + 1];
    return std::clamp(y, 0.0, 1.0);
}

bool ResponseCurve::isLinear() const
{
    for (const QPointF &p : m_points)
        if (std::abs(p.x() - p.y()) > 1e-9)
            return false;
    return m_points.first().x() <= 1e-9 && m_points.last().x() >= 1.0 - 1e-9;
}

QJsonArray ResponseCurve::toJson() const
{
    QJsonArray a;
    for (const QPointF &p : m_points)
        a.append(QJsonArray { p.x(), p.y() });
    return a;
}

ResponseCurve ResponseCurve::fromJson(const QJsonArray &array)
{
    QVector<QPointF> pts;
    for (const QJsonValue &v : array) {
        const QJsonArray xy = v.toArray();
        if (xy.size() == 2)
            pts.push_back(QPointF(xy[0].toDouble(), xy[1].toDouble()));
    }
    return ResponseCurve(pts);
}

// ---------------------------------------------------------------------------
// Pen input

namespace {
    struct InputInfo {
        PenInput input;
        const char *key;
        const char *name;
    };
    const InputInfo kInputs[] = {
        { PenInput::None, "none", QT_TRANSLATE_NOOP("wp::Brush", "None") },
        { PenInput::Pressure, "pressure", QT_TRANSLATE_NOOP("wp::Brush", "Pen pressure") },
        { PenInput::Velocity, "velocity", QT_TRANSLATE_NOOP("wp::Brush", "Speed") },
        { PenInput::TiltAltitude, "tiltAltitude", QT_TRANSLATE_NOOP("wp::Brush", "Tilt") },
        { PenInput::TiltDirection, "tiltDirection",
            QT_TRANSLATE_NOOP("wp::Brush", "Tilt direction") },
        { PenInput::Rotation, "rotation", QT_TRANSLATE_NOOP("wp::Brush", "Pen rotation") },
        { PenInput::StrokeDirection, "strokeDirection",
            QT_TRANSLATE_NOOP("wp::Brush", "Stroke direction") },
        { PenInput::Random, "random", QT_TRANSLATE_NOOP("wp::Brush", "Random") },
        { PenInput::Fade, "fade", QT_TRANSLATE_NOOP("wp::Brush", "Fade") },
    };

    constexpr double kPi = 3.14159265358979323846;

    double fract(double v) { return v - std::floor(v); }
} // namespace

QString penInputName(PenInput input)
{
    for (const InputInfo &i : kInputs)
        if (i.input == input)
            return QCoreApplication::translate("wp::Brush", i.name);
    return {};
}

QString penInputKey(PenInput input)
{
    for (const InputInfo &i : kInputs)
        if (i.input == input)
            return QString::fromLatin1(i.key);
    return QStringLiteral("none");
}

PenInput penInputFromKey(const QString &key)
{
    for (const InputInfo &i : kInputs)
        if (key == QLatin1String(i.key))
            return i.input;
    return PenInput::None;
}

double PenState::value(PenInput input) const
{
    switch (input) {
    case PenInput::None:
        return 1.0;
    case PenInput::Pressure:
        return pressure;
    case PenInput::Velocity:
        return velocity;
    case PenInput::TiltAltitude:
        return tiltAltitude;
    case PenInput::TiltDirection:
        return tiltDirection;
    case PenInput::Rotation:
        return rotation;
    case PenInput::StrokeDirection:
        return strokeDirection;
    case PenInput::Random:
        return random;
    case PenInput::Fade:
        return fade;
    }
    return 1.0;
}

double PenState::altitudeFromTilt(double tiltX, double tiltY)
{
    // The pen leans tan(tiltX), tan(tiltY) per unit of height.
    const double tx = std::tan(qDegreesToRadians(std::clamp(tiltX, -89.0, 89.0)));
    const double ty = std::tan(qDegreesToRadians(std::clamp(tiltY, -89.0, 89.0)));
    const double fromVertical = qRadiansToDegrees(std::atan(std::hypot(tx, ty)));
    return std::clamp(1.0 - fromVertical / 90.0, 0.0, 1.0);
}

double PenState::directionFromTilt(double tiltX, double tiltY)
{
    if (std::abs(tiltX) < 1e-6 && std::abs(tiltY) < 1e-6)
        return 0.0;
    const double tx = std::tan(qDegreesToRadians(std::clamp(tiltX, -89.0, 89.0)));
    const double ty = std::tan(qDegreesToRadians(std::clamp(tiltY, -89.0, 89.0)));
    return fract(std::atan2(-ty, tx) / (2.0 * kPi) + 1.0);
}

double BrushDynamic::factor(const PenState &pen) const
{
    if (input == PenInput::None)
        return 1.0;
    const double m = std::clamp(minimum, 0.0, 1.0);
    return m + (1.0 - m) * curve.map(pen.value(input));
}

QJsonObject BrushDynamic::toJson() const
{
    QJsonObject o;
    o["input"] = penInputKey(input);
    if (!curve.isLinear())
        o["curve"] = curve.toJson();
    o["minimum"] = minimum;
    return o;
}

BrushDynamic BrushDynamic::fromJson(const QJsonObject &o)
{
    BrushDynamic d;
    d.input = penInputFromKey(o.value("input").toString());
    if (o.contains("curve"))
        d.curve = ResponseCurve::fromJson(o.value("curve").toArray());
    d.minimum = std::clamp(o.value("minimum").toDouble(0.0), 0.0, 1.0);
    return d;
}

// ---------------------------------------------------------------------------
// Blend keys

QString brushBlendKey(BrushBlend blend)
{
    switch (blend) {
    case BrushBlend::Normal:
        return QStringLiteral("normal");
    case BrushBlend::Behind:
        return QStringLiteral("behind");
    case BrushBlend::Erase:
        return QStringLiteral("erase");
    case BrushBlend::Smudge:
        return QStringLiteral("smudge");
    case BrushBlend::Blur:
        return QStringLiteral("blur");
    }
    return QStringLiteral("normal");
}

BrushBlend brushBlendFromKey(const QString &key)
{
    if (key == QLatin1String("behind"))
        return BrushBlend::Behind;
    if (key == QLatin1String("erase"))
        return BrushBlend::Erase;
    if (key == QLatin1String("smudge"))
        return BrushBlend::Smudge;
    if (key == QLatin1String("blur"))
        return BrushBlend::Blur;
    return BrushBlend::Normal;
}

// ---------------------------------------------------------------------------
// BrushPreset

namespace {
    QString imageToBase64(const QImage &img)
    {
        if (img.isNull())
            return {};
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        return QString::fromLatin1(bytes.toBase64());
    }

    // Grayscale masks only, of a sane size (files may come from anywhere).
    QImage maskFromBase64(const QString &text)
    {
        if (text.isEmpty())
            return {};
        QByteArray data = QByteArray::fromBase64(text.toLatin1());
        QBuffer in(&data);
        in.open(QIODevice::ReadOnly);
        QImageReader reader(&in, "PNG");
        // Check the size from the header first: a tiny file can declare a gigantic image.
        const QSize declared = reader.size();
        if (!declared.isValid() || declared.width() > 16384 || declared.height() > 16384
            || qint64(declared.width()) * declared.height() > 64LL * 1024 * 1024)
            return {};
        QImage img;
        if (!reader.read(&img) || img.isNull())
            return {};
        if (img.width() > 4096 || img.height() > 4096)
            img = img.scaled(std::min(img.width(), 4096), std::min(img.height(), 4096),
                Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return img.convertToFormat(QImage::Format_Grayscale8);
    }

    double num(const QJsonObject &o, const char *key, double def, double lo, double hi)
    {
        const double v = o.value(QLatin1String(key)).toDouble(def);
        return std::isfinite(v) ? std::clamp(v, lo, hi) : def;
    }
} // namespace

BrushPreset BrushPreset::defaultPen()
{
    BrushPreset p;
    p.id = QStringLiteral("builtin.default-pen");
    p.name = QCoreApplication::translate("wp::Brush", "Pen");
    p.builtin = true;
    p.tip.hardness = 0.95;
    p.sizeDynamic.input = PenInput::Pressure;
    p.sizeDynamic.minimum = 0.15;
    return p;
}

QJsonObject BrushPreset::toJson() const
{
    QJsonObject o;
    o["format"] = QStringLiteral("widerpro-brush");
    o["version"] = 1;
    o["id"] = id;
    o["name"] = name;
    o["group"] = group;

    QJsonObject t;
    t["shape"] = tip.shape == BrushTip::Shape::Image ? QStringLiteral("image")
                                                     : QStringLiteral("round");
    t["hardness"] = tip.hardness;
    t["roundness"] = tip.roundness;
    t["angle"] = tip.angle;
    t["angleInput"] = penInputKey(tip.angleInput);
    t["angleJitter"] = tip.angleJitter;
    t["roundnessDynamic"] = tip.roundnessDynamic.toJson();
    if (tip.shape == BrushTip::Shape::Image) {
        t["image"] = imageToBase64(tip.image);
        if (!tip.moreImages.isEmpty()) {
            QJsonArray more;
            for (const QImage &img : tip.moreImages)
                more.append(imageToBase64(img));
            t["moreImages"] = more;
            t["pick"] = int(tip.pick);
        }
    }
    if (tip.ribbon)
        t["ribbon"] = true;
    if (tip.flipXByChance)
        t["flipX"] = true;
    if (tip.flipYByChance)
        t["flipY"] = true;
    o["tip"] = t;

    // Written only when used, so that plain brushes read as before.
    auto number = [&o](const char *key, double v, double plain = 0.0) {
        if (v != plain)
            o[QLatin1String(key)] = v;
    };
    auto dynamic = [&o](const char *key, const BrushDynamic &d) {
        if (d.enabled())
            o[QLatin1String(key)] = d.toJson();
    };
    number("count", count, 1);
    number("countJitter", countJitter);
    number("sizeJitter", sizeJitter);
    number("opacityJitter", opacityJitter);
    number("secondMix", secondMix);
    number("secondJitter", secondJitter);
    if (secondMix > 0 || secondJitter > 0 || secondColor != 0xffffffffu)
        o["secondColor"] = QColor::fromRgb(secondColor).name();
    if (scatterAlong)
        o["scatterAlong"] = true;
    dynamic("scatterDynamic", scatterDynamic);
    dynamic("spacingDynamic", spacingDynamic);
    dynamic("countDynamic", countDynamic);
    dynamic("secondDynamic", secondDynamic);

    o["size"] = size;
    o["sizeDynamic"] = sizeDynamic.toJson();
    o["spacing"] = spacing;
    o["scatter"] = scatter;
    o["opacity"] = opacity;
    o["opacityDynamic"] = opacityDynamic.toJson();
    o["flow"] = flow;
    if (build != Build::Glaze)
        o["build"] = int(build);
    if (wetEdge > 0) {
        o["wetEdge"] = wetEdge;
        o["wetEdgeWidth"] = wetEdgeWidth;
    }
    o["flowDynamic"] = flowDynamic.toJson();
    o["blend"] = brushBlendKey(blend);
    o["mixing"] = mixing;
    o["inkMix"] = int(inkMix);
    o["paintAmount"] = paintAmount;
    o["paintDensity"] = paintDensity;
    o["perceptualMix"] = perceptualMix;
    o["hueJitter"] = hueJitter;
    o["saturationJitter"] = saturationJitter;
    o["valueJitter"] = valueJitter;

    if (!texture.isNull()) {
        QJsonObject x;
        x["image"] = imageToBase64(texture.image);
        x["scale"] = texture.scale;
        x["strength"] = texture.strength;
        x["invert"] = texture.invert;
        x["strengthDynamic"] = texture.strengthDynamic.toJson();
        if (texture.mode != BrushTexture::Mode::Multiply)
            x["mode"] = int(texture.mode);
        if (texture.contrast != 0)
            x["contrast"] = texture.contrast;
        if (texture.moving)
            x["moving"] = true;
        o["texture"] = x;
    }

    o["taperStart"] = taperStart;
    o["taperEnd"] = taperEnd;
    o["velocityRange"] = velocityRange;
    o["fadeLength"] = fadeLength;
    o["stabilizerMode"] = stabilizerMode;
    o["stabilizerAmount"] = stabilizerAmount;
    o["stabilizerCatchUp"] = stabilizerCatchUp;
    o["smoothing"] = smoothing;
    o["antialias"] = antialias;
    return o;
}

std::optional<BrushPreset> BrushPreset::fromJson(const QJsonObject &o, QString *error)
{
    if (o.value("format").toString() != QLatin1String("widerpro-brush")) {
        if (error)
            *error = QCoreApplication::translate("wp::Brush", "Not a WiderPro brush.");
        return std::nullopt;
    }
    if (o.value("version").toInt(1) > 1) {
        if (error)
            *error = QCoreApplication::translate(
                "wp::Brush", "This brush was made by a newer version of WiderPro.");
        return std::nullopt;
    }
    BrushPreset p;
    p.id = o.value("id").toString();
    if (p.id.isEmpty())
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.name = o.value("name").toString().left(200);
    p.group = o.value("group").toString(QString::fromLatin1(brushgroup::Pen)).left(64);

    const QJsonObject t = o.value("tip").toObject();
    p.tip.shape = t.value("shape").toString() == QLatin1String("image") ? BrushTip::Shape::Image
                                                                         : BrushTip::Shape::Round;
    p.tip.hardness = num(t, "hardness", p.tip.hardness, 0, 1);
    p.tip.roundness = num(t, "roundness", p.tip.roundness, 0.05, 1);
    p.tip.angle = num(t, "angle", 0, -360, 360);
    p.tip.angleInput = penInputFromKey(t.value("angleInput").toString());
    p.tip.angleJitter = num(t, "angleJitter", 0, 0, 180);
    p.tip.roundnessDynamic = BrushDynamic::fromJson(t.value("roundnessDynamic").toObject());
    if (p.tip.shape == BrushTip::Shape::Image) {
        p.tip.image = maskFromBase64(t.value("image").toString());
        if (p.tip.image.isNull())
            p.tip.shape = BrushTip::Shape::Round; // Unreadable tip: fall back
        const QJsonArray more = t.value("moreImages").toArray();
        for (const QJsonValue &v : more) {
            if (p.tip.moreImages.size() >= BrushTip::kMaxImages - 1)
                break;
            const QImage img = maskFromBase64(v.toString());
            if (!img.isNull())
                p.tip.moreImages.push_back(img);
        }
        p.tip.pick = BrushTip::Pick(int(num(t, "pick", 0, 0, 2)));
    }
    p.tip.flipXByChance = t.value("flipX").toBool();
    p.tip.ribbon = t.value("ribbon").toBool();
    p.tip.flipYByChance = t.value("flipY").toBool();

    p.size = num(o, "size", p.size, 0.1, 5000);
    p.sizeDynamic = BrushDynamic::fromJson(o.value("sizeDynamic").toObject());
    p.spacing = num(o, "spacing", p.spacing, 0.01, 10);
    p.scatter = num(o, "scatter", 0, 0, 10);
    p.opacity = num(o, "opacity", 1, 0, 1);
    p.opacityDynamic = BrushDynamic::fromJson(o.value("opacityDynamic").toObject());
    p.flow = num(o, "flow", 1, 0, 1);
    p.build = Build(int(num(o, "build", 0, 0, 2)));
    p.wetEdge = num(o, "wetEdge", 0, 0, 1);
    p.wetEdgeWidth = num(o, "wetEdgeWidth", 6, 1, 40);
    p.flowDynamic = BrushDynamic::fromJson(o.value("flowDynamic").toObject());
    p.blend = brushBlendFromKey(o.value("blend").toString());
    p.mixing = num(o, "mixing", 0, 0, 1);
    p.inkMix = InkMixMode(int(num(o, "inkMix", 0, 0, 2)));
    p.paintAmount = num(o, "paintAmount", 0, 0, 1);
    p.paintDensity = num(o, "paintDensity", 1, 0, 1);
    p.perceptualMix = o.value("perceptualMix").toBool(false);
    p.hueJitter = num(o, "hueJitter", 0, 0, 0.5);
    p.saturationJitter = num(o, "saturationJitter", 0, 0, 1);
    p.valueJitter = num(o, "valueJitter", 0, 0, 1);

    if (o.contains("texture")) {
        const QJsonObject x = o.value("texture").toObject();
        p.texture.image = maskFromBase64(x.value("image").toString());
        p.texture.scale = num(x, "scale", 1, 0.05, 20);
        p.texture.strength = num(x, "strength", 1, 0, 1);
        p.texture.invert = x.value("invert").toBool();
        p.texture.strengthDynamic = BrushDynamic::fromJson(x.value("strengthDynamic").toObject());
        p.texture.mode = BrushTexture::Mode(int(num(x, "mode", 0, 0, 2)));
        p.texture.contrast = num(x, "contrast", 0, -1, 1);
        p.texture.moving = x.value("moving").toBool();
    }
    p.count = int(num(o, "count", 1, 1, 16));
    p.countJitter = num(o, "countJitter", 0, 0, 1);
    p.sizeJitter = num(o, "sizeJitter", 0, 0, 1);
    p.opacityJitter = num(o, "opacityJitter", 0, 0, 1);
    p.secondMix = num(o, "secondMix", 0, 0, 1);
    p.secondJitter = num(o, "secondJitter", 0, 0, 1);
    const QColor second(o.value("secondColor").toString());
    if (second.isValid())
        p.secondColor = second.rgb();
    p.scatterAlong = o.value("scatterAlong").toBool();
    p.scatterDynamic = BrushDynamic::fromJson(o.value("scatterDynamic").toObject());
    p.spacingDynamic = BrushDynamic::fromJson(o.value("spacingDynamic").toObject());
    p.countDynamic = BrushDynamic::fromJson(o.value("countDynamic").toObject());
    p.secondDynamic = BrushDynamic::fromJson(o.value("secondDynamic").toObject());

    p.taperStart = num(o, "taperStart", 0, 0, 10000);
    p.taperEnd = num(o, "taperEnd", 0, 0, 10000);
    p.velocityRange = num(o, "velocityRange", p.velocityRange, 10, 1e6);
    p.fadeLength = num(o, "fadeLength", p.fadeLength, 1, 1e6);
    p.stabilizerMode = int(num(o, "stabilizerMode", p.stabilizerMode, 0, 2));
    p.stabilizerAmount = num(o, "stabilizerAmount", p.stabilizerAmount, 0, 1);
    p.stabilizerCatchUp = o.value("stabilizerCatchUp").toBool(p.stabilizerCatchUp);
    p.smoothing = num(o, "smoothing", p.smoothing, 0, 1);
    p.antialias = o.value("antialias").toBool(true);
    p.builtin = false; // Files never carry built-in status
    return p;
}

BrushPreset BrushPreset::duplicate(const QString &newName) const
{
    BrushPreset p = *this;
    p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.name = newName;
    p.builtin = false;
    return p;
}

// ---------------------------------------------------------------------------
// Dabs

BrushDab evaluateDab(const BrushPreset &preset, const PenState &pen, const QPointF &pos,
    double distance)
{
    BrushDab d;
    d.pos = pos;
    double taper = 1.0;
    if (preset.taperStart > 0) {
        const double t = std::clamp(distance / preset.taperStart, 0.0, 1.0);
        taper = 0.08 + 0.92 * t * t * (3 - 2 * t); // Smoothstep from a thin start
    }
    d.size = std::max(0.0, preset.size * preset.sizeDynamic.factor(pen) * taper);
    d.opacity = std::clamp(preset.opacity * preset.opacityDynamic.factor(pen), 0.0, 1.0);
    d.flow = std::clamp(preset.flow * preset.flowDynamic.factor(pen), 0.0, 1.0);

    double angle = preset.tip.angle;
    if (preset.tip.angleInput != PenInput::None)
        angle += pen.value(preset.tip.angleInput) * 360.0;
    if (preset.tip.angleJitter > 0) // A second random from the first, decorrelated
        angle += preset.tip.angleJitter * (fract(pen.random * 7.31 + 0.137) * 2.0 - 1.0);
    d.angle = angle;
    d.roundness = std::clamp(preset.tip.roundness * preset.tip.roundnessDynamic.factor(pen),
        0.05, 1.0);
    d.textureStrength = preset.texture.isNull()
        ? 0.0
        : std::clamp(preset.texture.strength * preset.texture.strengthDynamic.factor(pen), 0.0,
            1.0);
    return d;
}

} // namespace wp
