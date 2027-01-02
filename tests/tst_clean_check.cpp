#include "agent/Mcp.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/cleanup/CleanCheckPanel.h"
#include "tools/inkpaint/CleanCheck.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QListWidget>
#include <QPainter>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using cleancheck::Kind;

namespace {

VectorStroke line(std::initializer_list<QPointF> points, double width = 6)
{
    VectorStroke s;
    s.uid = newUid();
    s.color = freeColor(Qt::black);
    s.width = float(width);
    s.minWidth = float(width);
    s.smooth = false;
    for (const QPointF &p : points)
        s.points << StrokePoint { p };
    return s;
}

// A square outline with a gap at the top, a speck, and a crossing that overshoots.
Drawing messy(const QString &name)
{
    Drawing d;
    d.name = name;
    auto &strokes = d.layer(ArtLayer::Line).strokes;
    strokes << line({ { 0, 0 }, { -100, 0 }, { -100, 200 }, { 100, 200 }, { 100, 0 }, { 16, 0 } });
    strokes << line({ { 300, 300 }, { 302, 301 } }, 3);
    // A long straight side that ends short of one and meets another: still a gap.
    strokes << line({ { 400, 0 }, { 700, 0 } }) << line({ { 400, 14 }, { 400, 300 } })
            << line({ { 400, 300 }, { 700, 300 } });
    strokes << line({ { -300, 0 }, { -200, 0 } }) << line({ { -208, -40 }, { -208, 40 } });
    return d;
}

void setUp(Document &doc, const Drawing &d)
{
    doc.resetScene(Scene::createDefault());
    Layer *l = doc.currentLayer();
    const QString name = doc.createDrawing(l->uid, 0);
    Drawing copy = d;
    copy.name = name;
    doc.setDrawing(l->uid, copy, "set up");
}

int count(const QVector<cleancheck::Finding> &f, Kind kind)
{
    return int(std::count_if(f.cbegin(), f.cend(), [kind](const auto &x) { return x.kind == kind; }));
}

} // namespace

class TestCleanCheck : public QObject {
    Q_OBJECT
private slots:
    void findsVectorGapsAndSpecksAndRepairsThem()
    {
        Document doc;
        setUp(doc, messy("1"));
        const cleancheck::Settings settings;
        auto found = cleancheck::check(doc.scene(), settings);
        // The gap of the square (10 units of paper), not the overshoot.
        QCOMPARE(count(found, Kind::Gap), 2);
        QCOMPARE(count(found, Kind::Speck), 1);
        const int steps = doc.undoStack()->index();
        QCOMPARE(cleancheck::repair(doc, found), 3);
        QCOMPARE(doc.undoStack()->index(), steps + 1);
        QVERIFY(cleancheck::check(doc.scene(), settings).isEmpty());
        // Invisible: nothing new is drawn.
        const auto &strokes = doc.currentDrawing()->layer(ArtLayer::Line).strokes;
        QCOMPARE(strokes.size(), 8);
        QCOMPARE(strokes.last().type, StrokeType::Invisible);
    }

    void findsPinholesAndPaintsThemButLeavesBigAreas()
    {
        Drawing d;
        auto &bitmap = d.layer(ArtLayer::Colour).bitmap;
        bitmap.setImage(QImage(300, 200, QImage::Format_ARGB32_Premultiplied));
        bitmap.edit().fill(0);
        {
            QPainter p(&bitmap.edit());
            p.fillRect(20, 20, 120, 120, QColor(200, 40, 40));
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(60, 60, 5, 5, Qt::transparent); // A pinhole
            p.fillRect(80, 80, 40, 40, Qt::transparent); // Meant, maybe
        }
        Document doc;
        setUp(doc, d);
        auto found = cleancheck::check(doc.scene(), {});
        QCOMPARE(count(found, Kind::Hole), 2);
        QCOMPARE(cleancheck::repair(doc, found), 1);
        const BitmapCanvas &now = doc.currentDrawing()->layer(ArtLayer::Colour).bitmap;
        QCOMPARE(now.image().pixelColor(62, 62), QColor(200, 40, 40));
        QCOMPARE(now.image().pixelColor(90, 90).alpha(), 0);
        QCOMPARE(cleancheck::check(doc.scene(), {}).size(), 1);
    }

    void findsGapsAndSpecksInPaintedLines()
    {
        Drawing d;
        auto &bitmap = d.layer(ArtLayer::Line).bitmap;
        bitmap.setImage(QImage(300, 300, QImage::Format_ARGB32_Premultiplied));
        bitmap.edit().fill(0);
        {
            QPainter p(&bitmap.edit());
            p.setPen(QPen(Qt::black, 5, Qt::SolidLine, Qt::RoundCap));
            p.drawPolyline(QPolygon({ { 150, 40 }, { 40, 40 }, { 40, 240 }, { 240, 240 }, { 240, 40 }, { 164, 40 } }));
            p.fillRect(280, 280, 3, 3, Qt::black);
        }
        Document doc;
        setUp(doc, d);
        const auto found = cleancheck::check(doc.scene(), {});
        QCOMPARE(count(found, Kind::Gap), 1);
        QCOMPARE(count(found, Kind::Speck), 1);
        for (const auto &f : found)
            if (f.kind == Kind::Gap) {
                QVERIFY(!f.safe); // Painted lines are closed by hand
                QVERIFY(f.box.intersects(QRectF(150, 30, 14, 20)));
            }
        QCOMPARE(cleancheck::repair(doc, found), 1);
        QCOMPARE(cleancheck::check(doc.scene(), {}).size(), 1);
    }

    void panelGoesThroughTheQueue()
    {
        Document doc;
        setUp(doc, messy("1"));
        CleanCheckPanel panel(AppContext { &doc });
        panel.resize(260, 600);
        panel.start();
        QTRY_VERIFY(!panel.isChecking());
        QCOMPARE(panel.list()->count(), 3);
        doc.setCurrentFrame(5);
        panel.step(1);
        QCOMPARE(doc.currentFrame(), 0);
        QCOMPARE(panel.list()->currentRow(), 0);
        panel.repairCurrent();
        QCOMPARE(panel.list()->count(), 2);
        panel.repairAll();
        QCOMPARE(panel.list()->count(), 0);
        // Another project empties the queue.
        panel.start();
        panel.finish();
        doc.resetScene(Scene::createDefault());
        QVERIFY(panel.findings().isEmpty());
    }

    void connectedAppsListAndRepair()
    {
        Document doc;
        setUp(doc, messy("1"));
        agent::McpSession session(AppContext { &doc });
        const auto run = [&](const QString &line) {
            return session.call("wp_do", { { "script", line } })["content"].toArray().first().toObject()["text"].toString();
        };
        session.call("wp_get", { { "what", "scene" } });
        const QString list = run("cleanup");
        QVERIFY2(list.startsWith("3 places") && list.contains("gap") && list.contains("speck"), qPrintable(list));
        QVERIFY(run("cleanup gap=3").startsWith("1 places"));
        const QString fixed = run("cleanup fix");
        QVERIFY2(fixed.startsWith("ok 3 repaired, 0 left"), qPrintable(fixed));
        QVERIFY(run("cleanup gap=x").startsWith("cleanup"));
    }
};

QTEST_MAIN(TestCleanCheck)
#include "tst_clean_check.moc"
