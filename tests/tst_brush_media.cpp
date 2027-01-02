// Watercolour edges (G26), ribbon brushes that run along the stroke (G27) and
// how paint builds up within a stroke (G169).
#include "core/BrushLibrary.h"
#include "render/brush/RasterBrushStroke.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QtTest>

using namespace wp;

namespace {

BitmapCanvas blank(int w = 400, int h = 200)
{
    BitmapCanvas c;
    c.setImage(QImage(w, h, QImage::Format_ARGB32_Premultiplied));
    c.edit().fill(Qt::transparent);
    return c;
}

PenSample at(double x, double y)
{
    PenSample s;
    s.pos = QPointF(x, y);
    return s;
}

BrushPreset plain(double size)
{
    BrushPreset p = BrushPreset::defaultPen();
    p.size = size;
    p.sizeDynamic = {};
    p.opacityDynamic = {};
    p.flowDynamic = {};
    p.tip.hardness = 1;
    p.spacing = 0.05;
    return p;
}

void stroke(BitmapCanvas &c, const BrushPreset &p, std::initializer_list<QPointF> way,
    const QColor &colour = QColor(40, 110, 200))
{
    RasterBrushStroke s(p, colour, 1.0);
    s.setRandomSeed(7);
    auto it = way.begin();
    s.begin(c, at(it->x(), it->y()));
    for (++it; it != way.end(); ++it)
        s.add(at(it->x(), it->y()));
    s.end();
}

// A picture that covers the middle half of its height, dark for the first
// quarter of its width.
QImage bars()
{
    QImage img(64, 32, QImage::Format_Grayscale8);
    img.fill(0);
    QPainter p(&img);
    p.fillRect(16, 8, 48, 16, Qt::white);
    return img;
}

} // namespace

class tst_BrushMedia : public QObject {
    Q_OBJECT

private slots:
    void aWetEdgeIsDenserAtTheRim()
    {
        BrushPreset p = plain(60);
        p.opacity = 0.5;
        BitmapCanvas flat = blank(), wet = blank();
        stroke(flat, p, { { 60, 100 }, { 340, 100 } });
        p.wetEdge = 0.8;
        p.wetEdgeWidth = 8;
        stroke(wet, p, { { 60, 100 }, { 340, 100 } });
        const auto alpha = [](const BitmapCanvas &c, int x, int y) {
            return qAlpha(c.image().pixel(x, y));
        };
        // The middle stays, the rim gets denser and darker.
        QCOMPARE(alpha(wet, 200, 100), alpha(flat, 200, 100));
        QVERIFY(alpha(wet, 200, 72) > alpha(flat, 200, 72) + 20);
        QVERIFY(qBlue(wet.image().pixelColor(200, 72).rgba()) < qBlue(flat.image().pixelColor(200, 72).rgba()));
        // Nothing outside what was painted.
        QCOMPARE(alpha(wet, 200, 60), 0);
    }

    void aRibbonRunsOnWithoutBreaksOrOverlaps()
    {
        BrushPreset p = plain(32);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = bars();
        p.tip.ribbon = true;
        BitmapCanvas c = blank();
        stroke(c, p, { { 20, 100 }, { 110, 100 }, { 111, 100 }, { 380, 100 } });
        // One picture is 64 px long at size 32: dark for 16, then 48 of bar.
        int painted = 0, empty = 0;
        for (int x = 90; x < 346; ++x) {
            const int a = qAlpha(c.image().pixel(x, 100));
            painted += a > 240;
            empty += a < 15;
        }
        QVERIFY2(painted > 180 && painted < 200, qPrintable(QString::number(painted)));
        QVERIFY2(empty > 52 && empty < 72, qPrintable(QString::number(empty)));
        // Across: half the width of the brush.
        QCOMPARE(qAlpha(c.image().pixel(20 + 64 + 40, 85)), 0);
        QVERIFY(qAlpha(c.image().pixel(20 + 64 + 40, 94)) > 240);
        // It runs to where the pen stopped.
        QVERIFY(qAlpha(c.image().pixel(377, 100)) > 200 || qAlpha(c.image().pixel(345, 100)) > 200);
    }

