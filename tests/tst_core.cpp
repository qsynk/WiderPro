#include "core/Document.h"
#include "geom/FillAlgorithm.h"
#include "geom/StrokeGeometry.h"
#include "io/ProjectIO.h"
#include "render/Renderer.h"

#include <QTemporaryDir>
#include <QTest>

using namespace wp;

namespace {

VectorStroke lineStroke(const QVector<QPointF> &pts, float width, ColorId color)
{
    VectorStroke s;
    s.uid = newUid();
    s.type = StrokeType::Pencil;
    s.width = width;
    s.minWidth = width;
    s.color = color;
    for (const QPointF &p : pts) {
        StrokePoint sp;
        sp.pos = p;
        s.points.push_back(sp);
    }
    return s;
}

} // namespace

class TestCore : public QObject {
    Q_OBJECT

private slots:
    // The round ends of a line with pressure had a white notch: they were turned
    // the other way round than its body.
    void endsOfPressureLinesAreSolid()
    {
        for (const QPointF &way : { QPointF(100, 0), QPointF(0, 100), QPointF(-70, 70), QPointF(-90, -30) }) {
            VectorStroke s;
            s.width = 20;
            s.points = { { QPointF(0, 0), 0.8f }, { way * 0.5, 1.0f }, { way, 0.7f } };
            const QPainterPath path = geom::strokeOutline(s);
            const double length = std::hypot(way.x(), way.y());
            const QPointF along = way / length, across(-along.y(), along.x());
            for (double t = -5; t <= length + 4; t += 0.5)
                for (const double u : { -5.0, -2.0, 0.0, 2.0, 5.0 })
                    QVERIFY2(path.contains(along * t + across * u),
                        qPrintable(QStringLiteral("hole at %1, %2").arg(t).arg(u)));
        }
    }

    void uniqueLayerNamesFillGaps()
    {
        Document doc;
        Scene &scene = doc.scene();
        auto add = [&](const QString &name) { doc.addLayer(LayerType::Drawing)->name = name; };
        const QString fresh = QStringLiteral("Brand new");
        QCOMPARE(scene.uniqueLayerName(fresh), fresh);
        add(QStringLiteral("Cel"));
        QCOMPARE(scene.uniqueLayerName(QStringLiteral("Cel")), QStringLiteral("Cel 2"));
        add(QStringLiteral("Cel 2"));
        add(QStringLiteral("Cel 4"));
        add(QStringLiteral("Cel 03")); // Not "Cel 3"
        add(QStringLiteral("Cel 3b"));
        add(QStringLiteral("Cel  5"));
        QCOMPARE(scene.uniqueLayerName(QStringLiteral("Cel")), QStringLiteral("Cel 3"));
        add(QStringLiteral("Cel 3"));
        QCOMPARE(scene.uniqueLayerName(QStringLiteral("Cel")), QStringLiteral("Cel 5"));
        // "Cel 2" itself as a base
        QCOMPARE(scene.uniqueLayerName(QStringLiteral("Cel 2")), QStringLiteral("Cel 2 2"));
    }

    void changeGenerationsAreScoped()
    {
        Document doc;
        Layer *a = doc.addLayer(LayerType::Drawing);
        Layer *b = doc.addLayer(LayerType::Drawing);
        const quint64 a0 = doc.layerGeneration(a->uid);
        const quint64 b0 = doc.layerGeneration(b->uid);

        doc.notifyDrawingChanged(a->uid, QStringLiteral("1"));
        QVERIFY(doc.layerGeneration(a->uid) > a0);
        QCOMPARE(doc.layerGeneration(b->uid), b0);

        const quint64 a1 = doc.layerGeneration(a->uid);
        doc.notifyExposureChanged(b->uid);
        QCOMPARE(doc.layerGeneration(a->uid), a1);
        QVERIFY(doc.layerGeneration(b->uid) > b0);

        doc.notifyPaletteChanged(); // Unscoped: every layer is newer
        QVERIFY(doc.layerGeneration(a->uid) > a1);
        QVERIFY(doc.sceneGeneration() >= doc.layerGeneration(b->uid));

        // A new scene never reuses a generation of the old one.
        const quint64 before = doc.layerGeneration(a->uid);
        doc.resetScene(Scene::createDefault());
        QVERIFY(doc.sceneGeneration() > before);
        Document other;
        QVERIFY(other.sceneGeneration() != doc.sceneGeneration());
    }

