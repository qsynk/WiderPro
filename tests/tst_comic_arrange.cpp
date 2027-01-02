#include "app/CommandRegistry.h"
#include "comic/Arrange.h"
#include "comic/Panels.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"

#include <QPainter>
#include <QTest>
#include <QUndoStack>

using namespace wp;
using namespace wp::comic;

namespace {

void prepare(Document &doc)
{
    doc.setSceneSettings(400, 200, 24, 4, Qt::white);
    doc.undoStack()->clear();
}

// A new layer with a black square (stage coordinates) on every frame.
Uid square(Document &doc, const QRect &at)
{
    Layer *l = doc.addLayer(LayerType::Drawing);
    const Uid uid = l->uid;
    Drawing d;
    d.name = "1";
    BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
    bc.setImage(QImage(at.size(), QImage::Format_ARGB32_Premultiplied));
    bc.edit().fill(Qt::black);
    bc.origin = at.topLeft();
    doc.setDrawing(uid, d, "Square");
    doc.exposeDrawing(uid, 0, 3, "1");
    return uid;
}

bool black(const QImage &img, int x, int y) { return qGray(img.pixel(x, y)) < 60; }

} // namespace

class TestComicArrange : public QObject {
    Q_OBJECT
private slots:
    void layersAlignAndSpreadEvenly()
    {
        Document doc;
        prepare(doc);
        const Uid a = square(doc, { -180, -80, 20, 20 }), b = square(doc, { -40, -10, 40, 40 }),
                  c = square(doc, { 150, 40, 20, 20 });
        QVERIFY(align(doc, { a, b, c }, Align::Top));
        for (Uid uid : { a, b, c })
            QCOMPARE(contentBounds(doc, *doc.layer(uid)).top(), -80.0);
        doc.undoStack()->undo();
        QCOMPARE(contentBounds(doc, *doc.layer(b)).top(), -10.0);
        QVERIFY(distribute(doc, { c, a, b }, true));
        const QRectF left = contentBounds(doc, *doc.layer(a)), mid = contentBounds(doc, *doc.layer(b)),
                     right = contentBounds(doc, *doc.layer(c));
        QCOMPARE(left.left(), -180.0);
        QCOMPARE(right.right(), 170.0);
        QCOMPARE(mid.left() - left.right(), right.left() - mid.right());
        // One alone goes to the middle of the canvas.
        QVERIFY(align(doc, { a }, Align::Centre));
        QCOMPARE(contentBounds(doc, *doc.layer(a)).center().x(), 0.0);
    }

    void turningTheCanvasTurnsThePicture_data()
    {
        QTest::addColumn<int>("turn");
        QTest::newRow("right") << int(Turn::Right);
        QTest::newRow("left") << int(Turn::Left);
        QTest::newRow("half") << int(Turn::Half);
        QTest::newRow("across") << int(Turn::MirrorAcross);
        QTest::newRow("down") << int(Turn::MirrorDown);
    }
    void turningTheCanvasTurnsThePicture()
    {
        QFETCH(int, turn);
        Document doc;
        prepare(doc);
        const Uid moved = square(doc, { -190, -90, 60, 30 });
        doc.setChannelValue(moved, Channel::PosX, 0, 25);
        applyLayout(doc, "one", QRectF(20, -80, 150, 120), {}, Frame());
        const QImage before = Renderer::renderFrame(doc.scene(), 0);
        turnCanvas(doc, Turn(turn));
        const QImage after = Renderer::renderFrame(doc.scene(), 0);
        QImage wanted;
        switch (Turn(turn)) {
        case Turn::Right:
            wanted = before.transformed(QTransform().rotate(90));
            break;
        case Turn::Left:
            wanted = before.transformed(QTransform().rotate(-90));
            break;
        case Turn::Half:
            wanted = before.mirrored(true, true);
            break;
        case Turn::MirrorAcross:
            wanted = before.mirrored(true, false);
            break;
        case Turn::MirrorDown:
            wanted = before.mirrored(false, true);
            break;
        }
        QCOMPARE(after.size(), wanted.size());
        int differ = 0;
        for (int y = 0; y < after.height(); ++y)
            for (int x = 0; x < after.width(); ++x)
                differ += std::abs(qGray(after.pixel(x, y)) - qGray(wanted.pixel(x, y))) > 60;
        QVERIFY2(differ < 20, qPrintable(QString::number(differ)));
        // The panel's frame went with it.
        const auto p = panels(doc);
        QCOMPARE(p.size(), 1);
        QVERIFY(area(p[0].frame.corners) > 0);
        doc.undoStack()->undo();
        QCOMPARE(Renderer::renderFrame(doc.scene(), 0), before);
    }

    void onlyTheSelectionStays()
    {
        Document doc;
        prepare(doc);
        square(doc, { -150, -50, 100, 100 });
        square(doc, { 50, -50, 100, 100 });
        QPainterPath half;
        half.addRect(-200, -100, 100, 200);
        doc.setSelection(SelectionMask::fromPath(half), "Select");
        QCOMPARE(deleteOutsideSelection(doc), 2);
        const QImage img = Renderer::renderFrame(doc.scene(), 0);
        QVERIFY(black(img, 60, 100));
        QVERIFY(!black(img, 120, 100));
        QVERIFY(!black(img, 300, 100));
    }

    void drawingsGoToLayersAndBack()
    {
        Document doc;
        prepare(doc);
        const Uid layer = square(doc, { -150, -50, 50, 50 });
        const QString second = doc.createDrawing(layer, 2);
        Drawing d = *doc.layer(layer)->findDrawing(second);
        BitmapCanvas &bc = d.layer(ArtLayer::Line).bitmap;
        bc.setImage(QImage(50, 50, QImage::Format_ARGB32_Premultiplied));
        bc.edit().fill(Qt::black);
        bc.origin = { 80, 0 };
        doc.setDrawing(layer, d, "Square");
        doc.exposeDrawing(layer, 2, 3, second);
        QVector<QImage> before;
        for (int f = 0; f < 4; ++f)
            before << Renderer::renderFrame(doc.scene(), f);
        const Uid folder = drawingsToLayers(doc, layer);
        QVERIFY(folder);
        QCOMPARE(doc.layer(folder)->children.size(), size_t(2));
        for (int f = 0; f < 4; ++f)
            QCOMPARE(Renderer::renderFrame(doc.scene(), f), before[f]);
        const Uid one = layersToDrawings(doc, folder);
        QVERIFY(one);
        QCOMPARE(doc.layer(one)->drawings.size(), size_t(2));
        for (int f = 0; f < 4; ++f)
            QCOMPARE(Renderer::renderFrame(doc.scene(), f), before[f]);
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QVERIFY(doc.layer(layer));
    }
};

QTEST_MAIN(TestComicArrange)
#include "tst_comic_arrange.moc"
