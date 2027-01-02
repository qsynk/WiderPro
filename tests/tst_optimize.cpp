#include "app/CommandRegistry.h"
#include "app/OptimizeOps.h"
#include "core/Document.h"
#include "core/EffectParams.h"

#include <QPainterPath>
#include <QUndoStack>
#include <QtTest>

using namespace wp;

namespace {

Drawing makeVectorDrawing(const QString &name, ColorId color, double xOffset = 0.0)
{
    Drawing d;
    d.name = name;
    VectorStroke s;
    s.uid = newUid();
    s.color = color;
    s.width = 5.0f;
    s.points = { { QPointF(xOffset, 0.0), 1.0f }, { QPointF(xOffset + 50.0, 25.0), 0.8f } };
    d.layer(ArtLayer::Line).strokes.push_back(s);

    FillRegion f;
    f.uid = newUid();
    f.color = color;
    f.path.addRect(QRectF(xOffset, 0.0, 20.0, 20.0));
    d.layer(ArtLayer::Colour).fills.push_back(f);
    return d;
}

Drawing makeBitmapDrawing(const QString &name, const QColor &fill)
{
    Drawing d;
    d.name = name;
    d.layer(ArtLayer::Line).bitmap.origin = QPointF(-10, -10);
    d.layer(ArtLayer::Line).bitmap.setImage(QImage(20, 20, QImage::Format_ARGB32_Premultiplied));
    d.layer(ArtLayer::Line).bitmap.edit().fill(fill);
    return d;
}

} // namespace

class TstOptimize : public QObject {
    Q_OBJECT

private slots:
    void preservesModifiersAndReferences()
    {
        const auto a = makeVectorDrawing("a", 1);
        auto b = a;
        b.layer(ArtLayer::Line).strokes.first().modifiers.thickness = 2;
        QVERIFY(!drawingsAreIdentical(a, b));
        b = a;
        b.references.append(CelReference { "ref", QImage(2, 2, QImage::Format_RGB32) });
        QVERIFY(!drawingsAreIdentical(a, b));
    }

    void removesUnusedAndMergesDuplicateSwatchesWithRemap()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Palette &pal = doc.scene().palettes.palettes.first();
        pal.swatches.clear();

        const ColorId cRed1 = pal.addSolid(QStringLiteral("Red"), QColor(220, 30, 30));
        const ColorId cRed2 = pal.addSolid(QStringLiteral("Red Copy"), QColor(220, 30, 30));
        const ColorId cUnused = pal.addSolid(QStringLiteral("Unused Green"), QColor(20, 200, 40));
        const ColorId cProtected = pal.addSolid(QStringLiteral("Protected Blue"), QColor(20, 40, 220));
        pal.find(cProtected)->isProtected = true;

        Layer *layer = doc.scene().drawingLayers().first();
        layer->drawings[QStringLiteral("1")] = makeVectorDrawing(QStringLiteral("1"), cRed2);
        layer->exposure[0] = QStringLiteral("1");

        // Also attach a ColourOverride effect referencing cRed2 to verify effect remapping.
        LayerEffect fx = LayerEffect::create(LayerEffect::Type::ColourOverride);
        fx.params.insert(QStringLiteral("pairs"),
            colorOverridesToVariant({ { cRed2, cRed1, QColor() } }));
        layer->effects.push_back(fx);
        doc.setCurrentColor(cRed2);

        const OptimizeReport dry = analyzeScene(doc.scene());
        QCOMPARE(dry.mergedSwatches, 1);
        QCOMPARE(dry.unusedSwatches, 1); // cUnused removed; cProtected kept
        QCOMPARE(dry.remappedColorRefs, 3); // 1 stroke + 1 fill + 1 effect pair

        const OptimizeReport applied = optimizeScene(&doc);
        QCOMPARE(applied.mergedSwatches, 1);
        QCOMPARE(applied.unusedSwatches, 1);
        QCOMPARE(doc.undoStack()->count(), 1);

        // Surviving palette has cRed1 and cProtected; cRed2 and cUnused are gone.
        const Palette &afterPal = doc.scene().palettes.palettes.first();
        QCOMPARE(afterPal.swatches.size(), 2);
        QVERIFY(afterPal.find(cRed1) != nullptr);
        QVERIFY(afterPal.find(cProtected) != nullptr);
        QVERIFY(afterPal.find(cRed2) == nullptr);
        QVERIFY(afterPal.find(cUnused) == nullptr);

        // Drawing stroke, fill, ColourOverride effect and currentColor were all remapped to cRed1.
        const Drawing &afterDrw = layer->drawings.at(QStringLiteral("1"));
        QCOMPARE(afterDrw.layer(ArtLayer::Line).strokes.first().color, cRed1);
        QCOMPARE(afterDrw.layer(ArtLayer::Colour).fills.first().color, cRed1);
        const auto afterPairs
            = colorOverridesFromVariant(layer->effects.first().params.value(QStringLiteral("pairs")));
        QCOMPARE(afterPairs.first().from, cRed1);
        QCOMPARE(doc.currentColor(), cRed1);