    void findLayerSearchesNestedLayers()
    {
        Document doc;
        Layer *group = doc.addLayer(LayerType::Group);
        Layer *inner = doc.addLayer(LayerType::Group, {}, group->uid);
        Layer *leaf = doc.addLayer(LayerType::Drawing, {}, inner->uid);
        QCOMPARE(doc.scene().findLayer(leaf->uid), leaf);
        QCOMPARE(doc.scene().findLayer(inner->uid), inner);
        QCOMPARE(doc.scene().findLayer(0), nullptr);
        QCOMPARE(doc.scene().findLayer(leaf->uid + 987654321ULL), nullptr);
    }

    void animatedValueInterpolation()
    {
        AnimatedValue v(5);
        QCOMPARE(v.valueAt(10), 5.0);
        v.setKey(0, 0);
        v.setKey(10, 100);
        v.setInterpolation(0, Interpolation::Linear);
        QCOMPARE(v.valueAt(5), 50.0);
        v.setInterpolation(0, Interpolation::Constant);
        QCOMPARE(v.valueAt(9), 0.0);
        QCOMPARE(v.valueAt(10), 100.0);
        v.setInterpolation(0, Interpolation::Smooth);
        const double mid = v.valueAt(5);
        QVERIFY(qAbs(mid - 50.0) < 1.0); // Symmetric ease: middle stays near 50
        QVERIFY(v.valueAt(1) < 10.0); // Eases in slowly
        QCOMPARE(v.valueAt(-5), 0.0);
        QCOMPARE(v.valueAt(50), 100.0);
    }

