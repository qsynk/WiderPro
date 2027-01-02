#include "render/Nature.h"

#include <widerpro_rs.h>

#include <QCache>
#include <QCoreApplication>
#include <QMutex>
#include <QPainter>
#include <QThread>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace wp {

const QVector<NatureKind> &natureKinds()
{
    // The order is that of wp-nature.
    static const QVector<NatureKind> kinds {
        { "drizzle", QT_TRANSLATE_NOOP("wp::Nature", "Drizzle"), 0.9, { 0xff8797b8, 0xffa9b8d6, 0xffd3def2 }, false },
        { "rain", QT_TRANSLATE_NOOP("wp::Nature", "Rain"), 0.9, { 0xff6f83ab, 0xff9db3da, 0xffdbe8ff }, false },
        { "storm", QT_TRANSLATE_NOOP("wp::Nature", "Storm"), 0.93, { 0xff5b6c93, 0xff8ba0c9, 0xffd2e0fb }, false },
        { "rainground", QT_TRANSLATE_NOOP("wp::Nature", "Rain on Ground"), 0.8, { 0xff6f83ab, 0xff9db3da, 0xffdbe8ff }, false },
        { "snow", QT_TRANSLATE_NOOP("wp::Nature", "Snow"), 0.9, { 0xffb9c6e0, 0xffdde6f6, 0xffffffff }, true },
        { "blizzard", QT_TRANSLATE_NOOP("wp::Nature", "Blizzard"), 0.9, { 0xffa9b8d6, 0xffd3def2, 0xffffffff }, false },
        { "torch", QT_TRANSLATE_NOOP("wp::Nature", "Torch"), 0.72, { 0xffd8401f, 0xffff8c1a, 0xffffe266 }, true },
        { "campfire", QT_TRANSLATE_NOOP("wp::Nature", "Campfire"), 0.82, { 0xffd8401f, 0xffff8c1a, 0xffffe266 }, true },
        { "blaze", QT_TRANSLATE_NOOP("wp::Nature", "Blaze"), 0.9, { 0xffb92d1c, 0xfff5701b, 0xffffd04a }, true },
        { "chimney", QT_TRANSLATE_NOOP("wp::Nature", "Chimney Smoke"), 0.85, { 0xff6c7083, 0xff9195a8, 0xffb9bccb }, true },
        { "steam", QT_TRANSLATE_NOOP("wp::Nature", "Steam"), 0.75, { 0xffcdd6e6, 0xffe8edf6, 0xffffffff }, false },
        { "dust", QT_TRANSLATE_NOOP("wp::Nature", "Dust Cloud"), 0.82, { 0xffb28a62, 0xffcfab82, 0xffe8cda6 }, true },
        { "ripples", QT_TRANSLATE_NOOP("wp::Nature", "Ripples"), 0.7, { 0xff4d7fc0, 0xff86b6e6, 0xffe4f4ff }, false },
        { "sea", QT_TRANSLATE_NOOP("wp::Nature", "Sea"), 0.55, { 0xff1f5f9e, 0xff2f7cba, 0xffeaf8ff }, true },
        { "waterfall", QT_TRANSLATE_NOOP("wp::Nature", "Waterfall"), 0.82, { 0xff3f86c8, 0xff86c3ee, 0xfff2fbff }, true },
        { "puddle", QT_TRANSLATE_NOOP("wp::Nature", "Puddle in the Rain"), 0.76, { 0xff3a5c8a, 0xff8db0da, 0xffe4f2ff }, true },
    };
    return kinds;
}

int natureKind(const QString &id)
{
    const auto &kinds = natureKinds();
    for (int i = 0; i < kinds.size(); ++i)
        if (id == QLatin1String(kinds[i].id))
            return i;
    return -1;
}

QString natureName(int kind)
{
    return QCoreApplication::translate("wp::Nature", natureKinds().value(kind, natureKinds().first()).name);
}

