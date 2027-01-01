#include "app/welcome/StartPictures.h"

#include <QConicalGradient>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp::startpictures {

namespace {

    // All pictures are drawn on a sheet of this size.
    constexpr double kW = 240, kH = 120;

    const QColor kNight(0x24, 0x31, 0x57), kBlue(0x4c, 0x7d, 0xc4), kSky(0x8f, 0xbf, 0xee), kRose(0xe7, 0x9c, 0xa4),
        kPeach(0xf7, 0xcf, 0xa0), kCream(0xff, 0xf4, 0xde), kGreen(0x5d, 0x9b, 0x83), kDark(0x1b, 0x24, 0x3b);

    void begin(QPainter &p, const QRectF &r)
    {
        const double scale = std::max(r.width() / kW, r.height() / kH);
        p.translate(r.center());
        p.scale(scale, scale);
        p.translate(-kW / 2, -kH / 2);
        p.setPen(Qt::NoPen);
    }

    void backdrop(QPainter &p, const QColor &top, const QColor &bottom)
    {
        QLinearGradient g(0, 0, 0, kH);
        g.setColorAt(0, top);
        g.setColorAt(1, bottom);
        p.fillRect(QRectF(-kW, -kH, kW * 3, kH * 3), g);
    }

    // Two rows of hills over the width of `r`, in its lower part.
    void hills(QPainter &p, const QRectF &r, const QColor &far, const QColor &near)
    {
        const auto at = [&r](double x, double y) { return QPointF(r.left() + r.width() * x, r.top() + r.height() * y); };
        QPainterPath back(at(0, 0.72));
        back.cubicTo(at(0.18, 0.46), at(0.3, 0.52), at(0.44, 0.68));
        back.cubicTo(at(0.6, 0.4), at(0.78, 0.44), at(1, 0.7));
        back.lineTo(at(1, 1));
        back.lineTo(at(0, 1));
        p.fillPath(back, far);
        QPainterPath front(at(0, 0.86));
        front.cubicTo(at(0.25, 0.68), at(0.5, 0.98), at(0.7, 0.8));
        front.cubicTo(at(0.82, 0.7), at(0.94, 0.76), at(1, 0.84));
        front.lineTo(at(1, 1));
        front.lineTo(at(0, 1));
        p.fillPath(front, near);
    }

    // A line as a pen draws it: thin, thick, thin.
    void penLine(QPainter &p, const QPainterPath &path, double width, const QColor &color)
    {
        QPainterPath left, right;
        constexpr int n = 40;
        for (int i = 0; i <= n; ++i) {
            const double t = double(i) / n, half = width * std::sin(t * 3.14159265) * (0.55 + 0.45 * t) / 2 + 0.3;
            const double a = path.angleAtPercent(t) * 3.14159265 / 180;
            const QPointF c = path.pointAtPercent(t), side(std::sin(a) * half, std::cos(a) * half);
            i ? left.lineTo(c + side) : left.moveTo(c + side);
            i ? right.lineTo(c - side) : right.moveTo(c - side);
        }
        left.connectPath(right.toReversed());
        p.fillPath(left, color);
    }

    void landscape(QPainter &p)
    {
        backdrop(p, kNight, kRose);
        QLinearGradient sky(0, 0, 0, kH);
        sky.setColorAt(0, kNight);
        sky.setColorAt(0.55, QColor(0x8c, 0x74, 0xa8));
        sky.setColorAt(1, kPeach);
        p.fillRect(QRectF(0, 0, kW, kH), sky);
        p.setBrush(QColor(255, 244, 222, 50));
        p.drawEllipse(QPointF(164, 52), 30, 30);
        p.setBrush(kCream);
        p.drawEllipse(QPointF(164, 52), 19, 19);
        hills(p, QRectF(0, 0, kW, kH), QColor(0x5a, 0x53, 0x86), kDark);
        QPainterPath line(QPointF(26, 84));
        line.cubicTo(70, 20, 96, 104, 128, 58);
        line.cubicTo(146, 32, 168, 84, 214, 40);
        penLine(p, line, 7, QColor(255, 255, 255, 235));
    }