    void aRibbonFollowsABend()
    {
        BrushPreset p = plain(24);
        p.tip.shape = BrushTip::Shape::Image;
        QImage solid(16, 16, QImage::Format_Grayscale8);
        solid.fill(255);
        p.tip.image = solid;
        p.tip.ribbon = true;
        p.opacity = 0.5;
        BitmapCanvas c = blank(300, 300);
        RasterBrushStroke s(p, Qt::black, 1.0);
        s.begin(c, at(150 + 100, 150));
        for (int i = 1; i <= 90; ++i) {
            const double a = i * 3.14159265 / 180;
            s.add(at(150 + 100 * std::cos(a), 150 + 100 * std::sin(a)));
        }
        s.end();
        // Every place along the arc is painted, and evenly: no seams.
        for (int i = 5; i <= 85; ++i) {
            const double a = i * 3.14159265 / 180;
            const int alpha = qAlpha(c.image().pixel(int(150 + 100 * std::cos(a)), int(150 + 100 * std::sin(a))));
            QVERIFY2(alpha >= 125 && alpha <= 130, qPrintable(QStringLiteral("%1 at %2").arg(alpha).arg(i)));
        }
    }

    void paintCanBuildOnItself()
    {
        BrushPreset p = plain(40);
        p.opacity = 0.4;
        const std::initializer_list<QPointF> there_and_back { { 60, 100 }, { 300, 100 }, { 60, 101 } };
        BitmapCanvas glaze = blank(), pile = blank(), strong = blank();
        stroke(glaze, p, there_and_back);
        p.build = BrushPreset::Build::BuildUp;
        stroke(pile, p, there_and_back);
        QVERIFY(qAlpha(glaze.image().pixel(180, 100)) <= 103);
        QVERIFY(qAlpha(pile.image().pixel(180, 100)) > 180);
        p.build = BrushPreset::Build::StrongGlaze;
        p.flow = 0.1;
        p.spacing = 1.0;
        stroke(strong, p, { { 60, 100 }, { 300, 100 } });
        p.build = BrushPreset::Build::Glaze;
        BitmapCanvas weak = blank();
        stroke(weak, p, { { 60, 100 }, { 300, 100 } });
        QVERIFY(qAlpha(strong.image().pixel(100, 100)) > qAlpha(weak.image().pixel(100, 100)) * 2);
    }

    void theNewSettingsAreKept()
    {
        BrushPreset p = plain(10);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = bars();
        p.tip.ribbon = true;
        p.wetEdge = 0.4;
        p.wetEdgeWidth = 9;
        p.build = BrushPreset::Build::BuildUp;
        const auto back = BrushPreset::fromJson(p.toJson());
        QVERIFY(back);
        QVERIFY(back->tip.ribbon);
        QCOMPARE(back->wetEdge, 0.4);
        QCOMPARE(back->wetEdgeWidth, 9.0);
        QCOMPARE(back->build, BrushPreset::Build::BuildUp);
    }

    // Not a check: what a long stroke costs, and its pen-up.
    void cost()
    {
        for (const double wet : { 0.0, 0.6 }) {
            BrushPreset p = plain(60);
            p.spacing = 0.06;
            p.wetEdge = wet;
            p.wetEdgeWidth = 8;
            BitmapCanvas c = blank(1920, 1080);
            RasterBrushStroke s(p, Qt::blue, 1.0);
            QElapsedTimer t;
            t.start();
            s.begin(c, at(50, 100));
            for (int i = 1; i <= 600; ++i)
                s.add(at(50 + i * 3, 540 + 400 * std::sin(i / 60.0)));
            const double drawing = t.nsecsElapsed() / 1e6;
            t.restart();
            s.end();
            qInfo("wet edge %.1f: %d samples %.1f ms, pen up %.1f ms", wet, 600, drawing,
                t.nsecsElapsed() / 1e6);
        }
        BrushPreset p = plain(60);
        p.tip.shape = BrushTip::Shape::Image;
        p.tip.image = bars();
        p.tip.ribbon = true;
        BitmapCanvas c = blank(1920, 1080);
        RasterBrushStroke s(p, Qt::blue, 1.0);
        QElapsedTimer t;
        t.start();
        s.begin(c, at(50, 100));
        double worst = 0;
        for (int i = 1; i <= 600; ++i) {
            QElapsedTimer one;
            one.start();
            s.add(at(50 + i * 3, 540 + 400 * std::sin(i / 60.0)));
            worst = std::max(worst, one.nsecsElapsed() / 1e6);
        }
        s.end();
        qInfo("ribbon 60 px: 600 samples %.1f ms, slowest %.2f ms", t.nsecsElapsed() / 1e6, worst);
    }
};

QTEST_MAIN(tst_BrushMedia)
#include "tst_brush_media.moc"