GeneratorSettings natureSettings(const QString &id)
{
    const int k = std::max(0, natureKind(id));
    const NatureKind &n = natureKinds()[k];
    GeneratorSettings g;
    g.type = GeneratorSettings::Type::Nature;
    g.params = { { "nature", QLatin1String(n.id) }, { "amount", 1.0 }, { "size", 1.0 }, { "speed", 1.0 },
        { "wind", 0.0 }, { "height", n.ground }, { "tones", 3 }, { "color1", QColor::fromRgba(n.colours[0]) },
        { "color2", QColor::fromRgba(n.colours[1]) }, { "color3", QColor::fromRgba(n.colours[2]) },
        { "outline", n.outline }, { "step", 2 }, { "seed", 1 } };
    return g;
}

QVector<NatureShape> natureShapes(const GeneratorSettings &g, int frame, double fps, const QSize &camera)
{
    const auto num = [&](const char *key, double def) { return g.params.value(QLatin1String(key), def).toDouble(); };
    const int kind = natureKind(g.params.value(QStringLiteral("nature")).toString());
    if (kind < 0 || camera.isEmpty())
        return {};
    // A drawing is held for one, two or three frames.
    const int step = std::clamp(int(num("step", 2)), 1, 3);
    const int drawn = (frame >= 0 ? frame / step : (frame - step + 1) / step) * step;
    WpNature p {};
    p.kind = uint32_t(kind);
    p.tones = uint32_t(std::clamp(int(num("tones", 3)), 2, 4));
    p.seed = uint32_t(std::clamp(num("seed", 1), 0.0, 1e9));
    p.width = camera.width();
    p.height = camera.height();
    p.amount = num("amount", 1);
    p.size = num("size", 1);
    p.speed = num("speed", 1);
    p.wind = num("wind", 0);
    p.ground = num("height", natureKinds()[kind].ground);
    p.time = drawn / (fps > 0 ? fps : 24.0);

    // The last frames drawn, so that one that stays costs nothing.
    static QMutex mutex;
    static QCache<QByteArray, QVector<NatureShape>> cache(400000); // Points
    const QByteArray key(reinterpret_cast<const char *>(&p), int(sizeof p));
    {
        const QMutexLocker lock(&mutex);
        if (const auto *known = cache.object(key))
            return *known;
    }
    size_t len = 0;
    float *data = wp_nature_shapes(&p, &len);
    QVector<NatureShape> out;
    const QPointF middle(camera.width() / 2.0, camera.height() / 2.0);
    int cost = 1;
    for (size_t i = 0; data && i + 5 <= len;) {
        NatureShape s;
        s.tone = int(data[i]);
        s.outline = data[i + 1] > 0;
        s.width = data[i + 2];
        s.alpha = data[i + 3];
        const size_t n = size_t(data[i + 4]);
        i += 5;
        if (i + n * 2 > len)
            break;
        s.points.reserve(int(n));
        for (size_t k = 0; k < n; ++k, i += 2)
            s.points << QPointF(data[i], data[i + 1]) - middle;
        cost += int(n);
        out << std::move(s);
    }
    wp_nature_free(data, len);
    const QMutexLocker lock(&mutex);
    cache.insert(key, new QVector<NatureShape>(out), cost);
    return out;
}

QColor natureColour(const GeneratorSettings &g, int tone)
{
    static const char *const keys[3] = { "color1", "color2", "color3" };
    const int tones = std::clamp(g.params.value(QStringLiteral("tones"), 3).toInt(), 2, 4);
    const auto at = [&](int i) { return g.params.value(QLatin1String(keys[i])).value<QColor>(); };
    // Two tones: the outer and the lightest; four: one lighter than the three.
    if (tones == 2)
        return at(tone <= 0 ? 0 : 2);
    return tone >= 3 ? at(2).lighter(115) : at(std::max(0, tone));
}

QColor natureLine(const GeneratorSettings &g)
{
    const QColor c = natureColour(g, 0);
    return QColor(c.red() * 2 / 5, c.green() * 2 / 5, c.blue() * 2 / 5);
}

