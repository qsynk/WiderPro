// Pixel tests of the raster brush engine (render/brush/RasterBrushStroke).

#include "core/BrushLibrary.h"
#include "render/brush/BrushPreview.h"
#include "render/brush/RasterBrushStroke.h"

#include "PerfSupport.h"
#include <QElapsedTimer>
#include <QPainter>
#include <QTest>

#include <QVector3D>

#include <cmath>

using namespace wp;

namespace {

BitmapCanvas makeCanvas(int w, int h, const QColor &fill = Qt::transparent)
{
    BitmapCanvas c;
    c.setImage(QImage(w, h, QImage::Format_ARGB32_Premultiplied));
    c.edit().fill(fill);
    c.origin = QPointF(0, 0);
    c.scale = 1.0;
    return c;
}

BrushPreset hardPen(double size = 20, double opacity = 1.0)
{
    BrushPreset p = BrushPreset::defaultPen();
    p.size = size;
    p.opacity = opacity;
    p.flow = 1.0;
    p.sizeDynamic = BrushDynamic();
    p.opacityDynamic = BrushDynamic();
    p.flowDynamic = BrushDynamic();
    p.tip.hardness = 1.0;
    p.spacing = 0.1;
    p.taperStart = 0;
    return p;
}

PenSample sampleAt(double x, double y, double pressure = 1.0, qint64 t = 0)
{
    PenSample s;
    s.pos = QPointF(x, y);
    s.pressure = pressure;
    s.timeMs = t;
    return s;
}

// Draws a polyline in steps of at most 4 units.
void strokePath(RasterBrushStroke &st, BitmapCanvas &c, const QVector<QPointF> &pts, quint32 seed = 1)
{
    st.setRandomSeed(seed);
    st.begin(c, sampleAt(pts[0].x(), pts[0].y()));
    qint64 t = 0;
    for (int i = 1; i < pts.size(); ++i) {
        const QPointF a = pts[i - 1], b = pts[i];
        const int n = std::max(1, int(std::ceil(QLineF(a, b).length() / 4.0)));
        for (int k = 1; k <= n; ++k) {
            const QPointF p = a + (b - a) * (double(k) / n);
            st.add(sampleAt(p.x(), p.y(), 1.0, t += 4));
        }
    }
    st.end();
}

void drawStroke(const BrushPreset &preset, BitmapCanvas &c, const QColor &col,
    const QVector<QPointF> &pts, quint32 seed = 1)
{
    RasterBrushStroke st(preset, col, 1.0);
    strokePath(st, c, pts, seed);
}

int alphaAt(const BitmapCanvas &c, int x, int y)
{
    return qAlpha(c.image().pixel(x, y));
}

int maxAlpha(const QImage &img)
{
    int m = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            m = std::max(m, qAlpha(img.pixel(x, y)));
    return m;
}

QImage noiseTile(int size, quint32 seed)
{
    QImage t(size, size, QImage::Format_Grayscale8);
    quint32 r = seed;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            r = r * 1664525u + 1013904223u;
            t.scanLine(y)[x] = uchar(r >> 24);
        }
    return t;
}

} // namespace

class TestBrushEngine : public QObject {
    Q_OBJECT

private slots:
    void opacityIsACeilingAndStrokesBuildUp()
    {
        BitmapCanvas c = makeCanvas(200, 200);
        const BrushPreset p = hardPen(16, 0.5);
        // A loop that crosses itself.
        drawStroke(p, c, Qt::black,
            { { 30, 100 }, { 170, 100 }, { 100, 30 }, { 100, 170 }, { 30, 100 } });
        const int a = maxAlpha(c.image());
        QVERIFY2(a <= 129 && a >= 120, qPrintable(QString::number(a)));
        QVERIFY(alphaAt(c, 100, 100) <= 129);
        // A second stroke builds on top.
        drawStroke(p, c, Qt::black, { { 30, 100 }, { 170, 100 } });
        QVERIFY(alphaAt(c, 60, 100) > 170);
    }

