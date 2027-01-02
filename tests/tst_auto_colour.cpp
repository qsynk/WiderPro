#include "TestSupport.h"

#include "agent/ArtOps.h"
#include "agent/Wpl.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "geom/StrokeGeometry.h"
#include "tools/inkpaint/AutoColour.h"

#include <QtTest>

using namespace wp;

// In-betweens take the colours of their keys (tools/inkpaint/AutoColour).
class TestAutoColour : public QObject {
    Q_OBJECT

    static QString run(Document &doc, const QString &script)
    {
        const auto r = agent::draw(doc, script, nullptr);
        return r.error ? r.text : QString();
    }
    static const Drawing *shown(const Document &doc, int frame)
    {
        const Layer *l = doc.currentLayer();
        return l->findDrawing(l->exposure.value(frame));
    }

private slots:
    // A square that flies across the page: where it is in the in-between, the keys
    // have nothing. The paint goes with the lines.
    void paintFollowsTheLines()
    {
        Document doc;
        QCOMPARE(run(doc, QStringLiteral(R"(ly+ Box vec
sz 6
col #222222
fr 1
P 200 300 320 300 320 400 200 400 200 300
P 200 500 320 500 320 600 200 600 200 500
fr 2
P 400 300 520 300 520 400 400 400 400 300
P 400 500 520 500 520 600 400 600 400 500
fr 3
P 600 300 720 300 720 400 600 400 600 300
P 600 500 720 500 720 600 600 600 600 500
art colour
col #e06040
fr 1
R 205 305 110 90
fr 3
R 605 305 110 90
col #3060c0
fr 1
R 205 505 110 90
fr 3
R 605 505 110 90)")), QString());
        doc.setDrawingMark(doc.currentLayerUid(), doc.currentLayer()->exposure.value(1), DrawingMark::InBetween);
        const auto r = autocolour::autoColour(doc, fillops::ApplyTo::AllDrawings);
        QVERIFY2(r.applied, qPrintable(r.message + r.notes.join(' ')));
        QCOMPARE(r.filled, 2);
        const auto &fills = shown(doc, 1)->layer(ArtLayer::Colour).fills;
        QCOMPARE(fills.size(), 2);
        const Scene &s = doc.scene();
        for (const FillRegion &f : fills) {
            const double y = (f.path.boundingRect().center().y() / s.height + 0.5) * 1000;
            const QColor c = s.palettes.colorOf(f.color);
            QVERIFY2(y < 450 ? c == QColor("#e06040") : c == QColor("#3060c0"),
                qPrintable(QString("%1 %2").arg(y).arg(c.name())));
        }
    }

    // The same with painted lines.
    void paintedLinesAsWell()
    {
        Document doc;
        QCOMPARE(run(doc, QStringLiteral(R"(ly+ Box ras
sz 6
col #222222
fr 1
P 200 300 320 300 320 400 200 400 200 300
fr 2
P 400 300 520 300 520 400 400 400 400 300
fr 3
P 600 300 720 300 720 400 600 400 600 300
art colour
col #e06040
fr 1
R 205 305 110 90
fr 3
R 605 305 110 90)")), QString());
        doc.setDrawingMark(doc.currentLayerUid(), doc.currentLayer()->exposure.value(1), DrawingMark::InBetween);
        const auto r = autocolour::autoColour(doc, fillops::ApplyTo::AllDrawings);
        QVERIFY2(r.applied, qPrintable(r.message + r.notes.join(' ')));
        QCOMPARE(r.filled, 1);
    }

    // By a connected app: levels of a drawing, colours, and lines in the colour
    // beside them.
    void byAConnectedApp()
    {
        Document doc;
        QCOMPARE(run(doc, QStringLiteral(R"(ly+ Box vec
sz 6
col #222222
fr 1
P 200 300 320 300 320 400 200 400 200 300
fr 2
P 240 300 360 300 360 400 240 400 240 300
fr 3
P 280 300 400 300 400 400 280 400 280 300
art color
col #e06040
fr 1
R 205 305 110 90
fr 3
R 285 305 110 90)")), QString());
        QCOMPARE(shown(doc, 0)->layer(ArtLayer::Line).strokes.size(), 1);
        QCOMPARE(shown(doc, 0)->layer(ArtLayer::Colour).fills.size(), 1);
        doc.setDrawingMark(doc.currentLayerUid(), doc.currentLayer()->exposure.value(1), DrawingMark::InBetween);
        QCOMPARE(run(doc, QStringLiteral("fr 2\nautocolour\nautolines all ink")), QString());
        QCOMPARE(shown(doc, 1)->layer(ArtLayer::Colour).fills.size(), 1);
        for (int f = 0; f < 3; ++f)
            QCOMPARE(doc.scene().palettes.colorOf(shown(doc, f)->layer(ArtLayer::Line).strokes.first().color),
                QColor("#e06040"));
        QVERIFY(run(doc, QStringLiteral("art paint\nP 1 1 2 2")).contains(QLatin1String("line|colour|over|under")));
    }

    // A line swings out between its points, and its box says so.
    void boxesIncludeTheCurve()
    {
        VectorStroke s;
        for (const QPointF &p : { QPointF(0, 0), QPointF(100, 0), QPointF(100, 100), QPointF(0, 100), QPointF(0, 0) }) {
            StrokePoint q;
            q.pos = p;
            s.points << q;
        }
        for (const bool closed : { false, true }) {
            s.closed = closed;
            const QRectF drawn = geom::centerlinePath(s.points, closed, true).boundingRect();
            const QRectF box = s.bounds();
            const double r = std::max(0.5, s.width * 0.5);
            QVERIFY(drawn.width() > 110);
            QVERIFY2(std::abs(box.left() + r - drawn.left()) < 0.01 && std::abs(box.right() - r - drawn.right()) < 0.01
                    && std::abs(box.top() + r - drawn.top()) < 0.01 && std::abs(box.bottom() - r - drawn.bottom()) < 0.01,
                qPrintable(QString("%1 %2").arg(box.width()).arg(drawn.width())));
        }
        s.smooth = false;
        QCOMPARE(s.bounds().width(), 100 + 2 * std::max(0.5, s.width * 0.5));
    }
};

QTEST_MAIN(TestAutoColour)
#include "tst_auto_colour.moc"