        // One single Undo restores every swatch and reference cleanly!
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), 4);
        QCOMPARE(layer->drawings.at(QStringLiteral("1")).layer(ArtLayer::Line).strokes.first().color,
            cRed2);
        const auto undonePairs
            = colorOverridesFromVariant(layer->effects.first().params.value(QStringLiteral("pairs")));
        QCOMPARE(undonePairs.first().from, cRed2);
    }

    void removesUnusedAndMergesIdenticalDrawingsWithExposureRemap()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Layer *layer = doc.scene().drawingLayers().first();

        layer->drawings[QStringLiteral("1")] = makeBitmapDrawing(QStringLiteral("1"), QColor(200, 0, 0));
        layer->drawings[QStringLiteral("2")] = makeBitmapDrawing(QStringLiteral("2"), QColor(200, 0, 0)); // Identical to 1
        layer->drawings[QStringLiteral("3")] = makeBitmapDrawing(QStringLiteral("3"), QColor(0, 0, 200)); // Distinct
        layer->drawings[QStringLiteral("4")] = makeBitmapDrawing(QStringLiteral("4"), QColor(0, 200, 0)); // Unused

        layer->exposure[0] = QStringLiteral("1");
        layer->exposure[1] = QStringLiteral("2");
        layer->exposure[2] = QStringLiteral("2");
        layer->exposure[3] = QStringLiteral("3");

        OptimizeOptions opts;
        opts.removeUnusedSwatches = false;
        opts.mergeDuplicateSwatches = false;

        const OptimizeReport dry = analyzeScene(doc.scene(), opts);
        QCOMPARE(dry.unusedDrawings, 1);
        QCOMPARE(dry.mergedDrawings, 1);
        QCOMPARE(dry.remappedCells, 2);

        const OptimizeReport applied = optimizeScene(&doc, opts);
        QCOMPARE(applied.unusedDrawings, 1);
        QCOMPARE(applied.mergedDrawings, 1);
        QCOMPARE(applied.remappedCells, 2);
        QCOMPARE(doc.undoStack()->count(), 1);

        QCOMPARE(layer->drawings.size(), size_t(2));
        QVERIFY(layer->findDrawing(QStringLiteral("1")) != nullptr);
        QVERIFY(layer->findDrawing(QStringLiteral("3")) != nullptr);
        QVERIFY(layer->findDrawing(QStringLiteral("2")) == nullptr);
        QVERIFY(layer->findDrawing(QStringLiteral("4")) == nullptr);
        QCOMPARE(layer->exposure[0], QStringLiteral("1"));
        QCOMPARE(layer->exposure[1], QStringLiteral("1"));
        QCOMPARE(layer->exposure[2], QStringLiteral("1"));
        QCOMPARE(layer->exposure[3], QStringLiteral("3"));

        // Single undo restores drawings and exposure completely.
        doc.undoStack()->undo();
        QCOMPARE(layer->drawings.size(), size_t(4));
        QCOMPARE(layer->exposure[1], QStringLiteral("2"));
        QCOMPARE(layer->exposure[2], QStringLiteral("2"));
    }

    void respectsLockedLayersClonedPalettesAndInactiveTimelines()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        Palette &pal = doc.scene().palettes.palettes.first();
        pal.swatches.clear();
        const ColorId c1 = pal.addSolid(QStringLiteral("Line"), Qt::black);
        const ColorId cInactive = pal.addSolid(QStringLiteral("Timeline2Only"), QColor(10, 150, 200));

        // Add a second timeline that uses cInactive, then switch back to Timeline 1.
        QVERIFY(doc.addTimeline(QStringLiteral("Timeline 2"), false));
        Layer *tl2Layer = doc.scene().drawingLayers().first();
        tl2Layer->drawings[QStringLiteral("1")] = makeVectorDrawing(QStringLiteral("1"), cInactive);
        tl2Layer->exposure[0] = QStringLiteral("1");
        QVERIFY(doc.switchTimeline(QStringLiteral("Timeline 1")));

        // Put an unused drawing on a locked layer -> must not be deleted.
        Layer *tl1Layer = doc.scene().drawingLayers().first();
        tl1Layer->drawings[QStringLiteral("1")] = makeVectorDrawing(QStringLiteral("1"), c1);
        tl1Layer->exposure[0] = QStringLiteral("1");
        tl1Layer->drawings[QStringLiteral("unexposed")] = makeBitmapDrawing(QStringLiteral("unexposed"), Qt::red);
        tl1Layer->locked = true;

        const OptimizeReport dry = analyzeScene(doc.scene());
        QCOMPARE(dry.unusedSwatches, 0); // cInactive protected because Timeline 2 uses it!
        QCOMPARE(dry.unusedDrawings, 0); // locked layer untouched!
        QVERIFY(!dry.hasChanges());
    }

    void commandRegistered()
    {
        bool found = false;
        for (const CommandInfo &cmd : CommandRegistry::commands()) {
            if (cmd.id == QLatin1String("scene.optimize")) {
                found = true;
                QCOMPARE(cmd.menu, QStringLiteral("Scene"));
                QCOMPARE(cmd.order, 850);
                QVERIFY(bool(cmd.run));
            }
        }
        QVERIFY(found);
    }
};

QTEST_MAIN(TstOptimize)
#include "tst_optimize.moc"
