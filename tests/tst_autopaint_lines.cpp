#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "io/ProjectIO.h"
#include "tools/annotate/NoteArt.h"
#include "tools/drawing/TraceLines.h"
#include "tools/inkpaint/AutoPaintLines.h"

#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <algorithm>
#include <cmath>

using namespace wp;
using namespace wp::autopaintlines;

namespace {

VectorStroke makeLine(ColorId c, const QPointF &a, const QPointF &b, double width = 3.0)
{
    return noteart::makeStroke({ a, b }, c, width, false);
}

FillRegion makeFillRect(ColorId c, const QRectF &r)
{
    FillRegion f;
    f.uid = newUid();
    f.color = c;
    f.path.addRect(r);
    return f;
}

QColor sampleBitmap(const BitmapCanvas &bm, const QPointF &local)
{
    if (bm.isNull() || bm.scale <= 0.0)
        return {};
    const QPoint px(int(std::floor(bm.toPixel(local).x())), int(std::floor(bm.toPixel(local).y())));
    if (!bm.image.rect().contains(px))
        return {};
    return QColor::fromRgba(qUnpremultiply(bm.image.pixel(px)));
}

void fillRectPixels(QImage &img, const QRect &r, const QColor &c)
{
    const QRgb pm = qPremultiply(c.rgba());
    const QRect clamped = r.intersected(img.rect());
    for (int y = clamped.top(); y <= clamped.bottom(); ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = clamped.left(); x <= clamped.right(); ++x)
            row[x] = pm;
    }
}

} // namespace

