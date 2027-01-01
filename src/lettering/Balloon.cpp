#include "lettering/Balloon.h"

#include <QCoreApplication>
#include <QHash>
#include <QLineF>
#include <QPainterPathStroker>

#include <algorithm>
#include <array>
#include <cmath>

namespace wp::lettering {

namespace {

    constexpr double kPi = 3.14159265358979323846;

    const std::array<const char *, 8> &ids()
    {
        static const std::array<const char *, 8> names { "oval", "round", "box", "cloud", "burst", "wavy",
            "whisper", "none" };
        return names;
    }

    double cornerRadius(const QSizeF &size) { return std::min(size.width(), size.height()) * 0.28; }

    // `count` points around an ellipse, about equally far apart.
    QVector<QPointF> around(double a, double b, int count)
    {
        constexpr int kSteps = 720;
        QVector<double> run { 0 };
        QPointF last(a, 0);
        for (int i = 1; i <= kSteps; ++i) {
            const double t = 2 * kPi * i / kSteps;
            const QPointF p(a * std::cos(t), b * std::sin(t));
            run << run.last() + QLineF(last, p).length();
            last = p;
        }
        QVector<QPointF> out;
        int at = 0;
        for (int i = 0; i < count; ++i) {
            const double want = run.last() * i / count;
            while (at < kSteps && run[at + 1] < want)
                ++at;
            const double t = 2 * kPi * at / kSteps;
            out << QPointF(a * std::cos(t), b * std::sin(t));
        }
        return out;
    }

    // All shapes keep the box (or the ellipse in it) of `size` inside them:
    // bumps and spikes only go outwards.
    QPainterPath outline(Shape shape, const QSizeF &size)
    {
        const double a = size.width() / 2, b = size.height() / 2;
        const QRectF box(-a, -b, 2 * a, 2 * b);
        QPainterPath path;
        switch (shape) {
        case Shape::None:
            break;
        case Shape::Oval:
        case Shape::Whisper:
            path.addEllipse(box);
            break;
        case Shape::Round:
            path.addRoundedRect(box, cornerRadius(size), cornerRadius(size));
            break;
        case Shape::Box:
            path.addRect(box);
            break;
        case Shape::Cloud: {
            const double unit = std::max(8.0, std::min(a, b) * 0.55);
            const int count = std::clamp(int(std::lround(kPi * (a + b) / unit)), 9, 40);
            const QVector<QPointF> at = around(a, b, count);
            path.moveTo(at.first());
            for (int i = 0; i < count; ++i) {
                const QPointF p = at[i], q = at[(i + 1) % count];
                const QPointF d = q - p;
                const QPointF out(d.y() * 0.52, -d.x() * 0.52); // Away from the middle
                path.cubicTo(p + out, q + out, q);
            }
            path.closeSubpath();
            break;
        }
        case Shape::Burst: {
            const int count = std::clamp(int(std::lround((a + b) / 16)), 11, 22);
            const QVector<QPointF> at = around(a * 1.07, b * 1.07, count * 2);
            static const double reach[] = { 1.27, 1.16, 1.34, 1.2, 1.24 };
            path.moveTo(at[0]);
            for (int i = 0; i < count; ++i) {
                path.lineTo(at[2 * i + 1] * reach[i % 5]);
                path.lineTo(at[(2 * i + 2) % (2 * count)]);
            }
            path.closeSubpath();
            break;
        }
        case Shape::Wavy: {
            const int waves = std::clamp(int(std::lround((a + b) / 22)), 8, 24);
            const int steps = waves * 16;
            for (int i = 0; i <= steps; ++i) {
                const double t = 2 * kPi * i / steps;
                const double r = 1.012 + 0.04 * (1 + std::sin(waves * t));
                const QPointF p(a * r * std::cos(t), b * r * std::sin(t));
                if (i == 0)
                    path.moveTo(p);
                else
                    path.lineTo(p);
            }
            path.closeSubpath();
            break;
        }
        }
        return path;
    }