    void frames(QPainter &p)
    {
        backdrop(p, QColor(0x2b, 0x4a, 0x78), kBlue);
        // A ball jumps through the sheets; older drawings shine through.
        for (int i = 0; i < 4; ++i) {
            const QRectF sheet(22 + i * 34, 30 - i * 5, 94, 66);
            p.setBrush(QColor(0, 0, 0, 40));
            p.drawRoundedRect(sheet.translated(-3, 3), 5, 5);
            p.setBrush(i == 3 ? kCream : QColor(255, 244, 222, 60 + i * 40));
            p.drawRoundedRect(sheet, 5, 5);
        }
        const QPointF way[] = { { 48, 78 }, { 74, 50 }, { 108, 38 }, { 142, 47 }, { 172, 66 } };
        for (int i = 0; i < 5; ++i) {
            QColor ball(0xe0, 0x66, 0x6c);
            ball.setAlpha(i == 4 ? 255 : 60 + i * 32);
            p.setBrush(ball);
            const double squash = i == 4 ? 1.1 : 1;
            p.drawEllipse(way[i], 9.5 * squash, 9.5 / squash);
        }
        for (int i = 0; i < 20; ++i) {
            p.setBrush(QColor(255, 255, 255, i == 12 ? 255 : 70));
            p.drawRoundedRect(QRectF(12 + i * 11, 104, 8, i == 12 ? 9 : 6), 2, 2);
        }
    }

    void strip(QPainter &p)
    {
        backdrop(p, QColor(0x3a, 0x35, 0x5e), QColor(0x7a, 0x5e, 0x8e));
        for (const double x : { 24.0, 156.0 }) {
            p.setBrush(QColor(255, 255, 255, 22));
            p.drawRect(QRectF(x, -10, 60, kH + 20));
        }
        p.setBrush(QColor(0, 0, 0, 50));
        p.drawRect(QRectF(80, -10, 76, kH + 20));
        p.setBrush(kCream);
        p.drawRect(QRectF(84, -10, 72, kH + 20));
        const QRectF one(89, -10, 62, 44), two(89, 40, 36, 40), three(129, 40, 22, 40), four(89, 86, 62, 50);
        p.save();
        p.setClipRect(one);
        p.fillRect(one, kSky);
        hills(p, one, kBlue, kNight);
        p.restore();
        p.fillRect(two, kRose);
        p.setBrush(kNight);
        p.drawEllipse(QPointF(103, 66), 9, 10);
        p.drawRoundedRect(QRectF(90, 75, 27, 5), 2, 2);
        p.fillRect(three, kNight);
        for (int i = 0; i < 6; ++i) {
            const QPolygonF ray { QPointF(140, 60), QPointF(128 + i * 5, 39), QPointF(130 + i * 5, 39) };
            p.setBrush(QColor(255, 255, 255, 150));
            p.drawPolygon(ray);
        }
        p.fillRect(four, kPeach);
        // A balloon across the edge of a panel
        QPainterPath balloon;
        balloon.addEllipse(QPointF(136, 88), 17, 10);
        QPainterPath tail(QPointF(128, 94));
        tail.lineTo(122, 106);
        tail.lineTo(137, 97);
        balloon = balloon.united(tail);
        p.fillPath(balloon, Qt::white);
        p.setPen(QPen(kDark, 1));
        p.drawPath(balloon);
        p.setPen(Qt::NoPen);
        p.setBrush(kDark);
        for (int i = 0; i < 3; ++i)
            p.drawRoundedRect(QRectF(126 + i * 7, 86.5, 5, 2.6), 1, 1);
    }