    void flowBuildsUpInsideTheCeiling()
    {
        BrushPreset p = hardPen(30, 1.0);
        p.flow = 0.2;
        p.spacing = 0.15;
        BitmapCanvas one = makeCanvas(100, 100);
        RasterBrushStroke s1(p, Qt::black, 1.0);
        s1.begin(one, sampleAt(50, 50));
        s1.end();
        BitmapCanvas many = makeCanvas(100, 100);
        drawStroke(p, many, Qt::black, { { 30, 50 }, { 70, 50 } });
        const int single = alphaAt(one, 50, 50);
        QVERIFY(single > 30 && single < 70);
        QVERIFY(alphaAt(many, 50, 50) > single + 50);
        QVERIFY(alphaAt(many, 50, 50) <= 255);
    }

    void eraseRemovesPaint()
    {
        BitmapCanvas c = makeCanvas(100, 100, QColor(255, 0, 0));
        BrushPreset e = hardPen(20);
        e.blend = BrushBlend::Erase;
        drawStroke(e, c, Qt::black, { { 20, 50 }, { 80, 50 } });
        QCOMPARE(alphaAt(c, 50, 50), 0);
        QCOMPARE(alphaAt(c, 50, 10), 255);
        // Half-opacity eraser leaves half.
        BitmapCanvas h = makeCanvas(100, 100, QColor(255, 0, 0));
        e.opacity = 0.5;
        drawStroke(e, h, Qt::black, { { 20, 50 }, { 80, 50 } });
        QVERIFY(std::abs(alphaAt(h, 50, 50) - 128) <= 2);
    }

    void behindKeepsExistingPixelsOnTop()
    {
        BitmapCanvas c = makeCanvas(100, 100);
        QPainter(&c.edit()).fillRect(QRect(0, 0, 50, 100), QColor(255, 0, 0));
        BrushPreset b = hardPen(30);
        b.blend = BrushBlend::Behind;
        drawStroke(b, c, QColor(0, 0, 255), { { 20, 50 }, { 80, 50 } });
        QCOMPARE(c.image().pixel(30, 50), qRgb(255, 0, 0)); // Red stays
        QCOMPARE(qAlpha(c.image().pixel(70, 50)), 255);
        QCOMPARE(qBlue(c.image().pixel(70, 50)), 255);
        QCOMPARE(qRed(c.image().pixel(70, 50)), 0);
    }

    void textureIsFixedToTheCanvas()
    {
        BrushPreset p = hardPen(20);
        p.spacing = 1.0;
        p.texture.image = noiseTile(64, 99);
        p.texture.strength = 1.0;
        BitmapCanvas a = makeCanvas(220, 100), b = makeCanvas(220, 100);
        drawStroke(p, a, Qt::black, { { 20, 50 }, { 200, 50 } });
        drawStroke(p, b, Qt::black, { { 60, 50 }, { 160, 50 } });
        // Grain is present (not a flat stroke) and identical in the overlap.
        double mean = 0;
        int n = 0, spread = 0;
        for (int y = 45; y <= 55; ++y)
            for (int x = 80; x <= 140; ++x) {
                const int va = alphaAt(a, x, y), vb = alphaAt(b, x, y);
                QVERIFY2(std::abs(va - vb) <= 3, qPrintable(QStringLiteral("%1,%2: %3 vs %4").arg(x).arg(y).arg(va).arg(vb)));
                mean += va;
                ++n;
                spread += va < 100 || va > 200;
            }
        QVERIFY(mean / n > 60 && mean / n < 220);
        QVERIFY(spread > n / 4);
        // Inverted grain paints where it was held back.
        BrushPreset inv = p;
        inv.texture.invert = true;
        BitmapCanvas c = makeCanvas(220, 100);
        drawStroke(inv, c, Qt::black, { { 60, 50 }, { 160, 50 } });
        int sum = 0;
        for (int x = 80; x <= 140; ++x)
            sum += alphaAt(c, x, 50) + alphaAt(a, x, 50);
        QVERIFY(std::abs(sum / 61 - 255) < 30); // Complementary within the dab interiors
    }