double natureLineWidth(const QSize &camera) { return std::max(1.0, camera.height() / 360.0); }

namespace {

// The shapes whose boxes meet `clip`, painted with `p` in camera coordinates.
void paintShapes(QPainter &p, const GeneratorSettings &g, const QVector<NatureShape> &shapes,
    const QVector<QRectF> &boxes, const QRectF &clip, const QSize &camera)
{
    const bool outline = g.params.value(QStringLiteral("outline")).toBool();
    const QPen line(natureLine(g), natureLineWidth(camera), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double opacity = p.opacity();
    // Shapes of one tone share their line: it is drawn under all of them, so
    // that those that touch read as one.
    const auto lines = [&](int from) {
        const int tone = shapes[from].tone;
        p.setPen(line);
        p.setBrush(Qt::NoBrush);
        p.setOpacity(opacity);
        for (int i = from; i < shapes.size() && shapes[i].outline && shapes[i].tone == tone; ++i)
            p.drawPolygon(shapes[i].points);
    };
    bool under = false;
    for (int i = 0; i < shapes.size(); ++i) {
        const NatureShape &s = shapes[i];
        const bool lined = outline && s.outline;
        if (!lined && !boxes[i].intersects(clip))
            continue;
        if (lined && (!under || i == 0 || shapes[i - 1].tone != s.tone))
            lines(i);
        under = lined;
        QColor colour = natureColour(g, s.tone);
        colour.setAlphaF(colour.alphaF() * std::clamp(s.alpha, 0.0, 1.0));
        p.setOpacity(opacity);
        if (s.width > 0) {
            p.setPen(QPen(colour, s.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(s.points);
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(colour);
            if (s.points.size() == 4)
                p.drawConvexPolygon(s.points);
            else
                p.drawPolygon(s.points, Qt::WindingFill);
        }
    }
    p.setOpacity(opacity);
}

} // namespace

void drawNature(QPainter &p, const GeneratorSettings &g, int frame, double fps, const QSize &camera)
{
    const QVector<NatureShape> shapes = natureShapes(g, frame, fps, camera);
    if (shapes.isEmpty())
        return;
    QVector<QRectF> boxes;
    boxes.reserve(shapes.size());
    for (const NatureShape &s : shapes) {
        const double m = s.width / 2 + 2;
        boxes << s.points.boundingRect().adjusted(-m, -m, m, m);
    }
    const QRectF whole(-camera.width() / 2.0, -camera.height() / 2.0, camera.width(), camera.height());
    // A picture at the size it is shown at, painted in bands on all cores.
    const double shown = std::sqrt(std::abs(p.deviceTransform().determinant()));
    const double scale = std::clamp(std::isfinite(shown) ? shown : 1.0, 1.0 / 64,
        4096.0 / std::max(camera.width(), camera.height()));
    const QSize size(std::max(1, qRound(camera.width() * scale)), std::max(1, qRound(camera.height() * scale)));
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    const int bands = std::clamp(QThread::idealThreadCount(), 1, 8) * 2;
    if (image.isNull() || bands <= 2) {
        paintShapes(p, g, shapes, boxes, whole, camera);
        return;
    }
    uchar *bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    QVector<int> order(bands);
    std::iota(order.begin(), order.end(), 0);
    QtConcurrent::blockingMap(order, [&](int &band) {
        const int top = size.height() * band / bands, bottom = size.height() * (band + 1) / bands;
        if (bottom <= top)
            return;
        QImage part(bits + stride * top, size.width(), bottom - top, stride, QImage::Format_ARGB32_Premultiplied);
        part.fill(Qt::transparent);
        QPainter q(&part);
        q.translate(0, -top);
        q.scale(scale, scale);
        q.translate(camera.width() / 2.0, camera.height() / 2.0);
        const QRectF clip(whole.left(), whole.top() + top / scale, whole.width(), (bottom - top) / scale);
        paintShapes(q, g, shapes, boxes, clip, camera);
    });
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(whole, image);
}

} // namespace wp