class TestAutoPaintLines : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void commandRegistration()
    {
        const auto cmds = CommandRegistry::commands();
        const auto it = std::find_if(cmds.begin(), cmds.end(),
            [](const CommandInfo &c) { return c.id == "drawing.autoPaintLines"; });
        QVERIFY(it != cmds.end());
        QCOMPARE(it->menu, QStringLiteral("Drawing/Clean Up"));
        QCOMPARE(it->order, 722);

        Document doc;
        AppContext ctx;
        ctx.doc = &doc;
        QVERIFY(it->enabled(ctx));
        Layer *peg = doc.addLayer(LayerType::Peg, QStringLiteral("PegOnly"));
        doc.setCurrentLayer(peg->uid);
        QVERIFY(!it->enabled(ctx));
    }

    void vectorLinesPickRulesAndUndo()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        layer->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
        doc.clearCells(layer->uid, 0, 5);

        ColorId black = 0, traceRed = 0, traceBlue = 0, lightTan = 0, darkBrown = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            black = list.palettes.first().addSolid(QStringLiteral("Black"), Qt::black);
            traceRed = list.palettes.first().addSolid(QStringLiteral("Trace Red"), QColor(255, 82, 82));
            traceBlue = list.palettes.first().addSolid(QStringLiteral("Trace Blue"), QColor(79, 140, 255));
            lightTan = list.palettes.first().addSolid(QStringLiteral("LightTan"), QColor(240, 208, 176));
            darkBrown = list.palettes.first().addSolid(QStringLiteral("DarkBrown"), QColor(112, 64, 32));
        });

        const Uid traceSub = tracelines::ensureSubLayer(&doc, layer->uid);
        QVERIFY(traceSub != 0);

        const QString dn = doc.createDrawing(layer->uid, 0);
        {
            Drawing *d = layer->findDrawing(dn);
            QVERIFY(d);
            const Drawing before = *d;
            // Left fill: light tan (-50..0); right fill: dark brown (0..50).
            d->layer(ArtLayer::Colour).fills.push_back(makeFillRect(lightTan, QRectF(-50, -40, 50, 80)));
            d->layer(ArtLayer::Colour).fills.push_back(makeFillRect(darkBrown, QRectF(0, -40, 50, 80)));
            // Outer black outline along x = -50 (must stay black under ColourLines).
            d->layer(ArtLayer::Line).strokes.push_back(makeLine(black, { -50, -30 }, { -50, 30 }, 3.0));
            // Chromatic red dividing line at x = 0 between tan & brown.
            d->layer(ArtLayer::Line).strokes.push_back(makeLine(traceRed, { 0, -30 }, { 0, 30 }, 3.0));
            // Trace sub-layer line at x = 0 as well.
            d->subArt[traceSub].strokes.push_back(makeLine(traceBlue, { 0, -20 }, { 0, 20 }, 3.0));
            doc.commitDrawing(layer->uid, dn, before, QStringLiteral("setup vec"));
        }

        // 1. ColourLines + Darker: both trace lines become darkBrown, black outline stays black!
        Options opts;
        opts.targetLines = TargetLines::ColourLines;
        opts.pickRule = PickRule::Darker;
        const int undo0 = doc.undoStack()->count();
        const Result rDark = autoPaintLines(doc, opts);
        QVERIFY2(rDark.applied, qPrintable(rDark.error));
        QCOMPARE(rDark.strokesRepainted, 2);
        QCOMPARE(doc.undoStack()->count(), undo0 + 1);
        {
            const Drawing *d = layer->findDrawing(dn);
            QCOMPARE(d->layer(ArtLayer::Line).strokes[0].color, black);
            QCOMPARE(d->layer(ArtLayer::Line).strokes[1].color, darkBrown);
            QCOMPARE(d->subArt.at(traceSub).strokes[0].color, darkBrown);
        }

        // Single undo restores both strokes back to original colours; redo restores darkBrown.
        doc.undoStack()->undo();
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[1].color, traceRed);
        QCOMPARE(layer->findDrawing(dn)->subArt.at(traceSub).strokes[0].color, traceBlue);
        doc.undoStack()->redo();
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[1].color, darkBrown);

        // Undo back, test PickRule::Lighter -> becomes lightTan!
        doc.undoStack()->undo();
        opts.pickRule = PickRule::Lighter;
        const Result rLight = autoPaintLines(doc, opts);
        QVERIFY2(rLight.applied, qPrintable(rLight.error));
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[1].color, lightTan);
        QCOMPARE(layer->findDrawing(dn)->subArt.at(traceSub).strokes[0].color, lightTan);

        // Undo back, test CurrentSwatchOnly (only traceRed changes, traceBlue stays traceBlue!).
        doc.undoStack()->undo();
        doc.setCurrentColor(traceRed);
        opts.targetLines = TargetLines::CurrentSwatchOnly;
        opts.pickRule = PickRule::Darker;
        const Result rCur = autoPaintLines(doc, opts);
        QVERIFY2(rCur.applied, qPrintable(rCur.error));
        QCOMPARE(rCur.strokesRepainted, 1);
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[1].color, darkBrown);
        QCOMPARE(layer->findDrawing(dn)->subArt.at(traceSub).strokes[0].color, traceBlue);

        // Undo back, test AllLines -> black outline along x = -50 also gets lightTan!
        doc.undoStack()->undo();
        opts.targetLines = TargetLines::AllLines;
        opts.pickRule = PickRule::Dominant;
        const Result rAll = autoPaintLines(doc, opts);
        QVERIFY2(rAll.applied, qPrintable(rAll.error));
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[0].color, lightTan);

        // Unswatched bitmap fill under a vector stroke adds ONE swatch atomically!
        doc.undoStack()->undo();
        const QColor unswatchedTeal(25, 165, 155);
        {
            Drawing *d = layer->findDrawing(dn);
            const Drawing before = *d;
            d->layer(ArtLayer::Colour).fills.clear();
            QImage img(100, 80, QImage::Format_ARGB32_Premultiplied);
            img.fill(unswatchedTeal);
            d->layer(ArtLayer::Colour).bitmap = { img, QPointF(-50, -40), 1.0 };
            doc.commitDrawing(layer->uid, dn, before, QStringLiteral("bm fill"));
        }
        const int swatchesBefore = doc.scene().palettes.palettes.first().swatches.size();
        const int undoBeforeSwatch = doc.undoStack()->count();
        opts.targetLines = TargetLines::ColourLines;
        opts.createMissingSwatches = true;
        const Result rSw = autoPaintLines(doc, opts);
        QVERIFY2(rSw.applied, qPrintable(rSw.error));
        QCOMPARE(rSw.swatchesAdded, 1);
        QCOMPARE(doc.undoStack()->count(), undoBeforeSwatch + 1);
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore + 1);
        QCOMPARE(doc.scene().palettes.colorOf(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[1].color),
            unswatchedTeal);
        // Single undo removes BOTH the stroke recolour AND the added swatch!
        doc.undoStack()->undo();
        QCOMPARE(doc.scene().palettes.palettes.first().swatches.size(), swatchesBefore);
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[1].color, traceRed);
    }

    void bitmapSeparatedAndFlatAutopaint()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        doc.clearCells(layer->uid, 0, 5);

        const QColor lightTan(240, 210, 175);
        const QColor darkBrown(105, 60, 30);
        const QColor traceRed = tracelines::traceColour(doc.scene().palettes, 0);

        // 1. Separated Line bitmap + Colour bitmap (with anti-aliased alpha edge on line!).
        const QString dSep = doc.createDrawing(layer->uid, 0);
        {
            Drawing *d = layer->findDrawing(dSep);
            QVERIFY(d);
            const Drawing before = *d;
            QImage lineImg(80, 60, QImage::Format_ARGB32_Premultiplied);
            lineImg.fill(Qt::transparent);
            // Black vertical outline on left (x=5..7)
            fillRectPixels(lineImg, QRect(5, 5, 3, 50), Qt::black);
            // 4px Trace Red vertical line at center (x=38..41), with semi-transparent edge at x=37 (alpha=128)
            fillRectPixels(lineImg, QRect(38, 5, 4, 50), traceRed);
            fillRectPixels(lineImg, QRect(37, 5, 1, 50),
                QColor(traceRed.red(), traceRed.green(), traceRed.blue(), 128));
            d->layer(ArtLayer::Line).bitmap = { lineImg, QPointF(-40, -30), 1.0 };

            QImage colImg(80, 60, QImage::Format_ARGB32_Premultiplied);
            colImg.fill(Qt::transparent);
            fillRectPixels(colImg, QRect(8, 5, 32, 50), lightTan); // left half
            fillRectPixels(colImg, QRect(40, 5, 32, 50), darkBrown); // right half
            d->layer(ArtLayer::Colour).bitmap = { colImg, QPointF(-40, -30), 1.0 };
            doc.commitDrawing(layer->uid, dSep, before, QStringLiteral("sep bm"));
        }

        Options opts;
        opts.targetLines = TargetLines::ColourLines;
        opts.pickRule = PickRule::Darker;
        const Result rSep = autoPaintLines(doc, opts);
        QVERIFY2(rSep.applied, qPrintable(rSep.error));
        QVERIFY(rSep.bitmapPixelsRepainted > 0);
        {
            const BitmapCanvas &lm = layer->findDrawing(dSep)->layer(ArtLayer::Line).bitmap;
            // Black outline preserved!
            QCOMPARE(sampleBitmap(lm, QPointF(-34, 0)), QColor(Qt::black));
            // Center red line recoloured to darkBrown with full alpha!
            const QColor mid = sampleBitmap(lm, QPointF(0, 0));
            QCOMPARE(mid.rgb(), darkBrown.rgb());
            QCOMPARE(mid.alpha(), 255);
            // Anti-aliased edge pixel at x=-3 (px x=37) recoloured to darkBrown preserving alpha=128!
            const QColor aa = sampleBitmap(lm, QPointF(-2.5, 0));
            QCOMPARE(aa.alpha(), 128);
            QVERIFY(std::abs(aa.red() - darkBrown.red()) <= 2);
            QVERIFY(std::abs(aa.green() - darkBrown.green()) <= 2);
            QVERIFY(std::abs(aa.blue() - darkBrown.blue()) <= 2);
            // Transparent area stays transparent (lockAlpha invariant)!
            QCOMPARE(sampleBitmap(lm, QPointF(25, 0)).alpha(), 0);
        }

        // Undo & verify Lighter rule picks lightTan!
        doc.undoStack()->undo();
        opts.pickRule = PickRule::Lighter;
        QVERIFY(autoPaintLines(doc, opts).applied);
        QCOMPARE(sampleBitmap(layer->findDrawing(dSep)->layer(ArtLayer::Line).bitmap, QPointF(0, 0)).rgb(),
            lightTan.rgb());

        // 2. Flat single-layer bitmap (lines + painted fills all on ArtLayer::Colour!).
        const QString dFlat = doc.createDrawing(layer->uid, 1);
        doc.setCurrentFrame(1);
        const QColor yellowFill(250, 215, 70);
        const QColor deepBlueFill(30, 60, 170);
        {
            Drawing *d = layer->findDrawing(dFlat);
            QVERIFY(d);
            const Drawing before = *d;
            QImage flatImg(80, 60, QImage::Format_ARGB32_Premultiplied);
            flatImg.fill(Qt::transparent);
            fillRectPixels(flatImg, QRect(4, 4, 34, 52), yellowFill);
            fillRectPixels(flatImg, QRect(42, 4, 34, 52), deepBlueFill);
            // Trace Red line between them at x=38..41, plus black border at x=2..3.
            fillRectPixels(flatImg, QRect(2, 4, 2, 52), Qt::black);
            fillRectPixels(flatImg, QRect(38, 4, 4, 52), traceRed);
            d->layer(ArtLayer::Colour).bitmap = { flatImg, QPointF(-40, -30), 1.0 };
            doc.commitDrawing(layer->uid, dFlat, before, QStringLiteral("flat bm"));
        }

        opts.targetLines = TargetLines::ColourLines;
        opts.pickRule = PickRule::Darker;
        const Result rFlat = autoPaintLines(doc, opts);
        QVERIFY2(rFlat.applied, qPrintable(rFlat.error));
        const BitmapCanvas &fb = layer->findDrawing(dFlat)->layer(ArtLayer::Colour).bitmap;
        // Trace Red line at x=0 (px 40) became deepBlueFill; fills & black border stayed intact!
        QCOMPARE(sampleBitmap(fb, QPointF(0, 0)).rgb(), deepBlueFill.rgb());
        QCOMPARE(sampleBitmap(fb, QPointF(-20, 0)).rgb(), yellowFill.rgb());
        QCOMPARE(sampleBitmap(fb, QPointF(20, 0)).rgb(), deepBlueFill.rgb());
        QCOMPARE(sampleBitmap(fb, QPointF(-37.5, 0)).rgb(), QColor(Qt::black).rgb());
    }

    void heldCelsProcessedOnceAcrossHolds()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        layer->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };

        ColorId traceRed = 0, green = 0, purple = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            traceRed = list.palettes.first().addSolid(QStringLiteral("Trace Red"), QColor(255, 82, 82));
            green = list.palettes.first().addSolid(QStringLiteral("Green"), QColor(45, 175, 85));
            purple = list.palettes.first().addSolid(QStringLiteral("Purple"), QColor(145, 55, 195));
        });

        Drawing d1;
        d1.name = QStringLiteral("1");
        d1.layer(ArtLayer::Colour).fills.push_back(makeFillRect(green, QRectF(-40, -30, 80, 60)));
        d1.layer(ArtLayer::Line).strokes.push_back(makeLine(traceRed, { 0, -20 }, { 0, 20 }));

        Drawing d2;
        d2.name = QStringLiteral("2");
        d2.layer(ArtLayer::Colour).fills.push_back(makeFillRect(purple, QRectF(-40, -30, 80, 60)));
        d2.layer(ArtLayer::Line).strokes.push_back(makeLine(traceRed, { 0, -20 }, { 0, 20 }));

        layer->drawings.clear();
        layer->drawings[d1.name] = d1;
        layer->drawings[d2.name] = d2;
        layer->resizeExposure(6);
        layer->exposure = { "1", "1", "1", "2", "2", "" };

        Options opts;
        opts.applyTo = fillops::ApplyTo::AllDrawings;
        opts.targetLines = TargetLines::ColourLines;
        const int undoBefore = doc.undoStack()->count();
        const Result r = autoPaintLines(doc, opts);
        QVERIFY2(r.applied, qPrintable(r.error));
        // Deduplicated across held frames: only 2 distinct cels updated in ONE undo step!
        QCOMPARE(r.drawingsUpdated, 2);
        QCOMPARE(r.strokesRepainted, 2);
        QCOMPARE(doc.undoStack()->count(), undoBefore + 1);
        QCOMPARE(layer->drawingAt(0)->layer(ArtLayer::Line).strokes[0].color, green);
        QCOMPARE(layer->drawingAt(2)->layer(ArtLayer::Line).strokes[0].color, green);
        QCOMPARE(layer->drawingAt(3)->layer(ArtLayer::Line).strokes[0].color, purple);
        QCOMPARE(layer->drawingAt(4)->layer(ArtLayer::Line).strokes[0].color, purple);

        doc.undoStack()->undo();
        QCOMPARE(layer->drawingAt(0)->layer(ArtLayer::Line).strokes[0].color, traceRed);
        QCOMPARE(layer->drawingAt(4)->layer(ArtLayer::Line).strokes[0].color, traceRed);
    }

    void selectionLockAndProtectedHandling()
    {
        Document doc;
        doc.setSceneSettings(320, 240, 24, 6, Qt::white);
        Layer *layer = doc.currentLayer();
        QVERIFY(layer);
        layer->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
        doc.clearCells(layer->uid, 0, 5);

        ColorId protRed = 0, orange = 0, sky = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            protRed = list.palettes.first().addSolid(QStringLiteral("ProtRed"), QColor(240, 40, 40));
            if (Swatch *sw = list.palettes.first().find(protRed))
                sw->isProtected = true;
            orange = list.palettes.first().addSolid(QStringLiteral("Orange"), QColor(240, 130, 30));
            sky = list.palettes.first().addSolid(QStringLiteral("Sky"), QColor(70, 165, 235));
        });

        const QString dn = doc.createDrawing(layer->uid, 0);
        {
            Drawing *d = layer->findDrawing(dn);
            QVERIFY(d);
            const Drawing before = *d;
            d->layer(ArtLayer::Colour).fills.push_back(makeFillRect(sky, QRectF(-60, -40, 120, 80)));
            d->layer(ArtLayer::Line).strokes.push_back(makeLine(protRed, { -30, -20 }, { -30, 20 }));
            d->layer(ArtLayer::Line).strokes.push_back(makeLine(orange, { -20, -20 }, { -20, 20 }));
            d->layer(ArtLayer::Line).strokes.push_back(makeLine(orange, { 25, -20 }, { 25, 20 }));

            // Bitmap line spanning x = -40..+40 in orange.
            QImage bmImg(80, 20, QImage::Format_ARGB32_Premultiplied);
            bmImg.fill(Qt::transparent);
            fillRectPixels(bmImg, QRect(0, 8, 80, 4), QColor(240, 130, 30));
            d->layer(ArtLayer::Line).bitmap = { bmImg, QPointF(-40, -10), 1.0 };
            doc.commitDrawing(layer->uid, dn, before, QStringLiteral("lock/sel setup"));
        }

        Options opts;
        opts.targetLines = TargetLines::ColourLines;
        const int undo0 = doc.undoStack()->count();

        // 1. Locked layer refused.
        layer->locked = true;
        QVERIFY(!autoPaintLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->locked = false;

        // 2. Hidden layer refused.
        layer->visible = false;
        QVERIFY(!autoPaintLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->visible = true;

        // 3. File-linked layer refused.
        layer->fileSource = QStringLiteral("/tmp/ref.png");
        QVERIFY(!autoPaintLines(doc, opts).applied);
        QCOMPARE(doc.undoStack()->count(), undo0);
        layer->fileSource.clear();

        // 4. SelectionMask covering only left half x = [-50, 0] + respectProtected = true:
        //    - protRed at x=-30 is SKIPPED (protected!)
        //    - orange at x=-20 IS repainted to sky (inside selection!)
        //    - orange at x=+25 is NOT repainted (outside selection!)
        //    - bitmap line left half (-20, 0) becomes sky; right half (+20, 0) stays orange!
        QPainterPath leftSel;
        leftSel.addRect(QRectF(-50, -40, 50, 80));
        doc.setSelection(SelectionMask::fromPath(leftSel), QStringLiteral("LeftHalf"));
        opts.respectProtected = true;
        const Result rSel = autoPaintLines(doc, opts);
        QVERIFY2(rSel.applied, qPrintable(rSel.error));
        QCOMPARE(rSel.protectedSkipped, 1);
        QCOMPARE(rSel.strokesRepainted, 1);
        {
            const Drawing *d = layer->findDrawing(dn);
            QCOMPARE(d->layer(ArtLayer::Line).strokes[0].color, protRed);
            QCOMPARE(d->layer(ArtLayer::Line).strokes[1].color, sky);
            QCOMPARE(d->layer(ArtLayer::Line).strokes[2].color, orange);
            QCOMPARE(sampleBitmap(d->layer(ArtLayer::Line).bitmap, QPointF(-20, 0)).rgb(),
                QColor(70, 165, 235).rgb());
            QCOMPARE(sampleBitmap(d->layer(ArtLayer::Line).bitmap, QPointF(20, 0)).rgb(),
                QColor(240, 130, 30).rgb());
        }
        doc.clearSelection();

        // 5. respectProtected = false allows recolouring protRed too.
        doc.undoStack()->undo();
        opts.respectProtected = false;
        const Result rUnprot = autoPaintLines(doc, opts);
        QVERIFY2(rUnprot.applied, qPrintable(rUnprot.error));
        QCOMPARE(layer->findDrawing(dn)->layer(ArtLayer::Line).strokes[0].color, sky);
    }

    void transformedArtAndReferLayers()
    {
        Document doc;
        doc.setSceneSettings(640, 480, 24, 6, Qt::white);

        // Parent Peg + transformed Line layer (contains ONLY chromatic lines, NO paint!).
        Layer *peg = doc.addLayer(LayerType::Peg, QStringLiteral("LinePeg"));
        QVERIFY(peg);
        peg->transform.channel(Channel::PosX).setBaseValue(50.0);
        peg->transform.channel(Channel::PosY).setBaseValue(-25.0);
        peg->transform.channel(Channel::Rotation).setBaseValue(20.0);

        Layer *lineLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("Lines"), peg->uid);
        QVERIFY(lineLayer);
        lineLayer->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
        lineLayer->transform.channel(Channel::ScaleX).setBaseValue(1.4);
        lineLayer->transform.channel(Channel::ScaleY).setBaseValue(1.4);
        doc.clearCells(lineLayer->uid, 0, 5);

        // Separate Paint layer with its own distinct transform.
        Layer *paintLayer = doc.addLayer(LayerType::Drawing, QStringLiteral("PaintRef"));
        QVERIFY(paintLayer);
        paintLayer->transform.channel(Channel::PosX).setBaseValue(-30.0);
        paintLayer->transform.channel(Channel::PosY).setBaseValue(40.0);
        paintLayer->transform.channel(Channel::Rotation).setBaseValue(-12.0);
        paintLayer->transform.channel(Channel::ScaleX).setBaseValue(0.8);
        paintLayer->transform.channel(Channel::ScaleY).setBaseValue(0.8);
        doc.clearCells(paintLayer->uid, 0, 5);

        ColorId traceRed = 0, emerald = 0;
        doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
            traceRed = list.palettes.first().addSolid(QStringLiteral("Trace Red"), QColor(255, 82, 82));
            emerald = list.palettes.first().addSolid(QStringLiteral("Emerald"), QColor(25, 165, 115));
        });

        const QString ln = doc.createDrawing(lineLayer->uid, 0);
        {
            Drawing *ld = lineLayer->findDrawing(ln);
            QVERIFY(ld);
            const Drawing before = *ld;
            ld->layer(ArtLayer::Line).strokes.push_back(makeLine(traceRed, { -10, 0 }, { 10, 0 }, 3.0));
            QImage bmImg(20, 20, QImage::Format_ARGB32_Premultiplied);
            bmImg.fill(Qt::transparent);
            fillRectPixels(bmImg, QRect(8, 2, 4, 16), QColor(255, 82, 82));
            ld->layer(ArtLayer::Line).bitmap = { bmImg, QPointF(-10, -10), 1.0 };
            doc.commitDrawing(lineLayer->uid, ln, before, QStringLiteral("transformed lines"));
        }

        // Place an emerald fill on `paintLayer` aligned right under `lineLayer`'s transformed origin!
        const QPointF stageCenter = lineLayer->worldTransform(0).map(QPointF(0, 0));
        const QPointF paintCenter = paintLayer->worldTransform(0).inverted().map(stageCenter);
        const QString pn = doc.createDrawing(paintLayer->uid, 0);
        {
            Drawing *pd = paintLayer->findDrawing(pn);
            QVERIFY(pd);
            const Drawing before = *pd;
            pd->layer(ArtLayer::Colour).fills.push_back(
                makeFillRect(emerald, QRectF(paintCenter.x() - 60, paintCenter.y() - 60, 120, 120)));
            doc.commitDrawing(paintLayer->uid, pn, before, QStringLiteral("transformed paint"));
        }

        doc.setCurrentLayer(lineLayer->uid);
        doc.setCurrentFrame(0);

        // Without refer layers -> no paint on lineLayer itself.
        Options opts;
        opts.includeReferLayers = false;
        QVERIFY(!autoPaintLines(doc, opts).applied);

        // With refer layers -> transforms align accurately and both vector stroke & bitmap line become emerald!
        opts.includeReferLayers = true;
        const Result r = autoPaintLines(doc, opts);
        QVERIFY2(r.applied, qPrintable(r.error));
        QCOMPARE(r.strokesRepainted, 1);
        QVERIFY(r.bitmapPixelsRepainted > 0);
        const Drawing *ld = lineLayer->findDrawing(ln);
        QCOMPARE(ld->layer(ArtLayer::Line).strokes[0].color, emerald);
        QCOMPARE(sampleBitmap(ld->layer(ArtLayer::Line).bitmap, QPointF(0, 0)).rgb(),
            QColor(25, 165, 115).rgb());
    }

    void projectReopeningRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("autopaint_lines.wpro"));
        const QColor plum(148, 52, 132);
        Uid layerUid = 0;

        {
            Document doc;
            doc.setSceneSettings(320, 240, 24, 6, Qt::white);
            Layer *layer = doc.currentLayer();
            QVERIFY(layer);
            layerUid = layer->uid;
            layer->artMode = { ArtMode::Vector, ArtMode::Vector, ArtMode::Vector, ArtMode::Vector };
            doc.clearCells(layerUid, 0, 5);

            ColorId traceRed = 0;
            doc.modifyPalettes(QStringLiteral("Palette"), [&](PaletteList &list) {
                traceRed = list.palettes.first().addSolid(QStringLiteral("Trace Red"), QColor(255, 82, 82));
            });

            const QString dn = doc.createDrawing(layerUid, 0);
            {
                Drawing *d = layer->findDrawing(dn);
                QVERIFY(d);
                const Drawing before = *d;
                d->layer(ArtLayer::Line).strokes.push_back(makeLine(traceRed, { -15, 0 }, { 15, 0 }));
                QImage lineBm(40, 40, QImage::Format_ARGB32_Premultiplied);
                lineBm.fill(Qt::transparent);
                fillRectPixels(lineBm, QRect(18, 8, 4, 24), QColor(255, 82, 82, 180));
                d->layer(ArtLayer::Line).bitmap = { lineBm, QPointF(-20, -20), 1.0 };

                QImage colBm(80, 80, QImage::Format_ARGB32_Premultiplied);
                colBm.fill(plum);
                d->layer(ArtLayer::Colour).bitmap = { colBm, QPointF(-40, -40), 1.0 };
                doc.commitDrawing(layerUid, dn, before, QStringLiteral("rt setup"));
                doc.exposeDrawing(layerUid, 0, 2, dn);
            }

            Options opts;
            opts.targetLines = TargetLines::ColourLines;
            opts.createMissingSwatches = true;
            const Result r = autoPaintLines(doc, opts);
            QVERIFY2(r.applied, qPrintable(r.error));
            QCOMPARE(r.swatchesAdded, 1);

            QString err;
            QVERIFY2(io::saveScene(doc.scene(), path, &err), qPrintable(err));
        }

        QString err;
        std::unique_ptr<Scene> loaded = io::loadScene(path, &err);
        QVERIFY2(loaded != nullptr, qPrintable(err));
        Document reopened;
        reopened.resetScene(std::move(loaded), path);

        const Layer *l = reopened.layer(layerUid);
        QVERIFY(l);
        const Drawing *f0 = l->drawingAt(0);
        const Drawing *f2 = l->drawingAt(2);
        QVERIFY(f0 && f2);
        QCOMPARE(f0->name, f2->name);
        QCOMPARE(reopened.scene().palettes.colorOf(f0->layer(ArtLayer::Line).strokes[0].color), plum);
        const QColor px = sampleBitmap(f0->layer(ArtLayer::Line).bitmap, QPointF(0, 0));
        QCOMPARE(px.alpha(), 180);
        QVERIFY(std::abs(px.red() - plum.red()) <= 2);
        QVERIFY(std::abs(px.green() - plum.green()) <= 2);
        QVERIFY(std::abs(px.blue() - plum.blue()) <= 2);
    }
};

QTEST_MAIN(TestAutoPaintLines)
#include "tst_autopaint_lines.moc"