    void imageTipFollowsStrokeDirection()
    {
        BrushPreset p = hardPen(40);
        p.tip.shape = BrushTip::Shape::Image;
        QImage bar(40, 40, QImage::Format_Grayscale8);
        bar.fill(0);
        for (int y = 17; y < 23; ++y)
            for (int x = 0; x < 40; ++x)
                bar.scanLine(y)[x] = 255;
        p.tip.image = bar;
        p.tip.angleInput = PenInput::StrokeDirection;
        p.spacing = 2.0;
        auto covXY = [&](const QVector<QPointF> &pts, QPointF at) {
            BitmapCanvas c = makeCanvas(200, 200);
            drawStroke(p, c, Qt::black, pts);
            double sx = 0, sy = 0, sw = 0;
            for (int y = int(at.y()) - 25; y < int(at.y()) + 25; ++y)
                for (int x = int(at.x()) - 25; x < int(at.x()) + 25; ++x) {
                    const double a = alphaAt(c, x, y);
                    sx += a * x;
                    sy += a * y;
                    sw += a;
                }
            const double mx = sx / sw, my = sy / sw;
            double cxy = 0, cxx = 0, cyy = 0;
            for (int y = int(at.y()) - 25; y < int(at.y()) + 25; ++y)
                for (int x = int(at.x()) - 25; x < int(at.x()) + 25; ++x) {
                    const double a = alphaAt(c, x, y);
                    cxy += a * (x - mx) * (y - my);
                    cxx += a * (x - mx) * (x - mx);
                    cyy += a * (y - my) * (y - my);
                }
            return QVector3D(float(cxx / sw), float(cyy / sw), float(cxy / sw));
        };
        // Up-right (second dab at distance 80): bar leans up-right, covariance xy < 0.
        const QVector3D up = covXY({ { 30, 170 }, { 170, 30 } }, QPointF(30 + 56.6, 170 - 56.6));
        QVERIFY(up.z() < -20.0f);
        QVERIFY(up.x() > 40.0f);
        // Down-right: the other diagonal.
        const QVector3D down = covXY({ { 30, 30 }, { 170, 170 } }, QPointF(30 + 56.6, 30 + 56.6));
        QVERIFY(down.z() > 20.0f);
    }

    void deterministicWithSeed()
    {
        BrushPreset p = hardPen(24);
        p.scatter = 0.5;
        p.hueJitter = 0.2;
        p.valueJitter = 0.3;
        p.tip.angleJitter = 40;
        p.spacing = 0.3;
        BitmapCanvas a = makeCanvas(160, 80), b = makeCanvas(160, 80), c = makeCanvas(160, 80);
        const QVector<QPointF> path { { 20, 40 }, { 140, 40 } };
        drawStroke(p, a, QColor(200, 80, 40), path, 5);
        drawStroke(p, b, QColor(200, 80, 40), path, 5);
        drawStroke(p, c, QColor(200, 80, 40), path, 6);
        QVERIFY(a.image() == b.image());
        QVERIFY(a.image() != c.image());
    }

    void smudgeMovesColour()
    {
        BitmapCanvas c = makeCanvas(160, 80, QColor(0, 0, 255));
        QPainter(&c.edit()).fillRect(QRect(0, 0, 60, 80), QColor(255, 0, 0));
        BrushPreset s = hardPen(24);
        s.blend = BrushBlend::Smudge;
        s.mixing = 0.5;
        s.flow = 0.8;
        s.tip.hardness = 0.5;
        QCOMPARE(qRed(c.image().pixel(80, 40)), 0);
        drawStroke(s, c, Qt::black, { { 40, 40 }, { 120, 40 } });
        QVERIFY(qRed(c.image().pixel(80, 40)) > 60); // Red dragged into the blue
        QCOMPARE(qRed(c.image().pixel(150, 5)), 0); // Untouched
    }

    void blurSoftensAnEdge()
    {
        BitmapCanvas c = makeCanvas(120, 80, Qt::white);
        QPainter(&c.edit()).fillRect(QRect(0, 0, 60, 80), Qt::black);
        auto transitional = [&] {
            int n = 0;
            for (int x = 0; x < 120; ++x) {
                const int v = qRed(c.image().pixel(x, 40));
                n += v > 20 && v < 235;
            }
            return n;
        };
        QCOMPARE(transitional(), 0);
        BrushPreset b = hardPen(40);
        b.blend = BrushBlend::Blur;
        b.flow = 1.0;
        b.tip.hardness = 0.7;
        drawStroke(b, c, Qt::black, { { 30, 40 }, { 90, 40 } });
        QVERIFY(transitional() > 4);
        QCOMPARE(qRed(c.image().pixel(5, 40)), 0);
        QCOMPARE(qRed(c.image().pixel(115, 40)), 255);
    }

