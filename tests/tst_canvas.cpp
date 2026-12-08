// Canvas rendering: the split caches (below / current / above) must show
// exactly what a full re-render shows, and edits on the current layer must
// not re-render the whole stage.

#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolSupport.h"

#include <QElapsedTimer>
#include <QTest>

using namespace wp;

namespace {

VectorStroke strokeAt(double y, ColorId color)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = 6;
    s.minWidth = 6;
    s.color = color;
    for (int i = 0; i < 24; ++i) {
        StrokePoint p;
        p.pos = QPointF(-600 + i * 50, y + ((i % 2) ? 20 : -20));
        s.points.push_back(p);
    }
    return s;
}

// A scene with `count` drawing layers, each with one stroke on frame 0.
void fill(Document &doc, int count)
{
    for (int i = 0; i < count; ++i) {
        Layer *l = doc.addLayer(LayerType::Drawing);
        doc.setCurrentLayer(l->uid);
        Drawing *d = doc.editableDrawing();
        d->layer(ArtLayer::Line)
            .strokes.push_back(strokeAt(-400 + (i % 80) * 10, doc.currentColor()));
    }
}

} // namespace

class TestCanvas : public QObject {
    Q_OBJECT

private slots:
    void splitCacheMatchesFullRender()
    {
        Document doc;
        fill(doc, 40);
        // Pick a layer in the middle as the current one.
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        doc.setCurrentLayer(layers[20]->uid);

        CanvasView canvas(&doc);
        canvas.resize(800, 500);
        (void)canvas.grab(); // first full render

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        edit.art().strokes.push_back(strokeAt(120, doc.currentColor()));
        edit.commit("stroke");

        const QImage partial = canvas.grab().toImage();
        canvas.invalidate();
        const QImage full = canvas.grab().toImage();
        QCOMPARE(partial, full);
    }

    void editingCurrentLayerIsFast()
    {
        Document doc;
        fill(doc, 600);
        const QVector<Layer *> layers = doc.scene().drawingLayers();
        doc.setCurrentLayer(layers[300]->uid);

        CanvasView canvas(&doc);
        canvas.resize(1280, 720);
        QElapsedTimer t;
        t.start();
        (void)canvas.grab();
        const qint64 fullMs = t.elapsed();

        DrawingEdit edit(&doc);
        QVERIFY(edit.begin());
        qint64 partialMs = 0;
        for (int i = 0; i < 10; ++i) {
            edit.art().strokes.push_back(strokeAt(-300 + i * 30, doc.currentColor()));
            edit.touch(); // what tools do while drawing
            t.restart();
            (void)canvas.grab();
            partialMs += t.elapsed();
        }
        edit.commit("strokes");
        partialMs /= 10;
        qInfo("600 layers: full render %lld ms, current-layer update %lld ms", fullMs, partialMs);
        // The current-layer update must be much cheaper than a full render.
        QVERIFY2(partialMs * 3 <= std::max<qint64>(fullMs, 9),
            qPrintable(QStringLiteral("partial %1 ms vs full %2 ms").arg(partialMs).arg(fullMs)));
    }
};

QTEST_MAIN(TestCanvas)
#include "tst_canvas.moc"