    void exposureOperations()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        QVERIFY(l && l->isDrawingLayer());
        const QString a = doc.createDrawing(l->uid, 0);
        QCOMPARE(l->drawingNameAt(0), a);
        doc.extendExposure(l->uid, 3);
        QCOMPARE(l->exposureLength(2), 4);
        const QString b = doc.createDrawing(l->uid, 4);
        QVERIFY(a != b);
        doc.increaseExposure(l->uid, 0);
        QCOMPARE(l->exposureLength(0), 5);
        QCOMPARE(l->drawingNameAt(5), b);
        doc.decreaseExposure(l->uid, 0);
        QCOMPARE(l->drawingNameAt(4), b);
        doc.undoStack()->undo();
        QCOMPARE(l->drawingNameAt(5), b);
        doc.undoStack()->redo();
        QCOMPARE(l->drawingNameAt(4), b);
        doc.setExposureStep(l->uid, 0, 9, 2);
        QCOMPARE(l->drawingNameAt(0), a);
        QCOMPARE(l->drawingNameAt(1), a);
        QCOMPARE(l->drawingNameAt(2), b);
        QCOMPARE(l->drawingNameAt(4), QString());
    }

    void layerUndoRedo()
    {
        Document doc;
        const int before = int(doc.scene().layersInOrder().size());
        Layer *peg = doc.addLayer(LayerType::Peg);
        QVERIFY(peg);
        Layer *child = doc.addLayer(LayerType::Drawing);
        doc.moveLayer(child->uid, peg->uid, 0);
        QCOMPARE(child->parent, peg);
        QCOMPARE(int(doc.scene().layersInOrder().size()), before + 2);
        doc.removeLayer(peg->uid);
        QCOMPARE(int(doc.scene().layersInOrder().size()), before);
        doc.undoStack()->undo();
        QCOMPARE(int(doc.scene().layersInOrder().size()), before + 2);
        Layer *restored = doc.scene().findLayer(child->uid);
        QVERIFY(restored);
        QCOMPARE(restored->parent->uid, peg->uid);
    }

    void transformKeys()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        doc.setChannelValue(l->uid, Channel::PosX, 0, 0);
        doc.setChannelValue(l->uid, Channel::PosX, 10, 100);
        QVERIFY(l->transform.channel(Channel::PosX).isAnimated());
        QVERIFY(l->transform.hasKeyAt(10));
        const QPointF p = l->worldTransform(10).map(QPointF(0, 0));
        QCOMPARE(p.x(), 100.0);
        doc.removeKeyframes(l->uid, 10);
        QVERIFY(!l->transform.hasKeyAt(10));
        doc.undoStack()->undo();
        QVERIFY(l->transform.hasKeyAt(10));
    }

    void drawingCommitAndUndo()
    {
        Document doc;
        Drawing *d = doc.editableDrawing();
        QVERIFY(d);
        const QString name = d->name;
        const std::optional<Drawing> before = *d;
        d->layer(ArtLayer::Line)
            .strokes.push_back(lineStroke({ { 0, 0 }, { 50, 50 } }, 4, doc.currentColor()));
        doc.commitDrawing(doc.currentLayerUid(), name, before, "Stroke");
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 1);
        doc.undoStack()->undo();
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 0);
        doc.undoStack()->redo();
        QCOMPARE(doc.currentDrawing()->layer(ArtLayer::Line).strokes.size(), 1);
    }

    void saveLoadRoundTrip()
    {
        Document doc;
        Layer *l = doc.currentLayer();
        Drawing *d = doc.editableDrawing();
        d->layer(ArtLayer::Line)
            .strokes.push_back(
                lineStroke({ { 0, 0 }, { 10, 20 }, { 30, 5 } }, 3, doc.currentColor()));
        FillRegion f;
        f.uid = newUid();
        f.color = doc.currentColor();
        f.path.addEllipse(QPointF(5, 5), 20, 10);
        d->layer(ArtLayer::Colour).fills.push_back(f);
        d->layer(ArtLayer::Underlay).bitmap.ensureCovers(QRectF(0, 0, 10, 10));
        d->layer(ArtLayer::Underlay).bitmap.edit().fill(Qt::red);
        doc.setChannelValue(l->uid, Channel::Rotation, 5, 45);
        doc.modifyGuides("guide",
            [](QVector<Guide> &g) { g.push_back(Guide::create(Guide::Type::Perspective2)); });

        QTemporaryDir dir;
        const QString path = dir.filePath("test.wpro");
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        std::unique_ptr<Scene> loaded = io::loadScene(path, &error);
        QVERIFY2(loaded, qPrintable(error));
        Layer *ll = loaded->findLayer(l->uid);
        QVERIFY(ll);
        const Drawing *ld = ll->drawingAt(0);
        QVERIFY(ld);
        QCOMPARE(ld->layer(ArtLayer::Line).strokes.size(), 1);
        QCOMPARE(ld->layer(ArtLayer::Line).strokes[0].points.size(), 3);
        QCOMPARE(ld->layer(ArtLayer::Line).strokes[0].color, doc.currentColor());
        QCOMPARE(ld->layer(ArtLayer::Colour).fills.size(), 1);
        QVERIFY(qAbs(ld->layer(ArtLayer::Colour).fills[0].path.boundingRect().width() - 40) < 0.5);
        QVERIFY(!ld->layer(ArtLayer::Underlay).bitmap.isNull());
        QCOMPARE(ll->transform.channel(Channel::Rotation).valueAt(5), 45.0);
        QCOMPARE(loaded->guides.size(), 1);
        QCOMPARE(loaded->palettes.palettes.size(), doc.scene().palettes.palettes.size());
    }

    void strokeOutlineVariableWidth()
    {
        VectorStroke s = lineStroke({ { 0, 0 }, { 100, 0 } }, 10, 1);
        s.type = StrokeType::Brush;
        s.minWidth = 1;
        s.points[0].pressure = 0.1f;
        s.points[1].pressure = 1.0f;
        const QPainterPath outline = geom::strokeOutline(s);
        QVERIFY(!outline.isEmpty());
        QVERIFY(outline.contains(QPointF(95, 3))); // Wide end
        QVERIFY(!outline.contains(QPointF(5, 3))); // Thin end
        QVERIFY(geom::hitStroke(s, QPointF(50, 1), 1));
        QVERIFY(!geom::hitStroke(s, QPointF(50, 30), 1));
    }

    void clipStrokeSplits()
    {
        VectorStroke s = lineStroke({ { 0, 0 }, { 100, 0 } }, 2, 1);
        QPainterPath eraser;
        eraser.addEllipse(QPointF(50, 0), 10, 10);
        const QVector<VectorStroke> pieces = geom::clipStroke(s, eraser);
        QCOMPARE(pieces.size(), 2);
        QVERIFY(pieces[0].points.last().pos.x() < 41);
        QVERIFY(pieces[1].points.first().pos.x() > 59);
    }

    void fillClosedRegion()
    {
        ArtContent art;
        VectorStroke box = lineStroke({ { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } }, 4, 1);
        box.closed = true;
        box.smooth = false;
        art.strokes.push_back(box);
        geom::FillResult r = geom::computeFillRegion({ &art }, QPointF(50, 50), 0);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.path.contains(QPointF(50, 50)));
        QVERIFY(r.path.contains(QPointF(5, 5)));
        QVERIFY(!r.path.contains(QPointF(110, 50)));
        // Outside the box is not enclosed.
        geom::FillResult outside = geom::computeFillRegion({ &art }, QPointF(150, 50), 0);
        QVERIFY(!outside.ok);
    }

    void fillClosesGaps()
    {
        ArtContent art;
        // Square with a 6-unit gap on the right side.
        VectorStroke open = lineStroke(
            { { 100, 47 }, { 100, 0 }, { 0, 0 }, { 0, 100 }, { 100, 100 }, { 100, 53 } }, 2, 1);
        open.smooth = false;
        art.strokes.push_back(open);
        // art.strokes.push_back(lineStroke({{100, 47}, {100, 0}, {0, 0}, {0, 100}, {100, 100},
        // {100, 53}}, 2, 1));
        QVERIFY(!geom::computeFillRegion({ &art }, QPointF(50, 50), 0).ok);
        QVERIFY(geom::computeFillRegion({ &art }, QPointF(50, 50), 10).ok);
    }

    void renderFrameDrawsStrokes()
    {
        Document doc;
        Drawing *d = doc.editableDrawing();
        d->layer(ArtLayer::Line)
            .strokes.push_back(lineStroke({ { -100, 0 }, { 100, 0 } }, 20, doc.currentColor()));
        const QImage img = Renderer::renderFrame(doc.scene(), 0, 0.25);
        QCOMPARE(img.size(), QSize(480, 270));
        const QColor centre = img.pixelColor(240, 135);
        QVERIFY(centre.red() < 50 && centre.green() < 50); // Default first swatch is black
        QCOMPARE(img.pixelColor(10, 10), QColor(Qt::white));
    }

    void paletteCloneKeepsIds()
    {
        Palette p = Palette::createDefault();
        Palette c = p.cloned("Night");
        QCOMPARE(c.swatches.first().id, p.swatches.first().id);
        Palette d = p.duplicated("Copy");
        QVERIFY(d.swatches.first().id != p.swatches.first().id);
        PaletteList list;
        c.swatches.first().color = Qt::blue;
        list.palettes = { c, p };
        QCOMPARE(list.colorOf(p.swatches.first().id), QColor(Qt::blue)); // Clone on top wins
    }
};

QTEST_MAIN(TestCore)
#include "tst_core.moc"