    // Where the ray from the middle towards `to` leaves the body.
    QPointF rootOn(Shape shape, const QSizeF &size, const QPointF &to)
    {
        const double a = std::max(1.0, size.width() / 2), b = std::max(1.0, size.height() / 2);
        const double x = to.x() / a, y = to.y() / b;
        const double reach = shape == Shape::Box || shape == Shape::Round || shape == Shape::None
            ? std::max(std::abs(x), std::abs(y))
            : std::hypot(x, y);
        return reach > 1e-9 ? to / reach : QPointF(0, b);
    }

    void search(const Balloon &b, QSizeF *size, double *textSize)
    {
        *size = b.size;
        *textSize = b.style.size;
        if (b.fit == Fit::Off || fits(b.text, b.style, textRegion(b, b.size)))
            return;
        if (b.fit == Fit::Balloon) {
            double lo = 1, hi = 1.25;
            while (hi < 40 && !fits(b.text, b.style, textRegion(b, b.size * hi))) {
                lo = hi;
                hi *= 1.5;
            }
            for (int i = 0; i < 9; ++i) {
                const double mid = (lo + hi) / 2;
                (fits(b.text, b.style, textRegion(b, b.size * mid)) ? hi : lo) = mid;
            }
            *size = b.size * hi;
            return;
        }
        const Region region = textRegion(b, b.size);
        TextStyle style = b.style;
        double lo = std::min(b.smallest, b.style.size), hi = b.style.size;
        style.size = lo;
        if (fits(b.text, style, region)) {
            for (int i = 0; i < 8; ++i) {
                style.size = (lo + hi) / 2;
                (fits(b.text, style, region) ? lo : hi) = style.size;
            }
        }
        *textSize = lo;
    }

} // namespace

// Handles, frames and hit tests ask again and again for the same balloon.
void fitted(const Balloon &b, QSizeF *size, double *textSize)
{
    static QHash<QString, QPair<QSizeF, double>> known;
    QString key = b.text;
    for (const double v : { double(b.shape), double(b.fit), b.size.width(), b.size.height(), b.padding,
             b.lineWidth, b.smallest, b.style.size, b.style.leading, b.style.tracking, b.style.edge,
             double(b.style.align), double(b.style.bold), double(b.style.italic), double(b.style.upper),
             double(b.style.vertical), double(b.style.ruby), double(b.style.combineDigits) })
        key += QLatin1Char('|') + QString::number(v, 'g', 12);
    key += QLatin1Char('|') + b.style.family;
    const auto found = known.constFind(key);
    if (found != known.constEnd()) {
        *size = found->first;
        *textSize = found->second;
        return;
    }
    search(b, size, textSize);
    if (known.size() >= 512)
        known.clear();
    known.insert(key, { *size, *textSize });
}

QString shapeId(Shape shape) { return QString::fromLatin1(ids()[size_t(shape)]); }

Shape shapeFromId(const QString &id, bool *ok)
{
    if (ok)
        *ok = true;
    for (size_t i = 0; i < ids().size(); ++i)
        if (id == QLatin1String(ids()[i]))
            return Shape(int(i));
    if (ok)
        *ok = false;
    return Shape::Oval;
}

QString shapeName(Shape shape)
{
    static const char *const names[] = { QT_TRANSLATE_NOOP("wp::Lettering", "Oval"),
        QT_TRANSLATE_NOOP("wp::Lettering", "Rounded box"), QT_TRANSLATE_NOOP("wp::Lettering", "Box"),
        QT_TRANSLATE_NOOP("wp::Lettering", "Cloud"), QT_TRANSLATE_NOOP("wp::Lettering", "Burst"),
        QT_TRANSLATE_NOOP("wp::Lettering", "Wavy"), QT_TRANSLATE_NOOP("wp::Lettering", "Whisper"),
        QT_TRANSLATE_NOOP("wp::Lettering", "Text only") };
    return QCoreApplication::translate("wp::Lettering", names[int(shape)]);
}

QPainterPath bodyPath(Shape shape, const QSizeF &size, const QVector<Tail> &tails)
{
    QPainterPath body = outline(shape, size);
    if (shape == Shape::None)
        return body;
    QVector<QPainterPath> loose; // Thought bubbles
    for (const Tail &tail : tails) {
        const QPointF root = rootOn(shape, size, tail.tip);
        const double beyond = QLineF(root, tail.tip).length();
        // A tip inside the body leaves nothing to see.
        if (QLineF({}, tail.tip).length() <= QLineF({}, root).length() + 2 || beyond < 2)
            continue;
        const QPointF along = (tail.tip - root) / beyond;
        const QPointF aside(-along.y(), along.x());
        if (shape == Shape::Cloud) {
            const QPointF control = (root + tail.tip) / 2 + aside * tail.bend;
            const double big = std::max(3.0, tail.width * 0.42);
            const double sizes[] = { big, big * 0.7, big * 0.45 };
            const double places[] = { 0.22, 0.62, 0.94 };
            for (int i = 0; i < 3; ++i) {
                const double t = places[i], u = 1 - t;
                const QPointF at = root * (u * u) + control * (2 * u * t) + tail.tip * (t * t);
                QPainterPath bubble;
                bubble.addEllipse(at, sizes[i], sizes[i]);
                if (!bubble.intersects(body))
                    loose << bubble;
            }
            continue;
        }
        // The two sides start inside the body, so that the union has no seam.
        const QPointF start = root * 0.62;
        const double whole = QLineF(start, tail.tip).length();
        const double half = std::min(tail.width / 2 * whole / beyond,
            std::min(size.width(), size.height()) * 0.28);
        const QPointF control = (root + tail.tip) / 2 + aside * tail.bend;
        QPainterPath spike;
        spike.moveTo(start + aside * half);
        spike.quadTo(control + aside * (half * 0.22), tail.tip);
        spike.quadTo(control - aside * (half * 0.22), start - aside * half);
        spike.closeSubpath();
        body = body.united(spike);
    }
    body.setFillRule(Qt::WindingFill);
    for (const QPainterPath &bubble : std::as_const(loose))
        body.addPath(bubble);
    return body;
}

QPainterPath outlineOf(const QPainterPath &body, Shape shape, double width)
{
    if (body.isEmpty() || width <= 0)
        return {};
    QPainterPathStroker pen;
    pen.setWidth(width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(shape == Shape::Box || shape == Shape::Burst ? Qt::MiterJoin : Qt::RoundJoin);
    pen.setMiterLimit(6);
    if (shape == Shape::Whisper)
        pen.setDashPattern({ 3.5, 3.0 });
    return pen.createStroke(body);
}

Region textRegion(const Balloon &b, const QSizeF &size)
{
    double inset = b.padding + (b.shape == Shape::None ? 0 : b.lineWidth / 2) + b.style.edge;
    if (b.shape == Shape::Round)
        inset = std::max(inset, cornerRadius(size) * 0.3 + b.lineWidth / 2);
    Region r;
    r.ellipse = b.shape == Shape::Oval || b.shape == Shape::Whisper || b.shape == Shape::Cloud
        || b.shape == Shape::Burst || b.shape == Shape::Wavy;
    r.a = std::max(1.0, size.width() / 2 - inset);
    r.b = std::max(1.0, size.height() / 2 - inset);
    return r;
}

Made make(const Balloon &b)
{
    Made out;
    fitted(b, &out.size, &out.textSize);
    out.body = bodyPath(b.shape, out.size, b.tails);
    out.line = outlineOf(out.body, b.shape, b.lineWidth);
    TextStyle style = b.style;
    style.size = out.textSize;
    const Region region = textRegion(b, out.size);
    const Typeset set = setType(b.text, style, &region);
    out.letters = set.letters;
    out.overflow = set.overflow;
    out.missing = set.missing;
    if (style.edge > 0 && !set.letters.isEmpty()) {
        QPainterPathStroker pen;
        pen.setWidth(style.edge * 2);
        pen.setJoinStyle(Qt::RoundJoin);
        pen.setCapStyle(Qt::RoundCap);
        out.edge = pen.createStroke(set.letters);
        out.edge.setFillRule(Qt::WindingFill);
    }
    return out;
}

} // namespace wp::lettering