    void canvasGrowthMidStroke()
    {
        BitmapCanvas c = makeCanvas(64, 64);
        const BrushPreset p = hardPen(12, 0.5);
        drawStroke(p, c, Qt::black, { { 10, 32 }, { 300, 32 }, { 300, -80 }, { -100, -80 } });
        QVERIFY(c.width() > 64);
        int worst = 0;
        for (const QPointF pt : { QPointF(20, 32), QPointF(150, 32), QPointF(290, 32), QPointF(300, -40),
                 QPointF(100, -80), QPointF(-90, -80) }) {
            const QPoint px = c.toPixel(pt).toPoint();
            QVERIFY2(c.rect().contains(px), "inside");
            const int a = qAlpha(c.image().pixel(px));
            QVERIFY2(a > 100, qPrintable(QString("%1,%2 a=%3").arg(pt.x()).arg(pt.y()).arg(a)));
        }
        worst = maxAlpha(c.image());
        QVERIFY(worst <= 129);
    }

    void everyBuiltinPresetPaintsSomething()
    {
        for (const BrushPreset &preset : builtinBrushPresets()) {
            BitmapCanvas c = makeCanvas(260, 120, Qt::white);
            {
                QPainter p(&c.edit());
                for (int x = 0; x < 260; x += 24)
                    p.fillRect(QRect(x, 0, 12, 120), QColor(40, 90, 200));
            }
            const QImage before = c.image();
            BrushPreset pr = preset;
            pr.size = std::min(pr.size, 30.0);
            RasterBrushStroke st(pr, QColor(180, 30, 30), 1.0);
            strokePath(st, c, { { 20, 30 }, { 120, 80 }, { 240, 40 } });
            QVERIFY2(c.image() != before || c.size() != before.size(), qPrintable(preset.name));
            QVERIFY2(!st.takeChangedRect().isEmpty(), qPrintable(preset.name));
        }
    }

    void previewShowsEffectPresets()
    {
        for (const BrushPreset &preset : builtinBrushPresets()) {
            if (preset.blend != BrushBlend::Smudge && preset.blend != BrushBlend::Blur
                && preset.blend != BrushBlend::Erase)
                continue;
            const QImage img = renderBrushPreview(preset, QSize(160, 40), Qt::black, 1.0);
            QVERIFY2(qAlpha(img.pixel(2, 2)) > 0 || preset.blend == BrushBlend::Erase, qPrintable(preset.name));
            if (preset.blend == BrushBlend::Erase) { // Stroke cut through the filled strip
                int clear = 0;
                for (int y = 0; y < img.height(); ++y)
                    for (int x = 0; x < img.width(); ++x)
                        clear += qAlpha(img.pixel(x, y)) < 200;
                QVERIFY2(clear > 20 && qAlpha(img.pixel(2, 2)) > 0, qPrintable(preset.name));
            }
        }
    }

    void performance()
    {
        BrushPreset p = hardPen(100);
        p.tip.hardness = 0.6;
        p.spacing = 0.01 * 0 + 0.08;
        BrushPreset textured = p;
        textured.texture.image = noiseTile(128, 3);
        textured.texture.strength = 0.8;
        // 2000 dabs: path length = 2000 * (100 * 0.08).
        const double len = 2000 * 8.0;
        auto run = [&](const BrushPreset &preset) {
            BitmapCanvas c = makeCanvas(2048, 2048);
            RasterBrushStroke st(preset, Qt::black, 1.0);
            QElapsedTimer t;
            t.start();
            st.begin(c, sampleAt(60, 100));
            for (double d = 4; d <= len; d += 4)
                st.add(sampleAt(60 + std::fmod(d, 1900), 100 + 120 * std::floor(d / 1900) + 40 * std::sin(d / 90),
                    1.0, qint64(d)));
            st.end();
            return t.nsecsElapsed() / 1e6;
        };
        // Best of three: the minimum is robust against scheduler noise.
        double plain = 1e18, grain = 1e18;
        for (int i = 0; i < 3; ++i) {
            plain = std::min(plain, run(p));
            grain = std::min(grain, run(textured));
        }
        qInfo("2000 dabs of a 100px brush on 2048x2048: plain %.0f ms, textured %.0f ms", plain, grain);
        QVERIFY(grain < plain * 6 + 100);
        QVERIFY(grain < wptest::perfLimitMs(5000));
    }
};

QTEST_MAIN(TestBrushEngine)
#include "tst_brush_engine.moc"