    void slides(QPainter &p)
    {
        backdrop(p, QColor(0x25, 0x4f, 0x55), kGreen);
        for (int i = 0; i < 3; ++i) {
            p.setBrush(QColor(255, 255, 255, i == 0 ? 220 : 80));
            p.drawRoundedRect(QRectF(20, 18 + i * 30, 38, 24), 3, 3);
        }
        p.setBrush(QColor(0, 0, 0, 45));
        p.drawRoundedRect(QRectF(69, 21, 150, 84), 5, 5);
        p.setBrush(kCream);
        p.drawRoundedRect(QRectF(72, 18, 150, 84), 5, 5);
        p.setBrush(QColor(0xe0, 0x66, 0x6c));
        p.drawEllipse(QPointF(90, 35), 9, 9);
        p.setBrush(Qt::white);
        p.drawRoundedRect(QRectF(89, 30, 2.6, 10), 1, 1);
        p.setBrush(kDark);
        p.drawRoundedRect(QRectF(106, 29, 62, 5), 2, 2);
        p.setBrush(QColor(0x1b, 0x24, 0x3b, 90));
        p.drawRoundedRect(QRectF(106, 38, 44, 4), 2, 2);
        // First a circle, then a face
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(kDark, 2));
        p.drawEllipse(QPointF(106, 75), 14, 14);
        p.drawEllipse(QPointF(188, 75), 14, 14);
        p.setPen(QPen(QColor(0xe0, 0x66, 0x6c), 1.4));
        p.drawLine(QPointF(188, 62), QPointF(188, 88));
        p.drawLine(QPointF(175, 77), QPointF(201, 77));
        p.setPen(Qt::NoPen);
        p.setBrush(kGreen);
        p.drawRect(QRectF(132, 73.5, 22, 3.4));
        p.drawPolygon(QPolygonF { QPointF(153, 68), QPointF(163, 75.2), QPointF(153, 82.4) });
    }

    void studio(QPainter &p)
    {
        backdrop(p, QColor(0x2a, 0x2c, 0x36), QColor(0x3b, 0x3f, 0x4e));
        const QRectF canvas(40, 14, 126, 64);
        p.save();
        p.setClipRect(canvas);
        QLinearGradient sky(0, canvas.top(), 0, canvas.bottom());
        sky.setColorAt(0, kSky);
        sky.setColorAt(1, kCream);
        p.fillRect(canvas, sky);
        hills(p, canvas, kGreen, QColor(0x36, 0x66, 0x5f));
        // A box in space
        const QPointF o(103, 50);
        const double s = 15;
        const QPointF up(0, -s * 1.05), l(-s, -s * 0.5), r(s, -s * 0.5);
        p.setBrush(kPeach);
        p.drawPolygon(QPolygonF { o + up, o + up + l, o + up + l + r, o + up + r });
        p.setBrush(kRose);
        p.drawPolygon(QPolygonF { o, o + l, o + l + up, o + up });
        p.setBrush(QColor(0xb9, 0x6d, 0x7f));
        p.drawPolygon(QPolygonF { o, o + r, o + r + up, o + up });
        p.restore();
        for (int i = 0; i < 6; ++i) {
            p.setBrush(QColor(255, 255, 255, i == 2 ? 255 : 90));
            p.drawEllipse(QPointF(26, 20 + i * 10.5), 3, 3);
        }
        QConicalGradient wheel(QPointF(194, 34), 90);
        for (int i = 0; i <= 6; ++i)
            wheel.setColorAt(i / 6.0, QColor::fromHsvF(float((i % 6) / 6.0), 0.62f, 0.95f));
        p.setPen(QPen(QBrush(wheel), 6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(194, 34), 16, 16);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i) {
            p.setBrush(QColor(255, 255, 255, i == 0 ? 170 : 70));
            p.drawRoundedRect(QRectF(175, 58 + i * 8, 38, 5), 2, 2);
        }
        for (int row = 0; row < 2; ++row)
            for (int i = 0; i < 16; ++i) {
                const bool key = (i * 5 + row * 3) % 7 == 0;
                p.setBrush(key ? kPeach : QColor(255, 255, 255, 50));
                p.drawRoundedRect(QRectF(24 + i * 12, 88 + row * 11, 10, 8), 2, 2);
            }
        p.setBrush(QColor(0xe0, 0x66, 0x6c));
        p.drawRect(QRectF(100.3, 84, 1.6, 26));
    }

} // namespace

void paint(QPainter &p, const QRectF &r, ProjectKind kind)
{
    p.save();
    begin(p, r);
    switch (kind) {
    case ProjectKind::Illustration:
        landscape(p);
        break;
    case ProjectKind::Animation:
        frames(p);
        break;
    case ProjectKind::Webtoon:
        strip(p);
        break;
    case ProjectKind::Slides:
        slides(p);
        break;
    }
    p.restore();
}

void paintEverything(QPainter &p, const QRectF &r)
{
    p.save();
    begin(p, r);
    studio(p);
    p.restore();
}

} // namespace wp::startpictures
